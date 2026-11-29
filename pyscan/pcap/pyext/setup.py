from pathlib import Path
import os

from setuptools import Extension, setup


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
NPCAP_ROOT = Path(os.environ.get("NPCAP_ROOT", "C:/npcap-sdk-1.17"))
os.chdir(HERE)

sources = [
    HERE / "module.c",
    HERE / "backend.c",
    ROOT / "logging.c",
    ROOT / "route.c",
    ROOT / "pkt.c",
    ROOT / "str.c",
    ROOT / "pcap_i.c",
    ROOT / "list.c",
    ROOT / "scan.c",
]

extension = Extension(
    "pyext._scanner",
    sources=[str(source) for source in sources],
    include_dirs=[str(ROOT), str(NPCAP_ROOT / "Include")],
    define_macros=[("appendf", "strappf")],
    libraries=["wpcap", "iphlpapi", "ws2_32", "crypto", "bcrypt"],
    library_dirs=[str(NPCAP_ROOT / "Lib" / "x64")],
    extra_objects=[
        str(ROOT / "hashset" / "libsynscanner_hashset.a"),
        str(ROOT / "hashset" / "value" / "libhashsetvalue.a"),
        str(ROOT / "picker" / "libpicker.a"),
    ],
    language="c",
    extra_compile_args=["-std=c11"],
)

setup(
    name="pyscan-extension",
    version="0.1.0",
    description="CPython extension for the SYN scanner",
    packages=["pyext"],
    package_dir={"pyext": "."},
    ext_modules=[extension],
)
