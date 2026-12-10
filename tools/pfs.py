#!/usr/bin/env python3
"""tools/pfs.py: the perdia file system (pfs), read and written from the workstation.

Job: what tools/mkpfs.py, tools/fsck_pfs.py and tools/pfs_ls.py share: the format's constants and records (the
superblock, an inode, a directory entry), the MBR and its partition table, and the Image class, which opens a disk
image at a partition and reads and writes its blocks, inodes, bitmaps, files and directories. docs/PFS.md describes
the format; this file follows it field by field, and it is what the kernel's driver (step 11) is checked against.

A disk image is a file holding the disk's sectors in order, 512 bytes each: byte offset = LBA * 512. Sector 0 is the
MBR; the partition it describes starts at some LBA, and the file system counts its own BLOCKS of 1024 bytes (two
sectors) from that start: block n is at byte (start_lba * 512 + n * 1024). Every number on the disk is little-endian,
as the 286 keeps it in memory, so the kernel reads a 32-bit field as two words, low word first.

The Image class trusts what it reads only as far as the superblock check goes: fsck_pfs.py, which must look at
broken file systems, reads the records itself through the same functions and checks every pointer before following
it.
"""

import os
import stat as st
import struct

SECTOR = 512
BLOCK = 1024                            # bytes in a block (docs/PFS.md, "Block size")
SECTORS_PER_BLOCK = BLOCK // SECTOR
MAGIC = b"PFS\x1a"                      # the superblock's first 4 bytes; 1Ah stops a DOS "type" of the raw disk
VERSION = 1
STATE_CLEAN = 0x0001                    # superblock state: unmounted cleanly (clear while mounted read-write)
STATE_ERRORS = 0x0002                   # ... errors were found and not repaired
SUPERBLOCK_BLOCK = 1                    # block 0 is the partition's boot block
ROOT_INO = 1                            # inode numbers start at 1; 0 in a directory entry means "no inode"
INODE_SIZE = 64
INODES_PER_BLOCK = BLOCK // INODE_SIZE
INODE_LIMIT = 0xFFF0                    # inode numbers are 16 bits; a whole number of inode table blocks
N_DIRECT = 7                            # block pointers in an inode: 7 direct, then the indirect, the double indirect
IND = N_DIRECT
DIND = N_DIRECT + 1
N_PTRS = N_DIRECT + 2
PTR_SIZE = 4                            # a block number: 32 bits (a 112 MB disk has 114 741 blocks of 1 KB)
PTRS_PER_BLOCK = BLOCK // PTR_SIZE
MAX_FILE_BLOCKS = N_DIRECT + PTRS_PER_BLOCK + PTRS_PER_BLOCK * PTRS_PER_BLOCK
FAST_SYMLINK_MAX = N_PTRS * PTR_SIZE    # a symbolic link this short is kept in the pointers themselves
SYMLINK_MAX = BLOCK - 1                 # a longer one takes one block
SYMLINK_DEPTH = 8                       # links followed in one lookup before ELOOP
DIRENT_HEADER = 6                       # inode (2), record length (2), name length (1), type (1)
DIRENT_ALIGN = 2                        # entries start on even bytes: the 286 reads a word at once from there
NAME_MAX = 255
BITS_PER_BLOCK = BLOCK * 8
DEFAULT_BOOT_BLOCKS = 30                # blocks after the superblock kept for the boot loader's second stage
BOOT_AREA = SUPERBLOCK_BLOCK + 1        # the boot area's first block (docs/BOOT.md)
BOOT_STAGE_MAX = 30 * BLOCK             # the second stage's room in memory, 0000:8000-F7FF (boot/pfsboot.asm)
KERNEL_PATH = "/boot/kernel"            # where the second stage looks for the kernel (boot/pfsload.inc)
DEFAULT_BYTES_PER_INODE = 8192
DEFAULT_MAX_MOUNTS = 20                 # mounts between checks
LOST_FOUND = "lost+found"
LOST_FOUND_MODE = st.S_IFDIR | 0o700

# The type byte of a directory entry: ext2's numbers.
FILE_TYPES = {st.S_IFREG: 1, st.S_IFDIR: 2, st.S_IFCHR: 3, st.S_IFBLK: 4, st.S_IFIFO: 5, st.S_IFSOCK: 6,
              st.S_IFLNK: 7}

