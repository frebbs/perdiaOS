#!/usr/bin/env python3
"""tests/pex_sizes_test.py: every built program's file holds exactly the text and the data its header says.

Job: the test repo.pex_sizes. A PEX file (docs/EXECUTABLE.md) is its text and then its data, text_size + data_size
bytes; the loader copies them to where the header says they go and the program's code reaches its variables at the
offsets the assembler gave them. If the file's data is shorter or longer than data_size, every variable is moved:
found 2026-12-10, when NASM aligned a two-segment program's .data by 8 in the segment and by 2 in the file (the window
server then died at its start; user/libc/crt0_shared.inc, valign). A host test of the built files in build/bin and
build/lib: each must be exactly text_size + data_size bytes.
Usage: pex_sizes_test.py BUILD_DIR
"""
import struct
import sys
from pathlib import Path

MAGIC = b"\x7fPEX"


def main():
    build = Path(sys.argv[1] if len(sys.argv) > 1 else "build")
    files = sorted(list((build / "bin").iterdir()) + list((build / "lib").glob("*.so")))
    bad = 0
    checked = 0
    for path in files:
        data = path.read_bytes()
        if data[:4] != MAGIC:
            continue
        text_size, data_size = struct.unpack_from("<HH", data, 10)
        checked += 1
        if text_size + data_size != len(data):
            print(f"pex_sizes: {path.name}: {len(data)} bytes, header says text {text_size} + data {data_size}")
            bad += 1
    print(f"pex_sizes: {checked} files, {bad} wrong")
    return 1 if bad or not checked else 0


if __name__ == "__main__":
    sys.exit(main())
