# pfs: the perdia file system

Decided 2026-12-07: perdiaOS's hard disk carries a file system of its own, **pfs** (the perdia file system), on UNIX
lines: inodes, directories that are files of variable-length entries, names up to 255 bytes, hard and symbolic links,
permissions and three times per file, checked and repaired by an fsck of its own (PLAN.md, "File systems"; step 11).
It is designed for the machine it runs on: a 286 at 16 MHz with 2 MB of memory and a 112 MB XTA disk (900 cylinders
x 15 heads x 17 sectors of 512 bytes, IBM drive type 9), driven by 16-bit code that does 32-bit arithmetic in pairs
of registers.

The host tools came before the kernel's driver, so the format was fixed and tested first and the kernel was written
against it. Decided 2026-12-07: the kernel reads pfs from a floppy before the hard disk driver exists (step 11): a
1.44 MB floppy in drive B: carries a whole-device volume ("Whole-device volumes", below), mounted on /mnt ("In the
kernel", below): read-only at first, read and written since step 11c (2026-12-10).

| Tool | Job |
|---|---|
| `tools/pfs.py` | the format in code: constants, records, the MBR, reading and writing an image (shared by the others) |
| `tools/mkpfs.py` | make a disk image (or a partition of one) with an empty pfs, and copy a host directory into it |
| `tools/fsck_pfs.py` | check an image; `--repair` fixes what can be fixed safely |
| `tools/pfs_ls.py` | look inside an image: `info`, `ls -l`, `cat`, `stat`, `find` |

    tools/mkpfs.py --out build/hdd.img --tree disk        # the PS/2's whole disk, sparse (a few hundred KB on the host)
    tools/pfs_ls.py build/hdd.img ls -l /etc
    tools/fsck_pfs.py build/hdd.img                       # "clean", exit 0
    tools/mkpfs.py --out fd.img --no-mbr --geometry 80,2,18 --boot-blocks 0 --tree DIR   # a 1.44 MB pfs floppy
    tools/fsck_pfs.py fd.img --partition 0                # --partition 0: the whole image, no MBR

All numbers on the disk are little-endian, as the 286 keeps them in memory: a 32-bit field is read as two words, low
word first, into DX:AX.

## The partition table
Sector 0 of the disk is the classic PC **MBR**: 446 bytes of boot code, four 16-byte partition entries at offset 446,
and 55h AAh at 510. Each entry is: status (80h active), the first sector as CHS (3 bytes), the type, the last sector
as CHS, the first sector as an LBA (32 bits) and the length in sectors (32 bits).

| | Value on the PS/2's disk |
|---|---|
| Partition 1 | active (80h), type **7Fh**, LBA 17 to 229 499: 229 483 sectors |
| CHS of its first sector | cylinder 0, head 1, sector 1 (bytes 01 01 00) |
| CHS of its last sector | cylinder 899, head 14, sector 17 (bytes 0E D1 83) |

- Decided 2026-12-07: **the partition type is 7Fh.** No released system uses it (it was set aside for "alternative
  OS development", for systems such as this one), so no other system will try to mount a pfs partition, and Linux's
  fdisk shows it as "unknown" and leaves it alone.
- The partition starts on the second track (head 1), as DOS's FDISK placed partitions: the rest of the first track
  (sectors 1-16) stays free for a boot loader, besides the MBR's own 446 bytes.
- mkpfs's MBR code is 6 bytes unless told otherwise: `int 18h` (the BIOS's "no bootable disk": IBM's BIOS starts
  ROM BASIC or asks for a disk), then `cli`, `hlt` and a jump back to the `hlt`. `mkpfs --mbr-code build/mbr.bin`
  puts the MBR that boots the active partition there (boot/mbr.asm; docs/BOOT.md).
- A partition's sector count is turned into 1 KB blocks by halving; an odd last sector is not used.

## Whole-device volumes (floppies)
Decided 2026-12-07: a pfs volume may also fill a whole disk with no MBR, as ext2 fills a floppy: block 0 (the boot
block) is sectors 0-1, the superblock sectors 2-3, and so on, the partition's start being LBA 0. `mkpfs --no-mbr`
makes such an image; `fsck_pfs` and `pfs_ls` read it with `--partition 0`. A 1.44 MB floppy (80 cylinders, 2 heads,
18 sectors a track: 2880 sectors) holds 1440 blocks; with `--boot-blocks 0` the bitmaps start at block 2, and the
default of one inode per 8 KB gives 192 inodes in 12 blocks, so data starts at block 16. A floppy has no BPB, so the
kernel learns its geometry by reading sector 1 of cylinder 0 at each data rate in turn (kernel/storage/disk.inc,
`disk_probe`). The test floppy is made by `tests/pfs_floppy.py`.

## Block size
Decided 2026-12-07: **blocks are 1024 bytes** (two sectors), as Minix and ext2 chose for disks of this size.

| Block size | For | Against |
|---|---|---|
| 512 | no waste beyond the sector; one block = one sector | 229 483 blocks to count; an indirect block holds only 128 pointers, so the double indirect reaches 16 MB per file; twice the bookkeeping per byte read |
| **1024** | 256 pointers per block (a byte's worth: the split of a block index is a byte move, no division); files up to 64 MB; a 64 KB segment holds 64 cache buffers; small files waste 512 bytes on average | 114 741 blocks do not fit 16 bits, so block numbers are 32-bit |
| 2048 | 57 370 blocks would fit 16-bit block numbers | twice the waste per small file (the system's files are mostly a few KB); half as many buffers in the same memory |
| 4096 | fewer, larger transfers | 2 KB waste per file on a 112 MB disk; 16 buffers per 64 KB segment |

A 286 with 2 MB holds a cache of a hundred or so blocks; with small blocks each of them is more often the right one.
The 32-bit block numbers cost an ADD/ADC pair where a 16-bit number would cost one ADD, and keep the format good for
disks of any size the machine can take.

## The partition, block by block
Block n of the file system is at LBA (partition start + 2n).

| Blocks | What | On the PS/2's disk |
|---|---|---|
| 0 | boot block: the partition's own boot record, which the MBR loads (boot/pfsboot.asm; docs/BOOT.md) | 0 |
| 1 | the superblock | 1 |
| 2 .. 1 + boot_blocks | the boot area: the loader's second stage, which finds /boot/kernel (`--boot-blocks`, 30 by default; `--boot-code` writes it and block 0) | 2-31 |
| block_bitmap .. | the block bitmap: one bit per block of the file system | 32-46 (15 blocks) |
| inode_bitmap .. | the inode bitmap: one bit per inode | 47-48 (2 blocks) |
| inode_table .. | the inode table: 16 inodes of 64 bytes per block | 49-945 (897 blocks, 14 352 inodes) |
| first_data_block .. | data: directories, files, indirect blocks | 946-114 739 |
| blocks - 1 | a copy of the superblock ("The superblock's copy", below) | 114 740 |

The whole of the metadata is 946 KB, 0.8% of the disk. Every area's place follows from three numbers (blocks, inodes,
boot_blocks), so fsck works them out again and compares (`layout()` in `tools/pfs.py`). By default there is one inode
for every 8 KB of disk (`--bytes-per-inode`, `--inodes`), rounded up to whole blocks of the table; inode numbers are
16 bits, so at most 65 520.

## The superblock (block 1)
| Offset | Size | Field | |
|---|---|---|---|
| 0 | 4 | magic | "PFS" and 1Ah (the byte that ends a DOS `type` of the raw disk) |
| 4 | 2 | version | 1 |
| 6 | 2 | state | bit 0: clean (unmounted properly); bit 1: errors were found and left |
| 8 | 2 | block_size | 1024 |
| 10 | 2 | inode_size | 64 |
| 12 | 4 | blocks | blocks in the file system |
| 16 | 4 | inodes | inodes in the table (a multiple of 16) |
| 20 | 4 | free_blocks | |
| 24 | 4 | free_inodes | |
| 28 | 2 | boot_blocks | blocks of the boot area after the superblock |
| 30 | 2 | root_inode | 1 |
| 32 | 4 | block_bitmap | its first block |
| 36 | 2 | block_bitmap_blocks | |
| 38 | 2 | inode_bitmap_blocks | |
| 40 | 4 | inode_bitmap | its first block |
| 44 | 4 | inode_table | its first block |
| 48 | 4 | inode_table_blocks | |
| 52 | 4 | first_data_block | |
| 56 | 4 | mkfs_time | when the file system was made |
| 60 | 4 | mount_time | when it was last mounted |
| 64 | 4 | write_time | when it was last written |
| 68 | 4 | check_time | when fsck last checked it |
| 72 | 2 | mount_count | mounts since the last check |
| 74 | 2 | max_mount_count | mounts after which a check is due (20) |
| 76 | 4 | features | 0: none yet; a later version sets a bit for each addition an older reader must refuse |
| 80 | 16 | label | the volume's name, NUL-padded ("perdiaOS") |
| 96 | 4 | backup_block | the block holding a copy of this superblock ("The superblock's copy", below); 0: no copy |
| 100 | 924 | | zero |

Times everywhere are UNIX times: unsigned seconds since 1970-01-01 00:00 UTC, good until 2106 (the RTC driver already
works in them: `time`, `stat`).

## The superblock's copy
Decided 2026-12-10: the partition's last block holds a copy of the superblock, as ext2 keeps copies in its block groups,
so that a damaged block 1 does not make the disk unreadable. `mkpfs` reserves the block (`backup_block` names it:
the last block of the partition, `blocks - 1`; its bit in the block bitmap is set, and no file is given it) and writes
the copy whenever it writes the superblock; `fsck_pfs.py` writes it again at the end of a repair.
- Where the copy is follows from the partition's size alone, so `fsck_pfs.py --superblock` finds it when block 1 is
  too damaged to say: it reads the file system through the copy, reports that block 1 is damaged and, with
  `--repair`, writes block 1 again. Without `--superblock`, an unusable block 1 stops the check (exit 8) with a hint
  to use it.
- With block 1 whole, fsck compares the copy with it in the fields `mkfs` sets (sizes, places, label; not the free
  counts, times or state, which change while the disk is used) and a copy that differs is a problem the repair fixes.
- The format's version stays 1, and no features bit is set: the kernel's read-only driver ignores the new field
  (bytes 96 and up) and the reserved block, which it never reads, so images with and without a copy mount alike.
  `mkpfs --no-backup` makes an image with no copy (`backup_block` 0), and the check then finds the last block
  free for data.
- Since step 11c the kernel writes the copy at each clean unmount (and at reboot and halt), after the superblock;
  mounting through the copy when block 1 is unusable is not done in the kernel (TECH_DEBT.md, TD-072).

## Inodes
An inode describes one file, whatever its names. Inode n is entry (n - 1) of the table: block
`inode_table + (n - 1) / 16`, byte `((n - 1) % 16) * 64` (a shift and a mask). Number 0 means "no inode"; the root
directory is inode 1; mkpfs makes `/lost+found` (inode 2) for fsck.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | mode: stat's st_mode, the type (S_IFREG 100000o, S_IFDIR 040000o, S_IFLNK 120000o, S_IFCHR, S_IFBLK, S_IFIFO, S_IFSOCK) and the permissions (rwx for owner, group, others; set-uid, set-gid, sticky); 0 = a free inode |
| 2 | 2 | links: the directory entries naming it |
| 4 | 2 | uid |
| 6 | 2 | gid |
| 8 | 4 | size in bytes |
| 12 | 4 | atime: last read |
| 16 | 4 | mtime: contents last changed |
| 20 | 4 | ctime: inode last changed |
| 24 | 4 | blocks: blocks held, indirect ones included (stat's st_blocks is twice this) |
| 28 | 28 | 7 direct block pointers: the file's blocks 0-6 |
| 56 | 4 | the indirect block: 256 pointers, the file's blocks 7-262 |
| 60 | 4 | the double indirect block: 256 pointers to indirect blocks, the file's blocks 263-65 798 |

- A file is at most 65 799 blocks (64.25 MB): more than half the disk, and more than the machine's memory 30 times.
  A file's block number i becomes a block on the disk as: i < 7 direct; i - 7 < 256 the indirect block's entry; else
  (i - 263) splits into its high byte (the double indirect block's entry) and its low byte (the entry in that
  indirect block). A file offset (32 bits in DX:AX) gives i by a shift right of 10.
- A pointer of 0 is a **hole**: the block reads as zeros and takes no space (a sparse file). Directories have none.
- A **symbolic link** of up to 36 bytes keeps its target in the 36 bytes of pointers ("fast" symbolic links, as ext2
  has; blocks is 0); a longer one, up to 1023 bytes, has one data block. size is the target's length.
- A **device** (S_IFCHR, S_IFBLK) keeps its number in the first pointer: major * 256 + minor, as in `/dev`
  (`kernel/fs/dev.inc`). A FIFO or socket has no blocks.
- uid and gid are 16 bits, as Linux's were until 2.4; mkpfs gives the system's files to root (0, 0).

## Bitmaps
Bit n (byte n / 8, bit n % 8, the lowest first) of the block bitmap is 1 when block n is in use; the blocks before
the data area are always marked. Bit n of the inode bitmap is inode n + 1. The bits past the last block or inode, in
the bitmaps' last blocks, are set, so a search for a free bit never finds them. The free counts in the superblock are
what the bitmaps say; fsck recounts them. Blocks are handed out next-fit, from after the last one given, so a file
written in one go lies in consecutive blocks, and the disk's heads move less.

## Directories
A directory is a file of **entries**, in blocks; its size is a whole number of blocks and it has no holes. An entry:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | inode (0: an empty entry) |
| 2 | 2 | record length: bytes from this entry to the next |
| 4 | 1 | name length, 1-255 |
| 5 | 1 | type, from the inode's mode, so `ls` needs no inode to tell a directory: 1 file, 2 directory, 3 character device, 4 block device, 5 FIFO, 6 socket, 7 symbolic link (ext2's numbers); 0 unknown |
| 6 | n | the name: any bytes but "/" and NUL (UTF-8 by convention), not NUL-terminated |

- Entries start on even bytes (a record length is even and at least 6 + the name, rounded up), so the 286 reads each
  header as words in one bus cycle each. An entry never crosses a block; the last one's record runs to the block's end.
- The first block of every directory starts with **"."** (itself) and **".."** (its parent; the root's is itself).
- Adding a name: the first entry with room after its own name (or an empty one) is split; else a new block is added.
  Removing one: its record is joined to the entry before it; the first entry of a block becomes empty (inode 0)
  instead. Nothing is ever moved, so an entry's place in a directory stays put while the directory is read.
- **Link counts**: a file's count is the entries naming it (a **hard link** is one more entry, in any directory). A
  directory's count is 2 + its subdirectories: its entry in the parent, its own ".", each child's "..". Hard links to
  directories are not allowed; fsck treats one as an error, so the tree stays a tree and ".." has one meaning.
- Looking a name up is reading the directory's entries in order; a directory of a few hundred names is a few blocks.

## In the kernel
**What there is** (read and written, from a floppy): `kernel/storage/pfs.inc` (mount, inodes, reading files,
directories, symbolic links) and `kernel/storage/pfs_cache.inc` (its blocks through the block cache, its inode cache),
and since step 11c the writing: `pfs_file.inc` (a file's blocks: allocated as it grows, freed as it shrinks),
`pfs_alloc.inc` (the bitmaps), `pfs_dir.inc` (entries added and removed), `pfs_ops.inc` and `pfs_rename.inc` (the
calls), `pfs_volume.inc` (the mount rules, sync, unmount), all in the kernel's storage segment (docs/STORAGE.md);
and `kernel/fs/vfs_mount.inc` (the mount table, reading) and `kernel/fs/vfs_pfs.inc` (the writing calls), the VFS's
side. The shell's `mount /dev/fd1 /mnt pfs` makes the system call `mount` (21: source, target, type, flags; data is
not read); `umount` (22) takes it away; `readlink` (85) and `lstat` (107) see a symbolic link itself. /dev/fd0 and
/dev/fd1 are the floppy drives as block devices; since step 11b
/dev/hda is the hard disk and /dev/hda1-/dev/hda4 its MBR's partitions (docs/STORAGE.md, "The hard disk"): `mount
/dev/hda1 /mnt pfs` starts the volume at the partition's first LBA (an odd one, 17, on the PS/2's disk: its blocks lie
across tracks, which the cache does not mind) and refuses a superblock that claims more blocks than the partition
holds (EINVAL). A volume on the hard disk is written as one on a floppy (test `hd.pfs_write`).
- **Mount** checks the magic number, the version, the block and inode sizes, the root inode's number, that no
  features bit and no unknown state bit is set, that inode numbers fit 16 bits and the data area lies inside the
  volume, and that the root is a directory; else EINVAL. Decided 2026-12-10 (step 11c, the rules planned on
  2026-12-07): a volume unmounted cleanly (state's clean bit set, no errors bit) is mounted READ-WRITE unless mount's
  flags say MS_RDONLY: the clean bit is cleared, mount_count goes up, mount_time is now and the superblock is written
  at once. Any other volume is mounted READ-ONLY and nothing on it is written, not even mount_time; the console says
  why ("the volume was not cleanly unmounted: mounted read-only; run fsck", or "the disk is write-protected"), and
  /dev/mounts shows "ro" or "rw".
- **Every block pointer** followed must be 0 (a hole, read as zeros) or lie in the data area, else the read gives EIO;
  a directory entry must lie inside its block with an even record length that holds its name, else EIO.
- **The caches**: every block comes through the kernel's BLOCK CACHE (docs/STORAGE.md: 1 KB buffers in extended
  memory, a hash, least recently used replacement, filled a cylinder of the floppy at a time), shared with the FAT
  reader; a block changed there is DIRTY until it is written back. The inode cache is 8 inodes in the kernel's .bss,
  least recently used replaced first, each with a dirty flag: a changed inode is stored into its block of the inode
  table at a sync, or when its entry is taken for another (kernel/storage/pfs_cache.inc; TECH_DEBT.md, TD-103). Mount
  and unmount forget the volume's inodes and let the drive's blocks go.
- **Symbolic links** are followed in path walks, at most 8 in one walk (then ELOOP), from the walk's root for an
  absolute target (the whole tree's: a link on the volume can lead to the boot floppy) and from the link's directory
  for a relative one. ".." from the volume's root goes back over the mount point.
- **stat** gives every field from the inode: mode, links, uid, gid, size, the three times, st_blocks (twice the
  inode's blocks, indirect ones included), st_blksize 1024, st_ino the inode's number, st_dev the device's number
  (2, 1 for /dev/fd1; 3, 1 for /dev/hda1). getdents takes each entry's d_type from the entry's type byte.
- Names are compared byte for byte: case matters, unlike the FAT floppy's.

**Writing** (step 11c, 2026-12-10; PLAN.md has the decisions). On a volume mounted read-write:
- **The calls**: open with O_CREAT (a file, rw-r--r--), O_TRUNC, O_APPEND; write (a file grows through its direct, its
  indirect and its double indirect blocks, a block allocated as a write reaches it, next-fit in the block bitmap);
  truncate and ftruncate (the blocks past the size freed, the rest of the last block zeroed); unlink, rename, link,
  symlink (fast up to 36 bytes, else in a block), mkdir (with "." and ".."), rmdir (empty only), chmod, utime; sync and
  fsync (the whole volume). A file unlinked while open is freed at its last close. Permissions are not checked and new
  inodes belong to root (one user); atime is set when an inode is made or by utime, not by reads. The programs that
  use them: `/bin/sync`, `cp`, `mkdir`, `rmdir`, `ln`, `chmod`, `touch`, and `rm` and `mv` (docs/PROGRAMS.md).
- **Write-back**: what is changed stays in the caches and is written by `sync`, by `umount`, by reboot and halt, and
  every few seconds by the timer's write-back once the disk is idle (a change 5 s old and no disk command for half a
  second: kernel/storage/gate.inc, run by the kernel's step, never inside an interrupt). The writes the order below
  lists as ordered are made at once (write-through). The cache writes a dirty block with the dirty blocks next to it on
  the disk (docs/STORAGE.md, "Writing").
- **Unmount, reboot and halt** write every dirty inode and block, then set the clean bit and write the superblock
  last, then its copy in the volume's last block ("The superblock's copy"). The free counts and write_time go into the
  superblock at each sync.
- 32-bit numbers in pairs: an LBA is (start + 2 * block): SHL/RCL then ADD/ADC; a file offset becomes a block index
  with shifts on DX:AX; the split of an index into pointer-table entries is a byte move (256 pointers per block).

**What is still to come with the hard disk (step 11):** the hard disk's drivers (11b) behind the same cache; an inode
cache of 32 with use counts, in the storage segment's memory (TD-103); a kernel that mounts through the superblock's
copy (TD-072). /bin/fsck on the machine came with step 11e (docs/INSTALL.md).

## Order of writes: surviving a crash
A crash (power cut, reset) can leave any write not done. pfs keeps no journal; it orders the writes that matter so
that a crash leaves only problems fsck can repair without guessing, and never a directory entry naming an inode
that is not there:

1. **A new file**: its inode (type, link count 1) is written before the directory entry naming it. Crash between:
   an inode in use that no directory names; fsck puts it in /lost+found.
2. **A new directory**: its first block ("." and "..") before its inode, both before the entry in the parent.
3. **A new indirect block** is written (zeroed or filled) before the pointer to it.
4. **A hard link**: the link count goes up before the new entry is written. Crash between: a count too high; fsck
   lowers it.
5. **Removing a name**: the entry goes first; then the link count drops; at 0 (and the file not open) its blocks and
   the inode are freed. Crash between: a count too high, or an inode with no names and count 0; fsck frees it.
6. **Rename**: the new entry is written before the old one is removed: a crash leaves both names, never none.
7. **Bitmaps and free counts** are written back lazily: after a crash they can be wrong both ways. That is safe only
   because the clean bit is clear: the file system is not mounted read-write before fsck has rebuilt them from the
   inodes.
8. **File data** is written back lazily too, as ext2 does: after a crash a file may end in blocks that still hold
   older contents. Programs that must not lose data call `fsync`.

Decided 2026-12-10, when the kernel came to write (step 11c), three more written at once:
9. **A freed inode** (its last link gone, no open file holding it) is zeroed and written once its blocks are cleared in
   the bitmap in memory, before any of them can be given to another file; **a truncation** writes each block of
   pointers it keeps but changes, then the inode, the same way. Without them a crash could leave two inodes holding
   one block, which fsck repairs only by guessing (a copy for each).
10. **A new block of a directory** is written (with its one entry) before the inode that counts it: a directory block of
   old bytes could hold anything that looks like entries.
11. **The clean bit**: a read-write mount writes the superblock with it cleared before anything else; unmount sets it
   in the last write.

In the kernel the ordered writes are made with `pfs_block_sync` and `pfs_inode_write` (kernel/storage/pfs_cache.inc),
the rest with `pfs_block_dirty` and `pfs_inode_dirty`. A block written early with a neighbour (the cache writes runs,
docs/STORAGE.md) is always one that may be written at any time: each write that must come first is made at the
moment its order requires. The tests `pfs.write_order` (QEMU stopped right after one change: the orphan inode of a
new file is on the disk and its entry not yet, a link's count went up first, a removed name's inode is still counted)
and `pfs.write_crash` (QEMU killed at random moments of a run of changes: fsck finds only link counts, bitmaps, free
counts, orphans put in /lost+found, blocks past a size, and repairs them all) check the order on the disk
(tests/pfs_write_test.py).

## Checking: fsck
`tools/fsck_pfs.py` on the host and `/bin/fsck` on the machine (step 11e: `fsck [-y] [-b] DEVICE`, -y for --repair and -b
for --superblock; docs/INSTALL.md has how it fits 64 KB, and its limits) work in passes, each using what the one before learned; it follows no
pointer before checking that it lies inside the data area.

| Pass | Checks | `--repair` |
|---|---|---|
| 0 | the superblock: magic, version, sizes, the areas' places worked out again, the partition's size | nothing: an unusable superblock stops the check (exit 8) |
| 1 | each inode: its type; pointers inside the data area; no block held by two inodes; no block past the size; the blocks count; a directory's size in whole blocks | bad pointers and blocks past the end are dropped, counts and sizes corrected; a block held twice stays with the first inode (the lower number) and the other gets a copy, as e2fsck does (a copied indirect block is followed by copies of what it holds) |
| 2 | the tree from the root: each directory block has no hole; its entries fit; "." and ".." first and right; each entry names an inode in use, with its type; no directory reached twice (a loop, or a second link) | a hole is filled with a new block of no entries (the first block, with "." and ".."); ".." and types corrected; a directory that does not start with "." and ".." gets them over its first 16 bytes, the entries overwritten go to pass 3; bad and dangling entries and extra links to directories removed; a block's broken tail dropped |
| 3 | inodes in use that no entry names | count 0: freed; else put in /lost+found as "#<inode>" (a directory's ".." pointed there) |
| 4 | each link count against the entries naming the inode | the count corrected |
| 5 | both bitmaps against what the inodes use; the free counts | rebuilt |

Without `--repair` nothing is written, and the report counts what a repair would leave (a file put in /lost+found is
not reported again as having a wrong link count). Exit status, as e2fsck's: 0 clean, 1 problems found and all fixed,
4 problems left, 8 not checkable. A repair marks the file system clean and sets check_time. Pass 0 also compares the
superblock with its copy (above); `--superblock` reads the file system through the copy.

The tests (`pfs.fsck`) break a clean image in one way at a time and check that each is named, fixed when it should
be, and gone at the next check: a wrong link count, block and inode bitmap bits, a dangling entry, a directory loop
(an entry naming the root, an entry naming its own directory), a second link to a directory, a wrong "..", a file
and a directory in no directory, a deleted inode not freed, blocks past a file's size, a pointer into the metadata, a
wrong entry type, a broken record length, a wrong free count, a block held twice (a data block, and a whole file's
blocks with its indirect block), a hole in a directory (past its first block, and its first block), a directory that
does not start with "." and ".." (with an entry that only it names), a broken magic number (exit 8), and a file system
not marked clean. The tests `pfs.backup` destroy block 1, the copy, or both, and check the exit status of each run
of fsck (with and without `--superblock`) and that the files are still there.

## Where it comes from, and what was left out
pfs is a small member of the family of UNIX file systems; two of them were its models.

| | Minix (v1; v3) | ext2 | pfs |
|---|---|---|---|
| Block | 1 KB | 1-4 KB | 1 KB |
| Layout | one area each: bitmaps, inodes, data | block groups, each with its own bitmaps and inodes, and a copy of the superblock | one area each, as Minix |
| Inode | 32 bytes, one time, 16-bit zones; v3: 64 bytes, 3 times, 32-bit zones | 128 bytes, 12 direct + 3 indirect levels, 32-bit uids | 64 bytes, 3 times, 7 direct + 2 levels, 32-bit block numbers |
| Directory entry | fixed: 16 bytes, names of 14 (v3: 64 bytes, 60) | variable, names of 255, a type byte | variable, names of 255, a type byte, as ext2 |
| State | a clean flag | clean flag, mount count, check times, error behaviour, features | clean and error flags, mount count, times, a features word |
| Symbolic links | in a block | fast (in the inode) and slow | fast and slow, as ext2 |

From Minix: the single, simple layout, and Minix v3's 64-byte inode with 7 direct pointers. From ext2:
variable entries with long names and a type, the superblock's state and times, fast symbolic links, fsck's passes.

Left out, and why:
- **Block groups** (ext2): they keep a file's inode near its data on large disks. On a 112 MB disk with 900
  cylinders the gain is small, and one table is easier to read, check and learn. The inode table sits near the start.
- **Backup superblocks in every group** (ext2): there are no groups; one copy, in the last block, is kept ("The
  superblock's copy").
- **A triple indirect block**: files over 64 MB do not fit in the machine's memory, or half the disk.
- **A journal** (ext3): ordered writes and fsck instead; a journal doubles metadata writes on a slow disk.
- **32-bit uids, nanosecond times, extended attributes, ACLs, quotas, fragments, hashed directories, blocks kept for
  root**: nothing on a one-user 286 needs them yet; the features word is where a later version would announce one.

## To check on the PS/2 in 86Box
- The pfs floppy (`build/pfs_floppy.img`) in a second 1.44 MB drive B:, if the machine is given one (the PS/2 Model
  30-286 has one drive bay; 86Box can add a second drive): `mount /dev/fd1 /mnt pfs` must read it at 500 kbit/s while
  A: reads the 720 KB boot disk at 250 kbit/s.
- 86Box takes the image as the disk (`build/86box/ibmps2_m30_286/hdd.img`, raw, 900 x 15 x 17): `tools/mkpfs.py
  --out` an image there and boot the floppy; IBM's BIOS must start without a 1780/1790 error (disk failure), and
  `cmos` must show type 9 for C:.
- With 17 sectors per track and the partition at LBA 17, a 1 KB block crosses a track (or cylinder) boundary once
  every 8.5 blocks: the XTA driver must read the second sector from the next head, as one command or two.
- The BIOS must report the disk as 900 x 15 x 17 (int 13h AH=08h, before the switch to protected mode), the geometry
  the MBR's CHS fields were written for; Linux's `fdisk -l` on the image shows the partition as the tools wrote it.