# The MBR: 446 bytes of boot code, four 16-byte partition entries, then 55h AAh.
MBR_CODE_SIZE = 446
MBR_TABLE = 446
MBR_ENTRY_SIZE = 16
MBR_ENTRIES = 4
MBR_SIGNATURE = b"\x55\xaa"
MBR_SIGNATURE_AT = 510
PARTITION_TYPE = 0x7F                   # perdiaOS's partition type (docs/PFS.md, "The partition table")
PARTITION_ACTIVE = 0x80
WHOLE_DEVICE = 0                        # "partition" 0: the whole image, which has no MBR (a pfs floppy)
FLOPPY_GEOMETRY = (80, 2, 18)           # a 1.44 MB floppy: 2880 sectors
CHS_LIMIT_CYLINDER = 1023               # a CHS field holds 10 bits of cylinder
PS2_GEOMETRY = (900, 15, 17)            # the PS/2 Model 30-286's 112 MB XTA disk (IBM type 9)
# Boot code until the loader exists (a later step): int 18h (the BIOS's "no bootable disk"), then cli, hlt, and a
# jump back to the hlt, should int 18h return.
MBR_STUB = bytes([0xCD, 0x18, 0xFA, 0xF4, 0xEB, 0xFD])

# The superblock: name and struct code of each field, in order (docs/PFS.md has their offsets).
SUPERBLOCK_FIELDS = (
    ("magic", "4s"), ("version", "H"), ("state", "H"), ("block_size", "H"), ("inode_size", "H"),
    ("blocks", "I"), ("inodes", "I"), ("free_blocks", "I"), ("free_inodes", "I"),
    ("boot_blocks", "H"), ("root_inode", "H"), ("block_bitmap", "I"), ("block_bitmap_blocks", "H"),
    ("inode_bitmap_blocks", "H"), ("inode_bitmap", "I"), ("inode_table", "I"), ("inode_table_blocks", "I"),
    ("first_data_block", "I"), ("mkfs_time", "I"), ("mount_time", "I"), ("write_time", "I"), ("check_time", "I"),
    ("mount_count", "H"), ("max_mount_count", "H"), ("features", "I"), ("label", "16s"), ("backup_block", "I"),
)
# The fields that never change after mkfs: what a copy of the superblock must agree with, whatever the counts and times.
STATIC_FIELDS = tuple(name for name, _ in SUPERBLOCK_FIELDS
                      if name not in ("state", "free_blocks", "free_inodes", "mount_time", "write_time", "check_time",
                                      "mount_count"))
SUPERBLOCK = struct.Struct("<" + "".join(code for _, code in SUPERBLOCK_FIELDS))
INODE = struct.Struct("<4H5I9I")        # mode links uid gid, size atime mtime ctime blocks, 9 pointers
DIRENT = struct.Struct("<HHBB")
PARTITION_ENTRY = struct.Struct("<B3sB3sII")
POINTERS = struct.Struct("<%dI" % PTRS_PER_BLOCK)


class FsError(Exception):
    """A file system that cannot be used as it is, or an operation that cannot be done (no space, no such file)."""


