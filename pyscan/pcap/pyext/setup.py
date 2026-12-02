import os
from setuptools import Extension, setup


pyext_dir = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(pyext_dir)
synblast = os.path.join(root, "synblast")
picker = os.path.join(synblast, "picker")
npcap_root = os.environ.get("NPCAP_ROOT", r"C:\npcap-sdk-1.17")

sources = [
    "pump/ctx.c", "pump/rx.c", "pump/tx.c", "pump/list.c", "pump/str.c", "pump/stats.c",
    "logging/logging.c", "route/find.c", "route/format.c",
    "packet/cookie.c", "packet/endian.c", "packet/npcap.c", "packet/pkt.c", "packet/syn.c",
    "arp/map.c", "arp/packet.c", "arp/sweep.c", "set/set.c", "throtller/rate.c",
]
sources = [os.path.join(synblast, source) for source in sources]
for source in [
    "addr/cidr.c", "addr/exclusion.c", "bucket/bucket.c", "bucket/deser.c",
    "pool/init.c", "pool/picker.c", "pool/portlist.c", "pool/resume.c", "pool/time.c",
    "crypto/feistel.c", "crypto/random.c", "json/crud.c", "json/json.c",
    "json/map.c", "json/repr.c", "json/value.c",
]:
    sources.append(os.path.join(picker, source))
sources.append(os.path.join(pyext_dir, "synblast_py.c"))

extension = Extension(
    "synblast",
    sources=sources,
    include_dirs=[
        root,
        synblast,
        picker,
        os.path.join(npcap_root, "Include"),
    ],
    library_dirs=[os.path.join(npcap_root, "Lib", "x64")],
    libraries=["wpcap", "iphlpapi", "ws2_32", "bcrypt"],
    extra_compile_args=["-std=c11"],
)

setup(
    name="synblast",
    version="0.1.0",
    description="Python bindings for the Synblast scanner",
    ext_modules=[extension],
    options={"build_ext": {"compiler": "mingw32"}},
)
