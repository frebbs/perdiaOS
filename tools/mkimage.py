#!/usr/bin/env python3
"""tools/mkimage.py: build the perdiaOS floppy image from a boot sector and the files to put on it.

Job: write a FAT12 floppy whose layout comes from the BIOS Parameter Block (BPB) inside the boot sector, so the
disk's geometry is written once, in boot/boot.asm, and copy files and directories onto it.

A subdirectory is stored like a file: a chain of clusters holding 32-byte entries, starting with "." (itself) and
".." (its parent; cluster 0 means the root). Its directory entry has attribute 10h and size 0. Written by hand (and not
with mkfs or mtools) to show what a FAT12 disk is; mtools' mdir is the cross-check in the tests.

NAMES. Every entry has an 8.3 name: 11 bytes, upper case, space padded, no dot ("README  TXT"). A name that is not
8.3 as it stands ("a-long-file-name.txt", "Documents") also gets a LONG NAME, stored as Windows 95 and Linux's vfat
store it (VFAT): extra entries with attribute 0Fh just before the 8.3 entry, 13 UCS-2 characters each, numbered
and carrying a checksum of the 8.3 name, which is made up by the usual rules ("A-LONG~1.TXT", "DOCUME~1").
Decided 2026-12-07: a name that is 8.3 with each part in one case ("readme.txt", "KERNEL.BIN", "notes.TXT") gets no
long name; a part in lower case is marked in byte 12 of its entry (08h the base, 10h the extension), as Windows NT
and Linux do, so a VFAT reader shows it in lower case while the disk spends no extra entries on it.

A FAT12 disk, sector by sector:
    reserved sectors   the boot sector (sector 0), and anything else the BPB reserves
    FAT copy 1         the File Allocation Table: one 12-bit entry per cluster, chaining each file's clusters
    FAT copy 2         a spare copy
    root directory     root_entries * 32-byte entries
    data area          clusters 2, 3, 4, ... (clusters 0 and 1 do not exist; their FAT entries hold the media byte)

A file is stored in CLUSTERS (here 2 sectors, 1 KB). Its directory entry holds its name, size and first cluster; the
FAT entry of each cluster holds the number of the file's next cluster, or FFFh after the last one. This tool lays
each file's clusters out one after another, but a reader must follow the chain: after files are deleted and
written, a file's clusters can be anywhere.

Usage: mkimage.py --boot build/boot.bin --out build/perdia.img [--file KERNEL.BIN=build/kernel.bin ...] [--tree disk]
  --file NAME=PATH   the file at PATH, on the disk as NAME (a path such as BIN/HELLO makes its directories)
  --tree DIR         everything under DIR, with its directories (names starting with "." are skipped, so an empty
                     directory can be kept in git by a .keep file)
"""

import argparse
import pathlib
import struct
import sys