def ceil_div(a, b):
    return -(-a // b)


def bit_get(bitmap, n):
    return bitmap[n >> 3] >> (n & 7) & 1


def bit_put(bitmap, n, value):
    if value:
        bitmap[n >> 3] |= 1 << (n & 7)
    else:
        bitmap[n >> 3] &= ~(1 << (n & 7)) & 0xFF


class Superblock:
    """The superblock's fields as attributes, read from and written to its 1024 bytes."""

    def __init__(self, **fields):
        for name, _ in SUPERBLOCK_FIELDS:
            setattr(self, name, fields.get(name, b"" if name in ("magic", "label") else 0))

    @classmethod
    def from_bytes(cls, data):
        return cls(**dict(zip((name for name, _ in SUPERBLOCK_FIELDS), SUPERBLOCK.unpack_from(data))))

    def to_bytes(self):
        values = SUPERBLOCK.pack(*(getattr(self, name) for name, _ in SUPERBLOCK_FIELDS))
        return values + bytes(BLOCK - len(values))

    def problems(self):
        """What makes this superblock unusable, as a list of sentences (empty when it can be used)."""
        if self.magic != MAGIC:
            return [f"bad magic number {self.magic!r} (not a pfs file system)"]
        found = []
        if self.version != VERSION:
            found.append(f"version {self.version}, this tool reads version {VERSION}")
        if self.block_size != BLOCK or self.inode_size != INODE_SIZE:
            found.append(f"block size {self.block_size} / inode size {self.inode_size}, expected {BLOCK} / {INODE_SIZE}")
        expect = layout(self.blocks, self.inodes, self.boot_blocks)
        for name, value in expect.items():
            if getattr(self, name) != value:
                found.append(f"{name} is {getattr(self, name)}, the sizes give {value}")
        if self.root_inode != ROOT_INO:
            found.append(f"root inode {self.root_inode}, expected {ROOT_INO}")
        if not 0 < self.inodes <= INODE_LIMIT or self.inodes % INODES_PER_BLOCK:
            found.append(f"inode count {self.inodes} is not a multiple of {INODES_PER_BLOCK} up to {INODE_LIMIT}")
        if self.backup_block not in (0, self.blocks - 1):
            found.append(f"backup superblock in block {self.backup_block}, expected 0 or {self.blocks - 1}")
        if expect["first_data_block"] >= self.blocks - (1 if self.backup_block else 0):
            found.append(f"{self.blocks} blocks leave no room for data")
        return found

    def same_layout(self, other):
        """True when other agrees with this superblock in every field that mkfs sets (the counts and times aside)."""
        return all(getattr(self, name) == getattr(other, name) for name in STATIC_FIELDS)


def layout(blocks, inodes, boot_blocks):
    """Where each area starts, for a file system of these sizes: the superblock fields the sizes decide."""
    block_bitmap = SUPERBLOCK_BLOCK + 1 + boot_blocks
    block_bitmap_blocks = ceil_div(blocks, BITS_PER_BLOCK)
    inode_bitmap = block_bitmap + block_bitmap_blocks
    inode_bitmap_blocks = ceil_div(inodes, BITS_PER_BLOCK)
    inode_table = inode_bitmap + inode_bitmap_blocks
    inode_table_blocks = ceil_div(inodes, INODES_PER_BLOCK)
    return dict(block_bitmap=block_bitmap, block_bitmap_blocks=block_bitmap_blocks, inode_bitmap=inode_bitmap,
                inode_bitmap_blocks=inode_bitmap_blocks, inode_table=inode_table,
                inode_table_blocks=inode_table_blocks, first_data_block=inode_table + inode_table_blocks)


class Inode:
    """One inode's fields; ptrs holds the 9 block pointers (or a short symlink's text, or a device number)."""

    def __init__(self, mode=0, links=0, uid=0, gid=0, size=0, atime=0, mtime=0, ctime=0, blocks=0, ptrs=None):
        self.mode, self.links, self.uid, self.gid = mode, links, uid, gid
        self.size, self.atime, self.mtime, self.ctime, self.blocks = size, atime, mtime, ctime, blocks
        self.ptrs = list(ptrs) if ptrs else [0] * N_PTRS

    @classmethod
    def from_bytes(cls, data):
        values = INODE.unpack_from(data)
        return cls(*values[:9], ptrs=values[9:])

    def to_bytes(self):
        return INODE.pack(self.mode, self.links, self.uid, self.gid, self.size, self.atime, self.mtime, self.ctime,
                          self.blocks, *self.ptrs)

    @property
    def kind(self):
        return st.S_IFMT(self.mode)

    def is_dir(self):
        return self.kind == st.S_IFDIR

    def is_symlink(self):
        return self.kind == st.S_IFLNK

    def is_device(self):
        return self.kind in (st.S_IFCHR, st.S_IFBLK)

    def has_blocks(self):
        """True when the pointers point at blocks: not a device, a FIFO, a socket or a short symlink."""
        if self.kind in (st.S_IFREG, st.S_IFDIR):
            return True
        return self.is_symlink() and self.size > FAST_SYMLINK_MAX

    def fast_symlink(self):
        return struct.pack("<9I", *self.ptrs)[:self.size]

    def set_fast_symlink(self, target):
        self.ptrs = list(struct.unpack("<9I", target.ljust(FAST_SYMLINK_MAX, b"\0")))


def dirent_size(name_len):
    """The bytes an entry with a name this long needs: the header and the name, rounded up to DIRENT_ALIGN."""
    return (DIRENT_HEADER + name_len + DIRENT_ALIGN - 1) & ~(DIRENT_ALIGN - 1)


def parse_dir_block(data):
    """The entries of one directory block, as (offset, inode, rec_len, name, type), and the first problem seen.

    Every entry must stay inside the block, have an even record length that holds its name, and a name of 1 to 255
    bytes; reading stops at the first entry that does not (the problem is then a sentence, else None)."""
    entries, offset = [], 0
    while offset < BLOCK:
        if offset + DIRENT_HEADER > BLOCK:
            return entries, f"entry at {offset} runs past the block"
        ino, rec_len, name_len, ftype = DIRENT.unpack_from(data, offset)
        if rec_len < DIRENT_HEADER or rec_len % DIRENT_ALIGN or offset + rec_len > BLOCK:
            return entries, f"entry at {offset} has record length {rec_len}"
        if ino and (name_len == 0 or dirent_size(name_len) > rec_len):
            return entries, f"entry at {offset} has name length {name_len} in a record of {rec_len}"
        name = bytes(data[offset + DIRENT_HEADER:offset + DIRENT_HEADER + name_len])
        entries.append((offset, ino, rec_len, name, ftype))
        offset += rec_len
    return entries, None


def lba_to_chs(lba, geometry):
    """The 3 bytes of a partition entry's CHS field for an LBA (head; sector and cylinder bits 8-9; cylinder)."""
    cylinders, heads, sectors = geometry
    cylinder, rest = divmod(lba, heads * sectors)
    head, sector = divmod(rest, sectors)
    if cylinder > CHS_LIMIT_CYLINDER:
        return bytes([0xFE, 0xFF, 0xFF])        # past what CHS can say: the LBA fields count
    return bytes([head, (sector + 1) | (cylinder >> 8) << 6, cylinder & 0xFF])


def make_mbr(geometry, start, count, ptype=PARTITION_TYPE, code=MBR_STUB):
    """A 512-byte MBR with one active partition of ptype from LBA start, count sectors long."""
    if len(code) > MBR_CODE_SIZE:
        raise FsError(f"boot code of {len(code)} bytes does not fit the MBR's {MBR_CODE_SIZE}")
    mbr = bytearray(SECTOR)
    mbr[:len(code)] = code
    mbr[MBR_TABLE:MBR_TABLE + MBR_ENTRY_SIZE] = PARTITION_ENTRY.pack(
        PARTITION_ACTIVE, lba_to_chs(start, geometry), ptype, lba_to_chs(start + count - 1, geometry), start, count)
    mbr[MBR_SIGNATURE_AT:] = MBR_SIGNATURE
    return bytes(mbr)


def read_partitions(f):
    """The MBR's partition entries as (number 1-4, status, type, start LBA, sectors); empty ones are left out."""
    f.seek(0)
    mbr = f.read(SECTOR)
    if len(mbr) < SECTOR or mbr[MBR_SIGNATURE_AT:] != MBR_SIGNATURE:
        raise FsError("no MBR: sector 0 does not end in 55h AAh")
    found = []
    for number in range(1, MBR_ENTRIES + 1):
        at = MBR_TABLE + (number - 1) * MBR_ENTRY_SIZE
        status, _, ptype, _, start, count = PARTITION_ENTRY.unpack_from(mbr, at)
        if ptype:
            found.append((number, status, ptype, start, count))
    return found


def find_partition(f, number):
    """The start LBA and length in sectors of partition number (1-4) of the image open as f. Number 0
    (WHOLE_DEVICE) is the whole image, which then has no MBR: a pfs floppy (docs/PFS.md, "Whole-device volumes")."""
    if number == WHOLE_DEVICE:
        f.seek(0, os.SEEK_END)
        return 0, f.tell() // SECTOR
    for entry in read_partitions(f):
        if entry[0] == number:
            return entry[3], entry[4]
    raise FsError(f"partition {number} is empty")


def find_clear(bitmap, start, end, low):
    """The first clear bit from start to end, then from low to start (a next-fit search); None when all are set."""
    for first, last in ((start, end), (low, start)):
        n = first
        while n < last:
            if bitmap[n >> 3] == 0xFF:
                n = (n | 7) + 1
            elif bit_get(bitmap, n):
                n += 1
            else:
                return n
    return None


class Image:
    """A pfs file system on partition number partition (1-4) of a disk image.

    With check (the default) the superblock must pass Superblock.problems() and the bitmaps are read into memory;
    flush() writes them back with the free counts and the superblock. Allocation is next-fit from the last block
    handed out, so a file copied in whole lies in consecutive blocks."""

    def __init__(self, path, partition=1, writable=False, check=True, from_backup=False):
        self.file = open(path, "r+b" if writable else "rb")
        start, self.sectors = find_partition(self.file, partition)
        self.offset = start * SECTOR
        self.sb = Superblock.from_bytes(self.read_block(self.partition_blocks() - 1 if from_backup
                                                        else SUPERBLOCK_BLOCK))
        self.block_map = self.inode_map = None
        if check:
            problems = self.sb.problems()
            if problems:
                self.file.close()
                raise FsError(f"{path}: partition {partition}: " + "; ".join(problems))
            self.load_bitmaps()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.file.close()

    def close(self):
        self.file.close()

    # --- blocks, inodes, bitmaps -----------------------------------------------------------------------------------

    def partition_blocks(self):
        """The 1 KB blocks the partition holds (an odd last sector is not used)."""
        return self.sectors // SECTORS_PER_BLOCK

    def read_block(self, n):
        self.file.seek(self.offset + n * BLOCK)
        return self.file.read(BLOCK).ljust(BLOCK, b"\0")

    def write_block(self, n, data):
        assert len(data) == BLOCK and 0 <= n < max(self.sb.blocks, SUPERBLOCK_BLOCK + 1)
        self.file.seek(self.offset + n * BLOCK)
        self.file.write(data)

    def read_area(self, first, count):
        self.file.seek(self.offset + first * BLOCK)
        return bytearray(self.file.read(count * BLOCK).ljust(count * BLOCK, b"\0"))

    def write_area(self, first, data):
        self.file.seek(self.offset + first * BLOCK)
        self.file.write(data)

    def inode_at(self, ino):
        return self.offset + self.sb.inode_table * BLOCK + (ino - 1) * INODE_SIZE

    def read_inode(self, ino):
        self.file.seek(self.inode_at(ino))
        return Inode.from_bytes(self.file.read(INODE_SIZE).ljust(INODE_SIZE, b"\0"))

    def write_inode(self, ino, inode):
        self.file.seek(self.inode_at(ino))
        self.file.write(inode.to_bytes())

    def load_bitmaps(self):
        self.block_map = self.read_area(self.sb.block_bitmap, self.sb.block_bitmap_blocks)
        self.inode_map = self.read_area(self.sb.inode_bitmap, self.sb.inode_bitmap_blocks)
        self.next_block = self.sb.first_data_block

    def format_bitmaps(self):
        """Fresh bitmaps: the blocks before the data area in use, and the bits past the last block and the last
        inode set, so that no search ever hands them out (as ext2 does)."""
        self.block_map = bytearray(self.sb.block_bitmap_blocks * BLOCK)
        self.inode_map = bytearray(self.sb.inode_bitmap_blocks * BLOCK)
        reserved = list(range(self.sb.first_data_block)) + list(range(self.sb.blocks, len(self.block_map) * 8))
        for n in reserved + ([self.sb.backup_block] if self.sb.backup_block else []):
            bit_put(self.block_map, n, 1)
        for n in range(self.sb.inodes, len(self.inode_map) * 8):
            bit_put(self.inode_map, n, 1)
        self.next_block = self.sb.first_data_block

    def free_counts(self):
        """(free blocks, free inodes) as the bitmaps say: their clear bits (the padding bits are set)."""
        def clear_bits(bitmap):
            return len(bitmap) * 8 - int.from_bytes(bitmap, "little").bit_count()
        return clear_bits(self.block_map), clear_bits(self.inode_map)

    def flush(self):
        self.sb.free_blocks, self.sb.free_inodes = self.free_counts()
        self.write_area(self.sb.block_bitmap, self.block_map)
        self.write_area(self.sb.inode_bitmap, self.inode_map)
        self.write_block(SUPERBLOCK_BLOCK, self.sb.to_bytes())
        if self.sb.backup_block:
            self.write_block(self.sb.backup_block, self.sb.to_bytes())      # the copy follows the superblock
        self.file.flush()

    def alloc_block(self):
        n = find_clear(self.block_map, self.next_block, self.sb.blocks, self.sb.first_data_block)
        if n is None:
            raise FsError("No space left on device (no free block)")
        bit_put(self.block_map, n, 1)
        self.next_block = n + 1
        return n

    def free_block(self, n):
        bit_put(self.block_map, n, 0)

    def alloc_inode(self):
        n = find_clear(self.inode_map, 0, self.sb.inodes, 0)
        if n is None:
            raise FsError("No space left on device (no free inode)")
        bit_put(self.inode_map, n, 1)
        return n + 1

    def free_inode(self, ino):
        bit_put(self.inode_map, ino - 1, 0)

    def valid_block(self, n):
        """True for a block of the data area (not the superblock's copy at the end, when there is one)."""
        return self.sb.first_data_block <= n < self.sb.blocks and n != self.sb.backup_block

    def read_backup(self):
        """The superblock copy the volume's last block holds, as the partition's size says where it is."""
        return Superblock.from_bytes(self.read_block(self.partition_blocks() - 1))

    # --- a file's blocks -------------------------------------------------------------------------------------------

    def new_block(self, inode):
        """A newly allocated block, zeroed on the disk, counted in inode.blocks."""
        n = self.alloc_block()
        self.write_block(n, bytes(BLOCK))
        inode.blocks += 1
        return n

    def bmap(self, inode, index, alloc=False):
        """The block holding block index of a file (0 for a hole). With alloc a hole is filled, and the indirect
        blocks on the way are made; the caller writes the inode back."""
        if index < N_DIRECT:
            if not inode.ptrs[index] and alloc:
                inode.ptrs[index] = self.new_block(inode)
            return inode.ptrs[index]
        index -= N_DIRECT
        if index < PTRS_PER_BLOCK:
            slot, chain = IND, (index,)
        elif index - PTRS_PER_BLOCK < PTRS_PER_BLOCK * PTRS_PER_BLOCK:
            slot, chain = DIND, divmod(index - PTRS_PER_BLOCK, PTRS_PER_BLOCK)
        else:
            raise FsError("File too large")
        block = inode.ptrs[slot]
        if not block:
            if not alloc:
                return 0
            block = inode.ptrs[slot] = self.new_block(inode)
        for k in chain:
            table = list(POINTERS.unpack(self.read_block(block)))
            if not table[k]:
                if not alloc:
                    return 0
                table[k] = self.new_block(inode)
                self.write_block(block, POINTERS.pack(*table))
            block = table[k]
        return block

    def walk(self, inode, valid=None):
        """Every block a file holds, as (role, index, block, holder): role "data" (index: its place in the file),
        "ind" or "dind" (index None); holder says where the pointer is, ("inode", slot) or ("block", block, slot).
        An indirect block that valid() refuses is yielded but not read."""
        valid = valid or self.valid_block
        if not inode.has_blocks():
            return
        for slot in range(N_DIRECT):
            if inode.ptrs[slot]:
                yield "data", slot, inode.ptrs[slot], ("inode", slot)
        tables = []
        if inode.ptrs[IND]:
            yield "ind", None, inode.ptrs[IND], ("inode", IND)
            tables.append((inode.ptrs[IND], N_DIRECT))
        if inode.ptrs[DIND]:
            yield "dind", None, inode.ptrs[DIND], ("inode", DIND)
            if valid(inode.ptrs[DIND]):
                outer = POINTERS.unpack(self.read_block(inode.ptrs[DIND]))
                for k, block in enumerate(outer):
                    if block:
                        yield "ind", None, block, ("block", inode.ptrs[DIND], k)
                        tables.append((block, N_DIRECT + PTRS_PER_BLOCK + k * PTRS_PER_BLOCK))
        for table, first in tables:
            if valid(table):
                for k, block in enumerate(POINTERS.unpack(self.read_block(table))):
                    if block:
                        yield "data", first + k, block, ("block", table, k)

    def set_pointer(self, inode, holder, value):
        """Set the pointer at holder (from walk) to value; an inode's pointer is changed in inode, to be written back."""
        if holder[0] == "inode":
            inode.ptrs[holder[1]] = value
        else:
            table = list(POINTERS.unpack(self.read_block(holder[1])))
            table[holder[2]] = value
            self.write_block(holder[1], POINTERS.pack(*table))

    def clear_pointer(self, inode, holder):
        self.set_pointer(inode, holder, 0)

    def read_data(self, inode):
        """A file's bytes (a hole reads as zeros); a symbolic link's target."""
        if inode.is_symlink() and not inode.has_blocks():
            return inode.fast_symlink()
        blocks = {index: block for role, index, block, _ in self.walk(inode) if role == "data"}
        parts = (self.read_block(blocks[i]) if i in blocks else bytes(BLOCK) for i in range(ceil_div(inode.size, BLOCK)))
        return b"".join(parts)[:inode.size]

    def write_data(self, inode, data):
        """Write data as a new file's contents. A block of zeros is left a hole, as cp --sparse=always does."""
        zero = bytes(BLOCK)
        for index in range(ceil_div(len(data), BLOCK)):
            chunk = data[index * BLOCK:(index + 1) * BLOCK].ljust(BLOCK, b"\0")
            if chunk != zero:
                self.write_block(self.bmap(inode, index, alloc=True), chunk)
        inode.size = len(data)

    # --- directories -----------------------------------------------------------------------------------------------

    def dir_blocks(self, inode):
        return [self.bmap(inode, index) for index in range(inode.size // BLOCK)]

    def entries(self, inode):
        """(name, inode number, type) of each entry of a directory, "." and ".." first. Names are bytes on the disk;
        they come back as str (UTF-8, with undecodable bytes kept as surrogates)."""
        for block in self.dir_blocks(inode):
            found, problem = parse_dir_block(self.read_block(block))
            if problem:
                raise FsError(f"directory block {block}: {problem}")
            for _, ino, _, name, ftype in found:
                if ino:
                    yield name.decode("utf-8", "surrogateescape"), ino, ftype

    def find(self, inode, name):
        for entry_name, ino, _ in self.entries(inode):
            if entry_name == name:
                return ino
        return None

    def add_entry(self, dir_ino, name, ino, ftype):
        """Put the entry name -> ino in directory dir_ino: in the first gap big enough (the slack after an entry,
        or an empty entry), else in a new block at the directory's end."""
        raw = name.encode("utf-8", "surrogateescape")
        if not 0 < len(raw) <= NAME_MAX or b"/" in raw or b"\0" in raw or name in (".", ".."):
            raise FsError(f"{name!r}: not a name a directory can hold")
        need = dirent_size(len(raw))
        directory = self.read_inode(dir_ino)
        if self.find(directory, name) is not None:
            raise FsError(f"{name}: File exists")
        for block in self.dir_blocks(directory):
            data = bytearray(self.read_block(block))
            for offset, other, rec_len, other_name, other_type in parse_dir_block(data)[0]:
                used = dirent_size(len(other_name)) if other else 0
                if rec_len - used >= need:
                    if other:
                        DIRENT.pack_into(data, offset, other, used, len(other_name), other_type)
                    self.pack_entry(data, offset + used, ino, rec_len - used, raw, ftype)
                    self.write_block(block, data)
                    return
        data = bytearray(BLOCK)
        self.pack_entry(data, 0, ino, BLOCK, raw, ftype)
        block = self.bmap(directory, directory.size // BLOCK, alloc=True)
        self.write_block(block, data)
        directory.size += BLOCK
        self.write_inode(dir_ino, directory)

    @staticmethod
    def pack_entry(data, offset, ino, rec_len, raw, ftype):
        DIRENT.pack_into(data, offset, ino, rec_len, len(raw), ftype)
        data[offset + DIRENT_HEADER:offset + DIRENT_HEADER + len(raw)] = raw

    def remove_entry(self, dir_ino, name):
        """Take name out of directory dir_ino: its record joins the one before it, or, first in its block, is
        marked empty (inode 0). Returns the inode number it held."""
        raw = name.encode("utf-8", "surrogateescape")
        for block in self.dir_blocks(self.read_inode(dir_ino)):
            data = bytearray(self.read_block(block))
            before = None
            for offset, ino, rec_len, entry_name, _ in parse_dir_block(data)[0]:
                if ino and entry_name == raw:
                    if before is None:
                        DIRENT.pack_into(data, offset, 0, rec_len, 0, 0)
                    else:
                        prev_ino, prev_len, prev_name_len, prev_type = DIRENT.unpack_from(data, before)
                        DIRENT.pack_into(data, before, prev_ino, prev_len + rec_len, prev_name_len, prev_type)
                    self.write_block(block, data)
                    return ino
                before = offset
        raise FsError(f"{name}: No such file or directory")

    # --- files and directories by name -----------------------------------------------------------------------------

    def new_inode(self, mode, uid, gid, times, links):
        atime, mtime, ctime = times
        return self.alloc_inode(), Inode(mode, links, uid, gid, 0, atime, mtime, ctime)

    def mkdir(self, parent, name, mode=0o755, uid=0, gid=0, times=(0, 0, 0)):
        """Make directory name in parent (parent None: the root, its own parent), with its "." and "..". The new
        inode and its block are written before the entry naming it (docs/PFS.md, "Order of writes")."""
        ino, inode = self.new_inode(st.S_IFDIR | mode & 0o7777, uid, gid, times, links=2)
        data = bytearray(BLOCK)
        self.pack_entry(data, 0, ino, dirent_size(1), b".", FILE_TYPES[st.S_IFDIR])
        self.pack_entry(data, dirent_size(1), parent or ino, BLOCK - dirent_size(1), b"..", FILE_TYPES[st.S_IFDIR])
        self.write_block(self.bmap(inode, 0, alloc=True), data)
        inode.size = BLOCK
        self.write_inode(ino, inode)
        if parent:
            self.add_entry(parent, name, ino, FILE_TYPES[st.S_IFDIR])
            parent_inode = self.read_inode(parent)
            parent_inode.links += 1
            self.write_inode(parent, parent_inode)
        return ino

    def create(self, parent, name, mode, data=b"", uid=0, gid=0, times=(0, 0, 0), rdev=0):
        """Make a file that is not a directory: regular (data: its contents), a symbolic link (data: its target),
        a device (rdev: major * 256 + minor, kept in the first pointer), a FIFO or a socket."""
        ino, inode = self.new_inode(mode, uid, gid, times, links=1)
        if inode.is_symlink():
            if not 0 < len(data) <= SYMLINK_MAX:
                raise FsError(f"{name}: a symbolic link's target must be 1 to {SYMLINK_MAX} bytes")
            if len(data) <= FAST_SYMLINK_MAX:
                inode.set_fast_symlink(data)
                inode.size = len(data)
            else:
                self.write_data(inode, data)
        elif inode.kind == st.S_IFREG:
            self.write_data(inode, data)
        elif inode.is_device():
            inode.ptrs[0] = rdev
        self.write_inode(ino, inode)
        self.add_entry(parent, name, ino, FILE_TYPES[inode.kind])
        return ino

    def link(self, parent, name, ino):
        """A hard link: one more name for inode ino. The link count goes up before the entry is written."""
        inode = self.read_inode(ino)
        inode.links += 1
        self.write_inode(ino, inode)
        self.add_entry(parent, name, ino, FILE_TYPES[inode.kind])

    def lookup(self, path, follow=True, depth=0):
        """The inode number at path (from the root). Symbolic links on the way are followed; the last one too when
        follow is set."""
        parts = [part for part in path.split("/") if part]
        ino = ROOT_INO
        for i, part in enumerate(parts):
            directory = self.read_inode(ino)
            if not directory.is_dir():
                raise FsError(f"{path}: Not a directory")
            child = self.find(directory, part)
            if child is None:
                raise FsError(f"{path}: No such file or directory")
            node = self.read_inode(child)
            if node.is_symlink() and (follow or i < len(parts) - 1):
                if depth >= SYMLINK_DEPTH:
                    raise FsError(f"{path}: Too many levels of symbolic links")
                target = self.read_data(node).decode("utf-8", "surrogateescape")
                if not target.startswith("/"):
                    target = "/".join(parts[:i] + [target])
                return self.lookup("/".join([target] + parts[i + 1:]), follow, depth + 1)
            ino = child
        return ino


def write_boot_code(image, code):
    """Write a partition's loader, as boot/pfsboot.asm builds it: its first block (the boot block, which the MBR loads
    and which ends its first sector with 55h AAh) to block 0, and the rest (the second stage) to the boot area, blocks
    2 on (docs/BOOT.md)."""
    boot, stage = code[:BLOCK], code[BLOCK:]
    if len(boot) < BLOCK or boot[MBR_SIGNATURE_AT:SECTOR] != MBR_SIGNATURE:
        raise FsError("boot code must be at least one block, its first sector ending in 55h AAh")
    room = min(image.sb.boot_blocks * BLOCK, BOOT_STAGE_MAX)
    if len(stage) > room:
        raise FsError(f"a second stage of {len(stage)} bytes does not fit the boot area's {room}")
    image.write_block(0, boot)
    for n in range(ceil_div(len(stage), BLOCK)):
        image.write_block(BOOT_AREA + n, stage[n * BLOCK:(n + 1) * BLOCK].ljust(BLOCK, b"\0"))


def make_fs(path, partition=1, inodes=None, bytes_per_inode=DEFAULT_BYTES_PER_INODE,
            boot_blocks=DEFAULT_BOOT_BLOCKS, label=b"", now=0, zero=True, backup=True):
    """Make an empty pfs on a partition of an existing image: the superblock, the bitmaps, the root directory and
    /lost+found. zero writes zeros over the boot block, the boot area, the bitmaps and the inode table first (not
    needed in a new sparse image, where they read as zeros). backup keeps the partition's last block for a copy of the
    superblock (docs/PFS.md, "The superblock's copy"). Returns the Image, open for writing."""
    with open(path, "r+b") as f:
        start, count = find_partition(f, partition)
        blocks = count // SECTORS_PER_BLOCK
        if inodes is None:
            inodes = blocks * BLOCK // bytes_per_inode
        inodes = min(INODE_LIMIT, max(INODES_PER_BLOCK, ceil_div(inodes, INODES_PER_BLOCK) * INODES_PER_BLOCK))
        sb = Superblock(magic=MAGIC, version=VERSION, state=STATE_CLEAN, block_size=BLOCK, inode_size=INODE_SIZE,
                        blocks=blocks, inodes=inodes, boot_blocks=boot_blocks, root_inode=ROOT_INO,
                        mkfs_time=now, write_time=now, check_time=now, max_mount_count=DEFAULT_MAX_MOUNTS,
                        label=label, backup_block=blocks - 1 if backup else 0, **layout(blocks, inodes, boot_blocks))
        problems = sb.problems()
        if problems:
            raise FsError("; ".join(problems))
        if zero:
            f.seek(start * SECTOR)
            for _ in range(sb.first_data_block):
                f.write(bytes(BLOCK))
        f.seek(start * SECTOR + SUPERBLOCK_BLOCK * BLOCK)
        f.write(sb.to_bytes())
    image = Image(path, partition, writable=True, check=False)
    image.format_bitmaps()
    times = (now, now, now)
    if image.mkdir(None, "/", 0o755, times=times) != ROOT_INO:
        raise FsError("the root directory did not get inode 1")
    image.mkdir(ROOT_INO, LOST_FOUND, LOST_FOUND_MODE, times=times)
    image.flush()
    return image


def mode_string(mode):
    """ls -l's ten characters for a mode: the type, then rwx for the owner, the group and others."""
    kinds = {st.S_IFDIR: "d", st.S_IFLNK: "l", st.S_IFCHR: "c", st.S_IFBLK: "b", st.S_IFIFO: "p", st.S_IFSOCK: "s"}
    text = kinds.get(st.S_IFMT(mode), "-")
    for shift in (6, 3, 0):
        bits = mode >> shift & 7
        text += ("r" if bits & 4 else "-") + ("w" if bits & 2 else "-") + ("x" if bits & 1 else "-")
    return text
