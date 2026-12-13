import os
import shutil
import signal
import subprocess
import sys
import tarfile
import platform
import shlex
from pathlib import Path

LUAJIT_MODE = len(sys.argv) > 1 and sys.argv[1] == "--luajit"
VERSION = sys.argv[1] if len(sys.argv) > 1 and not LUAJIT_MODE else "5.5.1"
URL = f"https://www.lua.org/ftp/lua-{VERSION}.tar.gz"
LUA_DOWNLOAD = "LUA_DOWNLOAD"
LUA_EXPAND = "LUA_EXPAND"
LUA_MAKE = "LUA_MAKE"
LUA_MOVE = "LUA_MOVE"
MAKE_JOBCOUNT = max(1, (os.cpu_count() or 1) - 2)

ROOT = Path(__file__).resolve().parent
LUA_ROOT = ROOT / "core" / "lua"
LUAJIT_ROOT = ROOT / "core" / "luajit"
CACHE = ROOT / ".cache" / "luabuild"
BUILD = CACHE
SOURCE = BUILD / f"lua-{VERSION}"
LUA_LIBRARY = SOURCE / "src" / "liblua.a"
ARCHIVE = BUILD / f"lua-{VERSION}.tar.gz"
PUBLIC_HEADERS = ("lua.h", "luaconf.h", "lauxlib.h", "lualib.h")

INCLUDE = LUA_ROOT / "include"
LIBS = LUA_ROOT / "lib"


class BuildError(Exception):
    pass


def progress(state, message):
    print(f"\n[{state}] {message}", flush=True)


def run(args, cwd=None, description=None):
    command = " ".join(str(arg) for arg in args)
    if description:
        print(f"    {description}", flush=True)
    print(f"    $ {command}", flush=True)

    process = None
    try:
        process = subprocess.Popen(args, cwd=cwd)
        returncode = process.wait()
    except OSError as exc:
        raise BuildError(f"Could not start '{args[0]}': {exc}") from exc
    except KeyboardInterrupt:
        if process is not None and process.poll() is None:
            process.terminate()
            process.wait()
        raise

    if returncode:
        raise BuildError(f"Command failed with exit code {returncode}: {command}")


def download():
    progress(LUA_DOWNLOAD, f"Preparing Lua {VERSION} source")
    BUILD.mkdir(parents=True, exist_ok=True)

    if ARCHIVE.exists() and ARCHIVE.stat().st_size:
        print(f"Lua {VERSION} source archive already exists: {ARCHIVE}")
        return

    downloaders = []
    wget = shutil.which("wget")
    curl = shutil.which("curl")
    if wget:
        downloaders.append(("wget", [wget, "-O", str(ARCHIVE), URL]))
    if curl:
        downloaders.append(
            (
                "curl",
                [curl, "-L", "--fail", "--show-error", "--output", str(ARCHIVE), URL],
            )
        )
    if not downloaders:
        raise BuildError(
            "Lua source download needs wget or curl, but neither was found on PATH."
        )

    failures = []
    for index, (name, command) in enumerate(downloaders):
        try:
            run(command, description=f"Downloading Lua {VERSION} with {name}")
            if not ARCHIVE.exists() or ARCHIVE.stat().st_size == 0:
                raise BuildError(
                    f"Download completed but the archive is missing or empty: {ARCHIVE}"
                )
            return
        except BuildError as exc:
            ARCHIVE.unlink(missing_ok=True)
            failures.append(f"{name}: {exc}")
            if index + 1 < len(downloaders):
                print(
                    f"{name} failed; trying curl as fallback.",
                    file=sys.stderr,
                    flush=True,
                )

    raise BuildError("Lua download failed. " + " | ".join(failures))


def extract():
    if (SOURCE / "Makefile").is_file() and (SOURCE / "src" / "Makefile").is_file():
        print(f"Lua source already extracted: {SOURCE}")
        return
    if SOURCE.exists():
        print(f"Removing incomplete cached source tree: {SOURCE}")
        shutil.rmtree(SOURCE)

    progress(LUA_EXPAND, f"Extracting Lua source into {BUILD}")

    try:
        with tarfile.open(ARCHIVE, "r:gz") as archive:
            archive.extractall(BUILD, filter="data")
    except (OSError, tarfile.TarError, EOFError) as exc:
        raise BuildError(f"Could not extract {ARCHIVE}: {exc}") from exc

    if not (SOURCE / "Makefile").is_file():
        raise BuildError(
            f"Archive did not contain the expected Lua source directory: {SOURCE}"
        )


def build():
    target = "mingw" if sys.platform == "win32" else "linux"
    progress(LUA_MAKE, f"Building Lua {VERSION} ({target})")
    run(["make", "-j", str(MAKE_JOBCOUNT), target], cwd=SOURCE)

    if not LUA_LIBRARY.is_file():
        raise BuildError(
            f"Lua build finished without producing the expected library: {LUA_LIBRARY}"
        )


