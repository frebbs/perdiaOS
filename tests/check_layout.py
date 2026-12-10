#!/usr/bin/env python3
"""tests/check_layout.py: the kernel's variables stay clear of its stack, and its memory map has no overlaps.

Job: the kernel, its data, its .bss and its stack share one 64 KB segment (kernel/kernel.asm): .bss grows up from
the end of the code, the stack grows down from STACK_TOP, and nothing at run time would notice if they met. NASM
writes a map of the built kernel's symbols (build/kernel.map, "[map symbols ...]"); this test reads bss_end,
STACK_TOP and STACK_SIZE from it and fails when .bss ends less than STACK_SIZE bytes below STACK_TOP.

It checks the physical memory map of kernel/kernel.asm the same way, from the constants and labels in the map:
tty1's grid, the kernel's segment, the memory for programs below 512 KB, the process area and the kernel's tables
(section .ktab, KTAB_SEG) must not overlap, and must all end below the BIOS's last KB (KTAB_TOP). These are the
fixed records of the kernel's memory map (kernel/proc/mem.inc, mem_init, which makes them from the same constants:
each with its owner); everything else in memory is given out from that map, so this test and the map together say
who owns every byte below 1 MB. The tables must also end below VGA_BASE, where the map's record of video memory and the
ROMs starts. The tables are a segment of their own: .ktab must start at offset 0, its descriptor's limit must be its
size, and it must lie inside one 64 KB page, so a sector read into it by DMA never crosses a boundary
(kernel/storage/dma.inc).

The STORAGE SEGMENT (kernel/storage/storage.inc; docs/STORAGE.md), the kernel's second code segment: the section
.storage must start at offset 0 (its entry table), be at most 64 KB less STORAGE_FREE_MIN (the room kept for step
11b's XTA and ATA drivers and 11c's writing of pfs), and its bytes, which come in KERNEL.BIN after the kernel's, must
lie below STORAGE_LOAD, where kernel_move_storage copies them at start, and that copy below the process area.

It also holds the kernel to its budget (docs/CONVENTIONS.md, "The kernel's 64 KB"): beyond the stack's reserve at
least KERNEL_FREE_MIN bytes must stay free, and no table of TABLE_MAX bytes or more may sit in the kernel's segment
(.data, .rodata, .bss) unless it is in BIG_TABLES_ALLOWED (empty since step 14d paid TD-141; a name may join it only
by a decision recorded in docs/CONVENTIONS.md).

Usage: check_layout.py build/kernel.map
"""

import re
import sys

SYMBOL = re.compile(r"^\s*([0-9A-Fa-f]+)\s+(?:[0-9A-Fa-f]+\s+)?([A-Za-z_][A-Za-z0-9_.]*)\s*$")
NEEDED = ("bss_end", "STACK_TOP", "STACK_SIZE", "GRID_BASE", "KERNEL_BASE", "PROGRAM_BASE", "VGA_BASE",
          "PROC_AREA_BASE", "PROC_AREA_LIMIT", "KTAB_BASE", "KTAB_TOP", "KTAB_LIMIT",
          "ktab_start", "ktab_end", "storage_start", "STORAGE_SIZE", "STORAGE_LOAD")
# The storage segment's budget (docs/STORAGE.md). Decided 2026-12-10: 16 KB of its 64 KB stay free beyond its code, for
# step 11b's hard disk drivers (XTA, ATA: about 3 KB each) and 11c's writing of pfs (allocation, directories, the
# ordered writes: about 8 KB); a branch that crosses the line moves something out or makes a case for a third segment.
STORAGE_FREE_MIN = 16384
SEGMENT = 0x10000
# The kernel's budget (docs/CONVENTIONS.md, "The kernel's 64 KB"). Decided 2026-12-07: 8 KB free beyond the stack's
# reserve, from step 14d on (4 KB until the window manager left the kernel).
KERNEL_FREE_MIN = 8192
TABLE_MAX = 1024
BIG_TABLES_ALLOWED = set()              # TD-141, paid in step 14d: no large table in the kernel's segment
PAGE = 0x10000                          # a 64 KB page of physical memory, which a DMA transfer must not cross


def read_map(path):
    """Every symbol in a NASM map file, as {name: value}. A line is "value name" (constants) or
    "real virtual name" (labels); the last number before the name is the address the code uses. A label's first
    number, its place in the file, is kept too, as {name + "@file": value}."""
    symbols = {}
    with open(path) as f:
        for line in f:
            numbers_and_name = line.split()
            if len(numbers_and_name) < 2 or not SYMBOL.match(line):
                continue
            symbols[numbers_and_name[-1]] = int(numbers_and_name[-2], 16)
            if len(numbers_and_name) == 3:
                symbols[numbers_and_name[-1] + "@file"] = int(numbers_and_name[0], 16)
    return symbols


def check_storage(s):
    """The problems of the storage segment: its start, its size against its budget, where its bytes wait at start."""
    problems = []
    size, free = s["STORAGE_SIZE"], SEGMENT - s["STORAGE_SIZE"]
    print(f"the storage segment: {size} bytes, {free} free of 64 KB (at least {STORAGE_FREE_MIN} kept for step 11b's "
          f"hard disk drivers and 11c's writing of pfs: {free - STORAGE_FREE_MIN} to spare)")
    if s["storage_start"] != 0:
        problems.append(f".storage starts at {s['storage_start']:04X}h, not at offset 0 (its entry table)")
    if free < STORAGE_FREE_MIN:
        problems.append(f"the storage segment leaves {free} bytes of its 64 KB, less than STORAGE_FREE_MIN "
                        f"({STORAGE_FREE_MIN}): make room in this branch (docs/STORAGE.md)")
    in_file = s.get("storage_start@file", 0)
    if s["KERNEL_BASE"] + in_file + size > s["STORAGE_LOAD"]:
        problems.append(f"KERNEL.BIN's storage bytes (to {s['KERNEL_BASE'] + in_file + size:05X}h) run past "
                        f"STORAGE_LOAD ({s['STORAGE_LOAD']:05X}h), where kernel_move_storage copies them")
    if s["STORAGE_LOAD"] + size > s["PROC_AREA_BASE"]:
        problems.append("the storage segment's copy at STORAGE_LOAD runs into the process area")
    return problems


