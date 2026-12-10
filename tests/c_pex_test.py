#!/usr/bin/env python3
"""tests/c_pex_test.py: a C program's PEX header agrees with where the linker put things (repo.c_pex).

Job: tests/c/pextest.c is built as every C program is (cmake/c.cmake: wcc, tools/mkpex.py start, wlink, mkpex pex).
This test reads the linker's map itself, with its own reading of the map's tables (not mkpex's), and checks every
field of the header that tools/mkpex.py wrote, and the image under it:
  - magic, version 2 (the program imports), flags 0, header size 32, the stack asked for;
  - the entry is the map's _start, and the bytes there are crt0's first instruction (mov bx, sp);
  - the text ends where _DATA starts, the data where _BSS starts, the bss where DGROUP ends; the file holds the
    text and the data, no more;
  - the initialised variable is in the data with its value in the file, the uninitialised array in the bss, main
    in the text after the import table;
  - the import table: one record, "libc.so", one far pointer holding put_newline's ordinal from
    user/libc/exports.inc and selector 0, at the map's _import_put_newline.
"""

import argparse
import pathlib
import re
import struct
import sys

MOV_BX_SP = bytes((0x89, 0xE3))


def read_map(text):
    segments = {m.group(1): (int(m.group(2), 16), int(m.group(3), 16))
                for m in re.finditer(r"^(\w+)\s+\w+\s+DGROUP\s+([0-9a-f]{8})\s+([0-9a-f]{8})$", text, re.M | re.I)}
    group = re.search(r"^DGROUP\s+([0-9a-f]{8})\s+([0-9a-f]{8})$", text, re.M | re.I)
    symbols = {m.group(2): int(m.group(1), 16) for m in re.finditer(r"^([0-9a-f]{8})[*+]?\s+(\S+)$", text, re.M | re.I)}
    return segments, int(group.group(2), 16), symbols


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--pex", required=True)
    parser.add_argument("--map", required=True)
    parser.add_argument("--exports", required=True)
    parser.add_argument("--stack", type=int, required=True)
    args = parser.parse_args()
    data = pathlib.Path(args.pex).read_bytes()
    segments, group_size, symbols = read_map(pathlib.Path(args.map).read_text())
    ordinal = int(re.search(r"EXPORT\s+(\d+)\s*,\s*put_newline\b", pathlib.Path(args.exports).read_text()).group(1))
    (magic, version, flags, header_size, entry, text, data_size, bss, stack, imports,
     exports) = struct.unpack_from("<IBBHHHHHHHH", data)
    problems = []

    def check(what, got, want):
        if got != want:
            problems.append(f"{what}: {got!r}, expected {want!r}")

    check("magic", magic, 0x5845507F)
    check("version", version, 2)
    check("flags", flags, 0)
    check("header_size", header_size, 32)
    check("reserved bytes", data[22:32], bytes(10))
    check("stack_size", stack, args.stack)
    check("exports", exports, 0)
    check("entry", entry, symbols["_start"])
    check("the bytes at the entry", data[entry:entry + 2], MOV_BX_SP)
    check("text_size", text, segments["_DATA"][0])
    check("data_size", data_size, segments["_BSS"][0] - segments["_DATA"][0])
    check("bss_size", bss, group_size - segments["_BSS"][0])
    check("file size", len(data), text + data_size)
    check("bss holds at least zeroed[300]", bss >= 300, True)
    initialised = symbols["_initialised"]
    check("_initialised in the data", text <= initialised < text + data_size, True)
    check("_initialised's value in the file", data[initialised:initialised + 2], bytes((0x34, 0x12)))
    check("_zeroed in the bss", text + data_size <= symbols["_zeroed"] < text + data_size + bss, True)
    check("main_ in the text after the imports", 32 + imports <= symbols["main_"] < text, True)
    check("imports_size", imports, 16 + 4)
    check("import record's name", data[32:46], b"libc.so".ljust(14, b"\0"))
    check("import record's count", struct.unpack_from("<H", data, 46)[0], 1)
    check("_import_put_newline", symbols["_import_put_newline"], 48)
    check("its far pointer (ordinal, 0)", struct.unpack_from("<HH", data, 48), (ordinal, 0))
    check("the whole image fits 64 KB", text + data_size + bss + stack <= 0xFFF0, True)
    for line in problems:
        print(line)
    print("repo.c_pex: " + ("FAILED" if problems else "ok"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