def install():
    if not SOURCE.is_dir():
        raise BuildError(f"Lua source directory does not exist: {SOURCE}")

    INCLUDE.mkdir(parents=True, exist_ok=True)
    LIBS.mkdir(parents=True, exist_ok=True)

    headers = [SOURCE / "src" / name for name in PUBLIC_HEADERS]
    missing_headers = [header for header in headers if not header.is_file()]
    if missing_headers:
        missing = ", ".join(str(header) for header in missing_headers)
        raise BuildError(f"Lua public headers are missing: {missing}")

    progress(LUA_MOVE, f"Installing {len(headers)} headers and liblua.a")

    try:
        for header in headers:
            shutil.copy2(header, INCLUDE / header.name)

        if not LUA_LIBRARY.is_file():
            raise BuildError(f"Lua static library was not produced: {LUA_LIBRARY}")

        shutil.copy2(LUA_LIBRARY, LIBS / "liblua.a")
    except OSError as exc:
        raise BuildError(f"Could not install Lua files: {exc}") from exc

    print(f"Installed Lua headers: {INCLUDE}")
    print(f"Installed Lua library: {LIBS / 'liblua.a'}")


def install_luajit():
    """Stage Debian's LuaJIT development package without replacing Lua 5.5."""
    pkg_config = shutil.which("pkg-config")
    if not pkg_config:
        raise BuildError("LuaJIT installation needs pkg-config, but it was not found on PATH.")

    try:
        cflags = subprocess.check_output(
            [pkg_config, "--cflags-only-I", "luajit"], text=True
        ).strip()
        libdir = subprocess.check_output(
            [pkg_config, "--variable=libdir", "luajit"], text=True
        ).strip()
    except (OSError, subprocess.CalledProcessError) as exc:
        raise BuildError(
            "LuaJIT development files were not found through pkg-config. "
            "On Debian, install libluajit-5.1-dev first."
        ) from exc

    include_dirs = [Path(flag[2:]) for flag in shlex.split(cflags) if flag.startswith("-I")]
    header_dir = next(
        (directory for directory in include_dirs if (directory / "lua.h").is_file()),
        None,
    )
    static_library = Path(libdir) / "libluajit-5.1.a"
    if header_dir is None:
        raise BuildError("pkg-config found LuaJIT, but its lua.h header was not found.")
    if not static_library.is_file():
        raise BuildError(
            f"LuaJIT static library was not found: {static_library}. "
            "Install the distribution's LuaJIT development package."
        )

    include = LUAJIT_ROOT / "include"
    libs = LUAJIT_ROOT / "lib"
    include.mkdir(parents=True, exist_ok=True)
    libs.mkdir(parents=True, exist_ok=True)
    headers = ("lua.h", "luaconf.h", "lauxlib.h", "lualib.h")
    missing = [name for name in headers if not (header_dir / name).is_file()]
    if missing:
        raise BuildError(f"LuaJIT headers are missing from {header_dir}: {', '.join(missing)}")

    progress(LUA_MOVE, f"Staging system LuaJIT into {LUAJIT_ROOT}")
    try:
        for name in headers:
            shutil.copy2(header_dir / name, include / name)
        shutil.copy2(static_library, libs / "libluajit-5.1.a")
    except OSError as exc:
        raise BuildError(f"Could not stage LuaJIT files: {exc}") from exc

    print(f"Installed LuaJIT headers: {include}")
    print(f"Installed LuaJIT library: {libs / 'libluajit-5.1.a'}")


def handle_interrupt(_signum, _frame):
    raise KeyboardInterrupt


def main():
    signal.signal(signal.SIGINT, handle_interrupt)
    try:
        if LUAJIT_MODE:
            print("LuaJIT package staging helper")
            install_luajit()
            print("\nDone: LuaJIT development files staged successfully.")
            return 0

        print(f"Lua {VERSION} build helper")
        print(f"Install root: {LUA_ROOT}")
        print(f"Resume cache: {CACHE}")
        download()
        extract()
        build()
        install()
        progress("CLEANUP", f"Removing completed build cache {CACHE}")
        shutil.rmtree(CACHE, ignore_errors=False)
        print(f"\nDone: Lua {VERSION} built and installed successfully.")
    except BuildError as exc:
        print(f"\nERROR: {exc}", file=sys.stderr)
        print(f"Cached files kept for retry: {CACHE}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print(
            f"\nERROR: Build cancelled. Cached files kept for retry: {CACHE}",
            file=sys.stderr,
        )
        return 130
    except Exception as exc:
        print(f"\nERROR: Unexpected failure: {exc}", file=sys.stderr)
        print(f"Cached files kept for retry: {CACHE}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
