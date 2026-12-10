#!/usr/bin/env python3
"""tools/mkpex.py: make a perdiaOS executable (PEX, docs/EXECUTABLE.md) from a program written in C.

Job: an assembly program writes its own header (user/libc/crt0.inc); a C program is compiled by Open Watcom's wcc
into object files and linked by wlink into a raw binary, and this tool does the two things the linker cannot
(docs/C.md, "How a C program is built"):

  start   Before the link: write the NASM source of the program's FIRST object. It holds the 32 bytes the header
          will take (zeros for now) and, straight after them, the IMPORT TABLE: for each routine of a shared library
          the program calls, a record per library (its name in /lib, how many routines) and a far pointer per
          routine holding its ordinal. Which routines are wanted is read from the program's object files: the
          C headers (user/include/libc_so.h) call a routine through a far pointer named import_<routine>, so every
          external symbol _import_<routine> in an object (an OMF EXTDEF record) is one import. The ordinals are read
          from the libraries' lists (user/libc/exports.inc: "EXPORT n, routine"), the same lists the libraries and
          the assembly programs read. The file also declares the program's segments in the order the image must
          have them (code, constants, data, bss), since the linker places segments in the order it first meets them.
  pex     After the link: fill in the header from the linker's map (where each segment starts and ends, the entry
          point), cut the image after its data (the bss is not stored) and write the PEX file.

The header's fields are written in one place, HEADER_FIELDS and header_bytes(): a later field (a heap size, say)
is a line there and a value in pex().
"""

import argparse
import pathlib
import re
import struct
import sys

PEX_MAGIC = 0x5845507F                  # 7Fh "PEX" (kernel/syscall/exec_format.inc)
PEX_VERSION = 1                         # a program with no imports
PEX_VERSION_SHARED = 2                  # a program with an import table
HEADER_SIZE = 32
LIBNAME_SIZE = 14                       # a library's name in an import record, zero-padded
IMAGE_MAX = 0xFFF0                      # text + data + bss + stack, as execve allows

# The header, in order: (field, struct format). The reserved bytes fill it to HEADER_SIZE.
HEADER_FIELDS = (
    ("magic", "<I"), ("version", "<B"), ("flags", "<B"), ("header_size", "<H"), ("entry", "<H"),
    ("text_size", "<H"), ("data_size", "<H"), ("bss_size", "<H"), ("stack_size", "<H"),
    ("imports_size", "<H"), ("exports", "<H"),
)

# The segments, in their order in the image. The CODE class and the constants (CONST, CONST2: string literals and
# const tables) are the TEXT; _DATA is the DATA; the BSS class is the BSS. wcc puts its code in _TEXT and the rest in
# DGROUP; the first object declares the group with _TEXT first, so code and data share one segment's offsets.
SEGMENTS = (
    ("_TEXT", "CODE", 1), ("CONST", "DATA", 2), ("CONST2", "DATA", 2), ("_DATA", "DATA", 2), ("_BSS", "BSS", 2),
)
TEXT_SEGMENTS = ("CONST", "CONST2")      # of class DATA, but read-only: counted as text
IMPORT_PREFIX = "_import_"               # the C name import_<routine>, as wcc writes it in an object


class PexError(Exception):
    pass


def header_bytes(fields):
    """The 32-byte header from a dict of its fields (missing ones are 0)."""
    out = b"".join(struct.pack(fmt, fields.get(name, 0)) for name, fmt in HEADER_FIELDS)
    return out + bytes(HEADER_SIZE - len(out))


def omf_externals(path):
    """The names an OMF object file asks for (its EXTDEF records, 8Ch)."""
    data = pathlib.Path(path).read_bytes()
    names = []
    i = 0
    while i + 3 <= len(data):
        kind = data[i]
        length = struct.unpack_from("<H", data, i + 1)[0]
        body = data[i + 3:i + 3 + length - 1]           # without the checksum byte
        if kind == 0x8C:
            j = 0
            while j < len(body):
                n = body[j]
                names.append(body[j + 1:j + 1 + n].decode("ascii"))
                j += 1 + n
                j += 2 if body[j] & 0x80 else 1           # the type index: one byte, or two when bit 7 is set
        i += 3 + length
    return names


def read_exports(path):
    """A library's list (an exports.inc): its file name in /lib and {routine: ordinal}."""
    text = pathlib.Path(path).read_text()
    name = re.search(r'^%define\s+\w+_NAME\s+"([^"]+)"', text, re.M)
    if not name:
        raise PexError(f"{path}: no '%define ..._NAME \"lib.so\"' line")
    ordinals = {m.group(2): int(m.group(1)) for m in re.finditer(r"^\s*EXPORT\s+(\d+)\s*,\s*(\w+)", text, re.M)}
    return name.group(1), ordinals


def imports_wanted(objects, export_files):
    """The import records the objects need: [(library name, [(routine, ordinal), ...]), ...], in a stable order."""
    libraries = [read_exports(f) for f in export_files]
    wanted = sorted({n[len(IMPORT_PREFIX):] for o in objects for n in omf_externals(o) if n.startswith(IMPORT_PREFIX)})
    records = {}
    for routine in wanted:
        found = [(lib, ords[routine]) for lib, ords in libraries if routine in ords]
        if not found:
            raise PexError(f"import_{routine}: no library given exports {routine}")
        if len(found) > 1:
            raise PexError(f"import_{routine}: exported by more than one library: {[f[0] for f in found]}")
        lib, ordinal = found[0]
        records.setdefault(lib, []).append((routine, ordinal))
    return sorted(records.items())