SECTOR = 512
DIR_ENTRY = 32
FAT12_END = 0xFFF
ATTR_VOLUME = 0x08
ATTR_DIRECTORY = 0x10
ATTR_ARCHIVE = 0x20
ATTR_LFN = 0x0F                 # read-only + hidden + system + volume: what a long name's pieces carry
LFN_LAST = 0x40                 # added to the sequence number of a long name's last piece
LFN_CHARS = 13                  # characters in each piece
LFN_MAX = 255                   # the longest long name
CASE_LOWER_BASE = 0x08          # byte 12 of an 8.3 entry: show the base in lower case
CASE_LOWER_EXT = 0x10           # ... and the extension
# The characters an 8.3 name may hold (besides bytes above 7Fh, which this tool does not write).
SHORT_CHARS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()-@^_`{}~")
# Every file gets the same date, so the same sources always make the same image, byte for byte.
# FAT dates are packed as (year - 1980) << 9 | month << 5 | day.
FILE_DATE = (2026 - 1980) << 9 | 12 << 5 | 7


def read_bpb(boot):
    """Return the BPB fields of a 512-byte boot sector as a dict, after checking the sector is usable."""
    if len(boot) != SECTOR:
        sys.exit(f"mkimage: the boot sector is {len(boot)} bytes, not {SECTOR}")
    if boot[510:512] != b"\x55\xaa":
        sys.exit("mkimage: the boot sector does not end with 55h AAh")
    # The BPB starts at byte 11, little-endian ("<"): H = 16-bit, B = 8-bit, I = 32-bit.
    names = ("bytes_per_sector", "sectors_per_cluster", "reserved_sectors", "fat_count", "root_entries",
             "total_sectors", "media", "sectors_per_fat", "sectors_per_track", "head_count",
             "hidden_sectors", "total_sectors_32")
    bpb = dict(zip(names, struct.unpack_from("<HBHBHHBHHHII", boot, 11)))
    # The extended BPB: the 11-byte volume label at byte 43.
    bpb["volume_label"] = boot[43:54]
    if bpb["bytes_per_sector"] != SECTOR:
        sys.exit("mkimage: only 512-byte sectors are supported")
    tracks = bpb["sectors_per_track"] * bpb["head_count"]
    if bpb["total_sectors"] == 0 or bpb["total_sectors"] % tracks:
        sys.exit("mkimage: total_sectors is not a whole number of cylinders")
    return bpb


def checksum(name11):
    """The checksum a long name's entries carry of their 8.3 name, so a reader can tell they still belong to it (a
    program that knows nothing of long names may have renamed or deleted the 8.3 entry): each step rotates the sum
    right by one bit and adds the next byte, all in 8 bits."""
    total = 0
    for byte in name11:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


def exact83(name):
    """The 11-byte 8.3 form of NAME and its case byte when NAME is an 8.3 name as it stands (each part all upper or
    all lower case, as Windows NT and Linux record in byte 12); None when it needs a long name."""
    base, dot, ext = name.partition(".")
    if not 1 <= len(base) <= 8 or len(ext) > 3 or (dot and not ext) or "." in ext:
        return None
    if any(c.upper() not in SHORT_CHARS for c in base + ext):
        return None
    case = 0
    for part, bit in ((base, CASE_LOWER_BASE), (ext, CASE_LOWER_EXT)):
        if part != part.upper():
            if part != part.lower():
                return None                             # "Readme": mixed case needs a long name
            case |= bit
    return (base.upper().ljust(8) + ext.upper().ljust(3)).encode("ascii"), case


def short83(name, taken):
    """An 8.3 name for a long NAME, unique among TAKEN (11-byte names), by the usual rules: upper case, spaces and
    extra dots dropped, other characters an 8.3 name cannot hold made "_", the extension from after the last dot.
    When that loses nothing but case, it is the name; otherwise, or when it is taken, the base is cut short and
    given a tail "~1", "~2", ... ("a-long-file-name.txt" becomes "A-LONG~1.TXT")."""
    stripped = name.upper().replace(" ", "").lstrip(".")
    base, dot, ext = stripped.rpartition(".")
    if not dot:
        base, ext = stripped, ""
    clean = lambda part: "".join(c if c in SHORT_CHARS else "_" for c in part.replace(".", ""))
    base, ext = clean(base), clean(ext)
    lossy = (base[:8] + ("." + ext[:3] if ext else "")) != name.upper() or not base
    base, ext = (base or "_")[:8], ext[:3]
    plain = (base.ljust(8) + ext.ljust(3)).encode("ascii")
    if not lossy and plain not in taken:
        return plain
    for n in range(1, 1000000):
        tail = f"~{n}"
        candidate = ((base[:8 - len(tail)] + tail).ljust(8) + ext.ljust(3)).encode("ascii")
        if candidate not in taken:
            return candidate
    sys.exit(f"mkimage: no 8.3 name left for {name!r}")


def lfn_entries(name, name11):
    """The long-name entries for NAME, in the order they are stored: the last piece first. Each holds 13 UCS-2
    characters in three runs (bytes 1-10, 14-25, 28-31), its sequence number in byte 0 (40h added to the last), the
    attribute 0Fh, and in byte 13 the checksum of the 8.3 name whose entry follows them. A name that does not fill
    its last piece ends with a 0000h character, and the rest is FFFFh."""
    units = name.encode("utf-16-le")
    if len(units) // 2 != len(name) or not 1 <= len(name) <= LFN_MAX:
        sys.exit(f"mkimage: {name!r} cannot be a long name (1 to {LFN_MAX} characters, none beyond U+FFFF)")
    count = -(-len(name) // LFN_CHARS)
    if len(name) % LFN_CHARS:
        units += b"\0\0"
    units = units.ljust(count * LFN_CHARS * 2, b"\xff")
    entries = []
    for number in range(count, 0, -1):
        chars = units[(number - 1) * LFN_CHARS * 2:number * LFN_CHARS * 2]
        entry = bytearray(DIR_ENTRY)
        entry[0] = number | (LFN_LAST if number == count else 0)
        entry[1:11] = chars[0:10]
        entry[11] = ATTR_LFN
        entry[13] = checksum(name11)
        entry[14:26] = chars[10:22]
        entry[28:32] = chars[22:26]
        entries.append(bytes(entry))
    return entries


def name_entries(name, taken):
    """The directory entries naming NAME: its 8.3 name (11 bytes) and case byte, and the long-name entries before
    them (none when NAME is an 8.3 name as it stands). The 8.3 name is added to TAKEN."""
    exact = exact83(name)
    if exact and exact[0] not in taken:
        taken.add(exact[0])
        return [], exact[0], exact[1]
    name11 = short83(name, taken)
    taken.add(name11)
    return lfn_entries(name, name11), name11, 0


def set_fat12(fat, cluster, value):
    """Write a 12-bit FAT entry. Entries pair up in 3 bytes: an even entry takes the low 12 bits of the word at
    cluster * 3 / 2, an odd entry the high 12 bits."""
    at = cluster + cluster // 2
    if cluster % 2 == 0:
        fat[at] = value & 0xFF
        fat[at + 1] = (fat[at + 1] & 0xF0) | (value >> 8)
    else:
        fat[at] = (fat[at] & 0x0F) | ((value << 4) & 0xF0)
        fat[at + 1] = value >> 4


def dir_entry(name11, attribute, first_cluster=0, size=0, case=0):
    """One 32-byte 8.3 directory entry, as bytes: name, attribute, case byte (12), dates, first cluster (byte 26),
    size (byte 28)."""
    entry = bytearray(DIR_ENTRY)
    entry[0:11] = name11
    entry[11] = attribute
    entry[12] = case
    struct.pack_into("<H", entry, 16, FILE_DATE)          # created
    struct.pack_into("<H", entry, 18, FILE_DATE)          # last accessed
    struct.pack_into("<HH", entry, 22, 0, FILE_DATE)      # last written: time, date
    struct.pack_into("<HI", entry, 26, first_cluster, size)
    return bytes(entry)


def make_tree(files, dirs):
    """The directory tree: each directory a dict of name -> node; a node is a dict (a directory) or bytes. Names keep
    their case; two names that differ only in case are the same name, as FAT compares them."""
    def child(node, part, path):
        for name in node:
            if name.upper() == part.upper():
                return name
        if not part or part in (".", "..") or any(c in part for c in '\\:*?"<>|') or any(ord(c) < 32 for c in part):
            sys.exit(f"mkimage: {path}: {part!r} cannot be a FAT name")
        return part

    root = {}
    for path in dirs:
        node = root
        for part in path.split("/"):
            node = node.setdefault(child(node, part, path), {})
            if not isinstance(node, dict):
                sys.exit(f"mkimage: {path} is a file and a directory")
    for path, data in files:
        parts = path.split("/")
        node = root
        for part in parts[:-1]:
            node = node.setdefault(child(node, part, path), {})
            if not isinstance(node, dict):
                sys.exit(f"mkimage: {path}: {part} is a file")
        name = child(node, parts[-1], path)
        if name in node:
            sys.exit(f"mkimage: {path} is given twice")
        node[name] = data
    return root


def directory_names(directory):
    """Each name of DIRECTORY with its entries: (long-name entries, 8.3 name, case byte). Names that are 8.3 as they
    stand are given theirs first, so a made-up 8.3 name never takes one of them."""
    taken = set()
    names = {}
    exact = [name for name in directory if exact83(name)]
    for name in exact + [name for name in directory if name not in exact]:
        names[name] = name_entries(name, taken)
    return names


def build(boot, files=(), reverse_clusters=False, dirs=()):
    """Return the whole image as bytes. files: (path, contents) pairs; dirs: directory paths (made even if empty).
    reverse_clusters: give each file its clusters in descending order (its chain runs 4 -> 3 -> 2), so a reader that
    reads clusters in disk order instead of following the FAT gets the file wrong; for the tests."""
    bpb = read_bpb(boot)
    image = bytearray(bpb["total_sectors"] * SECTOR)  # every byte starts as zero: free clusters, empty entries
    image[0:SECTOR] = boot

    fat_start = bpb["reserved_sectors"] * SECTOR
    fat_bytes = bpb["sectors_per_fat"] * SECTOR
    root_start = fat_start + bpb["fat_count"] * fat_bytes
    data_start = root_start + bpb["root_entries"] * DIR_ENTRY
    cluster_bytes = bpb["sectors_per_cluster"] * SECTOR
    clusters = (len(image) - data_start) // cluster_bytes  # usable clusters: numbered 2 .. clusters + 1

    # FAT entries 0 and 1 are not clusters: they hold the media byte, then all ones.
    fat = bytearray(fat_bytes)
    fat[0:3] = bytes((bpb["media"], 0xFF, 0xFF))
    next_free = [2]

    def allocate(size, reverse=False):
        """Clusters for SIZE bytes, chained in the FAT; returns the first (0 for an empty file)."""
        count = -(-size // cluster_bytes)
        if next_free[0] + count - 2 > clusters:
            sys.exit("mkimage: the disk is full")
        chain = list(range(next_free[0], next_free[0] + count))
        next_free[0] += count
        if reverse:
            chain.reverse()
        for i, cluster in enumerate(chain):
            set_fat12(fat, cluster, chain[i + 1] if i < count - 1 else FAT12_END)
        return chain

    def write_chain(chain, data):
        for i, cluster in enumerate(chain):
            at = data_start + (cluster - 2) * cluster_bytes
            chunk = data[i * cluster_bytes:(i + 1) * cluster_bytes]
            image[at:at + len(chunk)] = chunk

    def place(directory, parent_cluster):
        """Give every child of DIRECTORY its clusters and contents; return its entries (without . and ..): for each
        child, its long-name entries and then its 8.3 entry."""
        entries = []
        names = directory_names(directory)
        for name, node in directory.items():
            lfn, name11, case = names[name]
            entries += lfn
            if isinstance(node, dict):
                chain = allocate((entry_count(node) + 2) * DIR_ENTRY)
                me = chain[0]
                body = dir_entry(b".          ", ATTR_DIRECTORY, me) + dir_entry(b"..         ", ATTR_DIRECTORY,
                                                                              parent_cluster)
                for child in place(node, me):
                    body += child
                write_chain(chain, body)
                entries.append(dir_entry(name11, ATTR_DIRECTORY, me, 0, case))
            else:
                chain = allocate(len(node), reverse_clusters)
                write_chain(chain, node)
                entries.append(dir_entry(name11, ATTR_ARCHIVE, chain[0] if chain else 0, len(node), case))
        return entries

    def entry_count(directory):
        """How many entries DIRECTORY's children take, long-name entries included."""
        return sum(len(lfn) + 1 for lfn, _, _ in directory_names(directory).values())

    # The root directory's first entry names the volume: attribute 08h, no clusters.
    entries = [dir_entry(bpb["volume_label"], ATTR_VOLUME)] + place(make_tree(files, dirs), 0)
    if len(entries) > bpb["root_entries"]:
        sys.exit("mkimage: too many files for the root directory")
    for copy in range(bpb["fat_count"]):
        at = fat_start + copy * fat_bytes
        image[at:at + fat_bytes] = fat
    for i, entry in enumerate(entries):
        image[root_start + i * DIR_ENTRY:root_start + (i + 1) * DIR_ENTRY] = entry
    return bytes(image)


def read_tree(top):
    """Files and directories under TOP, as (path, bytes) pairs and directory paths, with / between parts."""
    files, dirs = [], []
    for path in sorted(pathlib.Path(top).rglob("*")):
        rel = path.relative_to(top)
        if any(part.startswith(".") for part in rel.parts):
            continue
        if path.is_dir():
            dirs.append(rel.as_posix())
        else:
            files.append((rel.as_posix(), path.read_bytes()))
    return files, dirs


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--boot", required=True, help="the 512-byte boot sector (nasm -f bin output)")
    parser.add_argument("--out", required=True, help="the floppy image to write")
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH",
                        help="put the file at PATH on the disk as NAME (8.3 names, / between directories)")
    parser.add_argument("--tree", action="append", default=[], metavar="DIR",
                        help="put everything under DIR on the disk, directories too")
    args = parser.parse_args()
    with open(args.boot, "rb") as f:
        boot = f.read()
    files = []
    for spec in args.file:
        name, sep, path = spec.partition("=")
        if not sep:
            sys.exit(f"mkimage: --file wants NAME=PATH, not {spec!r}")
        with open(path, "rb") as f:
            files.append((name, f.read()))
    dirs = []
    for top in args.tree:
        tree_files, tree_dirs = read_tree(top)
        files += tree_files
        dirs += tree_dirs
    image = build(boot, files, dirs=dirs)
    with open(args.out, "wb") as f:
        f.write(image)


if __name__ == "__main__":
    main()