def check_stack(s):
    """The problems of .bss against the stack's reserve (a list, empty when there are none)."""
    room = s["STACK_TOP"] - s["bss_end"]
    print(f"bss_end {s['bss_end']:04X}h, STACK_TOP {s['STACK_TOP']:04X}h: {room} bytes between them, "
          f"{s['STACK_SIZE']} wanted ({room - s['STACK_SIZE']} free)")
    if room < s["STACK_SIZE"]:
        return [f".bss ends {room} bytes below the stack's top; it must leave STACK_SIZE ({s['STACK_SIZE']})"]
    if room - s["STACK_SIZE"] < KERNEL_FREE_MIN:
        return [f"only {room - s['STACK_SIZE']} bytes free beyond the stack's reserve; the kernel keeps "
                f"KERNEL_FREE_MIN ({KERNEL_FREE_MIN}): make room in this branch (docs/CONVENTIONS.md)"]
    return []


def check_tables(path):
    """Tables of TABLE_MAX bytes or more in the kernel's segment, other than the allowed ones. A table's size is the
    distance to the next label of its section (its last label is not measured)."""
    section, labels = None, []
    with open(path) as f:
        for line in f:
            m = re.match(r"^---- Section (\S+)", line)
            if m:
                section = m.group(1)
                continue
            m = re.match(r"^\s+([0-9A-Fa-f]+)\s+([0-9A-Fa-f]+)\s+([A-Za-z_][A-Za-z0-9_]*)\s*$", line)
            if m and section in (".data", ".rodata", ".bss"):
                labels.append((section, int(m.group(2), 16), m.group(3)))
    labels.sort()
    problems = []
    for (sec, addr, name), (next_sec, next_addr, _) in zip(labels, labels[1:]):
        if sec == next_sec and next_addr - addr >= TABLE_MAX and name not in BIG_TABLES_ALLOWED:
            problems.append(f"{name} ({sec}) is {next_addr - addr} bytes: a table of {TABLE_MAX} or more goes in .ktab "
                            "or a segment of its own (docs/CONVENTIONS.md)")
    return problems


def check_memory(s):
    """The problems of the physical memory map: overlaps, the end, the kernel's tables' segment."""
    problems = []
    ktab_size = s["ktab_end"] - s["ktab_start"]
    regions = [                         # (name, first byte, size)
        ("tty1's grid", s["GRID_BASE"], s["KERNEL_BASE"] - s["GRID_BASE"]),
        ("the kernel's segment", s["KERNEL_BASE"], 0x10000),
        ("the memory for programs", s["PROGRAM_BASE"], s["PROC_AREA_BASE"] - s["PROGRAM_BASE"]),
        ("the process area", s["PROC_AREA_BASE"], s["PROC_AREA_LIMIT"] + 1),
        ("the kernel's tables", s["KTAB_BASE"], ktab_size),
    ]
    regions.sort(key=lambda r: r[1])
    for (name, base, size), (next_name, next_base, _) in zip(regions, regions[1:]):
        if base + size > next_base:
            problems.append(f"{name} ({base:05X}h-{base + size - 1:05X}h) overlaps {next_name} (from {next_base:05X}h)")
    last_name, last_base, last_size = regions[-1]
    if last_base + last_size > s["KTAB_TOP"]:
        problems.append(f"{last_name} end at {last_base + last_size:05X}h, past the BIOS's last KB at "
                        f"{s['KTAB_TOP']:05X}h")
    print(f"the kernel's tables: {ktab_size} bytes at {s['KTAB_BASE']:05X}h-{s['KTAB_BASE'] + ktab_size - 1:05X}h, "
          f"{s['KTAB_TOP'] - s['KTAB_BASE'] - ktab_size} bytes free below {s['KTAB_TOP']:05X}h")
    if s["KTAB_BASE"] + ktab_size > s["VGA_BASE"]:
        problems.append("the kernel's tables run past VGA_BASE, where the memory map's ROM record starts")
    if s["ktab_start"] != 0:
        problems.append(f".ktab starts at {s['ktab_start']:04X}h, not at offset 0 of its segment")
    if s["KTAB_LIMIT"] != (ktab_size - 1) & 0xFFFF:
        problems.append(f"KTAB_LIMIT is {s['KTAB_LIMIT']:04X}h, not the tables' size less one")
    if s["KTAB_BASE"] // PAGE != (s["KTAB_BASE"] + ktab_size - 1) // PAGE:
        problems.append("the kernel's tables cross a 64 KB page: a DMA transfer into them could cross it too")
    return problems


def main():
    symbols = read_map(sys.argv[1])
    missing = [name for name in NEEDED if name not in symbols]
    if missing:
        print(f"FAIL: not in the map: {', '.join(missing)}")
        return 1
    problems = (check_stack(symbols) + check_memory(symbols) + check_storage(symbols)
                + check_tables(sys.argv[1]))
    for problem in problems:
        print(f"FAIL: {problem}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