def start_source(records):
    """The NASM source (nasm -f obj) of the program's first object: the header's room and the import table."""
    lines = ["; Made by tools/mkpex.py start: the header's room and the import table of a C program (docs/C.md).",
             "        cpu 286", "        bits 16"]
    for seg, cls, align in SEGMENTS:
        lines.append(f"        section {seg} class={cls} public align={align} use16")
    lines.append("        group DGROUP " + " ".join(s[0] for s in SEGMENTS))
    lines += ["        section _TEXT", "        global pex_header, pex_imports_end",
              f"pex_header:     times {HEADER_SIZE} db 0     ; written by tools/mkpex.py pex"]
    for number, (lib, routines) in enumerate(records):
        if len(lib) >= LIBNAME_SIZE:
            raise PexError(f"{lib}: a library's name has at most {LIBNAME_SIZE - 1} characters")
        lines += [f"record{number}:      db \"{lib}\"",
                  f"        times {LIBNAME_SIZE} - ($ - record{number}) db 0",
                  f"        dw {len(routines)}"]
        for routine, ordinal in routines:
            lines += [f"        global {IMPORT_PREFIX}{routine}",
                      f"{IMPORT_PREFIX}{routine}: dw {ordinal}, 0           ; its ordinal, until execve links it"]
    lines.append("pex_imports_end:")
    return "\n".join(lines) + "\n"


def read_map(path):
    """From wlink's map: the segments [(name, class, address, size)], the symbols {name: address}, the entry."""
    segments, symbols, entry = [], {}, None
    for line in pathlib.Path(path).read_text().splitlines():
        m = re.match(r"^(\w+)\s+(\w+)\s+DGROUP\s+([0-9a-fA-F]{8})\s+([0-9a-fA-F]{8})\s*$", line)
        if m:
            segments.append((m.group(1), m.group(2), int(m.group(3), 16), int(m.group(4), 16)))
            continue
        m = re.match(r"^([0-9a-fA-F]{8})[*+]?\s+(\S+)\s*$", line)
        if m:
            symbols[m.group(2)] = int(m.group(1), 16)
            continue
        m = re.match(r"^Entry point address:\s+([0-9a-fA-F]+)", line)
        if m:
            entry = int(m.group(1), 16)
    if not segments or entry is None:
        raise PexError(f"{path}: no DGROUP segments or no entry point: not a wlink map of a C program")
    return segments, symbols, entry


def layout(segments):
    """Where the text ends, the data ends and the bss ends, from the segments; their order is checked."""
    order = {"text": 0, "data": 1, "bss": 2}
    ends = {"text": 0, "data": None, "bss": None}
    last = 0
    for name, cls, address, size in sorted(segments, key=lambda s: (s[2], s[3])):
        if cls == "CODE" or name in TEXT_SEGMENTS:
            part = "text"
        elif cls == "DATA":
            part = "data"
        elif cls == "BSS":
            part = "bss"
        else:
            raise PexError(f"segment {name} of class {cls}: a C program has no such segment (docs/C.md)")
        if size == 0:
            continue
        if order[part] < last:
            raise PexError(f"segment {name} ({part}) lies after a later part of the image")
        last = order[part]
        ends[part] = address + size
    text_end = ends["text"]
    data_end = ends["data"] if ends["data"] is not None else text_end
    bss_start = min([a for n, c, a, s in segments if c == "BSS" and s] or [data_end])
    bss_end = ends["bss"] if ends["bss"] is not None else bss_start
    data_start = min([a for n, c, a, s in segments if c == "DATA" and n not in TEXT_SEGMENTS and s] or [bss_start])
    return data_start, bss_start, bss_end


def pex(map_path, image_path, stack, out_path):
    segments, symbols, entry = read_map(map_path)
    if symbols.get("pex_header") != 0 or "pex_imports_end" not in symbols:
        raise PexError("the first object must be the one tools/mkpex.py start made (pex_header at 0)")
    data_start, bss_start, bss_end = layout(segments)
    image = pathlib.Path(image_path).read_bytes()
    stored = bss_start                  # text and data are in the file; the bss is not
    if len(image) > stored:
        raise PexError(f"{image_path}: {len(image)} bytes, more than the text and data ({stored})")
    if any(image[:HEADER_SIZE]):
        raise PexError(f"{image_path}: the header's room is not empty")
    image = image + bytes(stored - len(image))
    imports_size = symbols["pex_imports_end"] - HEADER_SIZE
    total = bss_end + stack
    if total > IMAGE_MAX or stack % 2:
        raise PexError(f"text, data, bss and stack come to {total} bytes (at most {IMAGE_MAX}; an even stack)")
    if not HEADER_SIZE + imports_size <= entry < data_start:
        raise PexError(f"the entry point {entry:#x} is not in the code")
    fields = {
        "magic": PEX_MAGIC, "version": PEX_VERSION_SHARED if imports_size else PEX_VERSION,
        "header_size": HEADER_SIZE, "entry": entry, "text_size": data_start,
        "data_size": bss_start - data_start, "bss_size": bss_end - bss_start, "stack_size": stack,
        "imports_size": imports_size,
    }
    pathlib.Path(out_path).write_bytes(header_bytes(fields) + image[HEADER_SIZE:])
    return fields


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("start", help="write the first object's NASM source: the header's room and the imports")
    s.add_argument("--out", required=True)
    s.add_argument("--exports", action="append", default=[], help="a library's exports.inc (may be repeated)")
    s.add_argument("objects", nargs="*")
    p = sub.add_parser("pex", help="write the PEX file from the linker's raw image and map")
    p.add_argument("--map", required=True)
    p.add_argument("--image", required=True)
    p.add_argument("--stack", type=int, default=2048)
    p.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        if args.command == "start":
            pathlib.Path(args.out).write_text(start_source(imports_wanted(args.objects, args.exports)))
        else:
            pex(args.map, args.image, args.stack, args.out)
    except PexError as error:
        print(f"mkpex: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
