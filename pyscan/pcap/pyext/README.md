# Python scanner interface

`Scanner` is a CPython extension type. The setuptools build compiles the
extension in this directory and links the existing scanner support sources
and static picker/hash-set libraries from the parent directory. `main.c` is
the standalone example and is not part of this build.

Build from this project directory with setuptools, MinGW, and the Npcap SDK
configured:

```powershell
python pyext/setup.py build_ext --inplace --compiler=mingw32
```

The backend requires Windows, Npcap, and the SDK libraries used by the C
project. Example:

```python
from pyext import Scanner

scanner = Scanner(
    cidr="192.168.1.0/24",
    ports=[22, 80, 443],
    source_port=8080,
    sequence_key=b"replace-this-key",
    packets_per_second=100,
)
scanner.start()
scanner.wait()
print(scanner.results(open_only=True))
print(scanner.total_packets)
scanner.close()
```

The constructor accepts `cidr`, `ports`, `source_port`, `sequence_key`,
`packets_per_second`, `bucket_width`, `cooldown_ms`, and `exclude_private`.
The route is selected automatically using the existing route implementation.
Methods are `start()`, `wait()`, `stop()`, `results(open_only=False)`, and
`close()`. The class is also a context manager.
