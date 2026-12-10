# Booting from the hard disk

How perdiaOS starts from a pfs partition on the hard disk: the loaders (step 11d, PLAN.md "Step 11's plan"). The
floppy's boot sector (boot/boot.asm, docs/DISK.md) does the same job for the FAT12 floppy in one sector; the hard disk
takes three links, because pfs takes more code to read than one sector holds.

    BIOS --> MBR (sector 0) --> boot block (pfs block 0) --> second stage (pfs boot area) --> /boot/kernel
             boot/mbr.asm       boot/pfsboot.asm             boot/pfsload.inc                 at 1000:0000, DL = 80h

All three run in real mode through the BIOS (int 13h reads the disk before the kernel switches to protected mode and
retires the BIOS), and are `cpu 8086`, as the floppy's boot sector: an 8086 PC gets as far as the kernel's "needs an
80286". They share `boot/bios.inc`: COM1, printing, the geometry and the LBA-to-CHS sum.

## The links and what each hands over
| Link | Loaded by, to | Its job | It hands over |
|---|---|---|---|
| MBR, 446 bytes of code | the BIOS, to 0000:7C00 | moves itself to 0000:0600; finds the first entry marked active (80h) in the table; reads that partition's first two sectors to 0000:7C00 (two reads of one sector: they may be on two tracks); checks 55h AAh at the end of the first | DL = the drive, DS:SI = the active entry (the PC's MBR convention), jump to 0000:7C00 |
| Boot block, 1 KB (55h AAh at byte 510) | the MBR, to 0000:7C00 | reads the partition's start from the entry (LBA, bytes 8-11); asks the geometry; reads the second stage from the boot area (the partition's sectors 4 on) to 0000:8000; checks it starts with "pfs2" | jump to the second stage, its variables (partition start, drive, geometry) in place |
| Second stage, at most 30 KB | the boot block, to 0000:8000 | checks the superblock; walks `/boot/kernel` from the root, a directory block at a time; loads the file's blocks (direct, indirect, double indirect; holes as zeros) to 1000:0000 | DL = 80h, DS = ES = SS = 0, SP below 7C00h, interrupts on, jump to 1000:0000: what the floppy's boot sector hands over |

The boot block and the second stage are **one binary** (build/pfsboot.bin), assembled from 7C00h: in memory they are
side by side, so the second stage calls the boot block's routines and reads its variables; on the disk the superblock
(block 1) lies between them. `tools/mkpfs.py --boot-code` (pfs.write_boot_code) splits it: the first 1024 bytes to
block 0, the rest to blocks 2 on. The MBR's code is build/mbr.bin (`--mbr-code`), the 446 bytes before the partition
table; the table and the signature are the tool's (or fdisk's) to write.

## Decisions
Decided 2026-12-10 (11d):
- **The geometry comes from the BIOS** (int 13h AH=08h), and every disk address from an LBA: a partition entry's CHS
  fields are written for one geometry (tools/pfs.py writes the PS/2's 900 x 15 x 17), but a BIOS may show the disk
  with another (QEMU's shows the 112 MB image as 16 heads x 63 sectors). The PS/2's BIOS has no int 13h extensions
  (AH=42h reads by LBA), so CHS is the only way to read, and everything the loaders read must lie below cylinder 1024.
- **Reads go as far as the disk allows in one int 13h call:** to the end of the track (a BIOS need not go on to the
  next head) and never across a 64 KB line of physical memory (the disk controller's DMA cannot cross one: int 13h
  error 09h). The kernel's blocks side by side on the disk are gathered into runs first, so a kernel written in one
  go (mkpfs and the installer hand out blocks next-fit) is read a track per call, not a sector.
- **The kernel's path is `/boot/kernel`**, as UNIX systems keep the kernel in /boot; the floppy's `KERNEL.BIN` is a
  FAT 8.3 name. The installer (11e) copies the floppy's KERNEL.BIN there. Symbolic links are not followed on the way.
- **Every number read is checked** before it is followed: the superblock's magic, version, sizes and features word; a
  block number must be 0 (a hole) or in the data area; an inode number inside the table; a directory entry inside its
  block with an even length that holds its header; the file no larger than the memory from 1000:0000 to the top of
  conventional memory (int 12h). A damaged disk gives a message, never a jump into what was read.
- **The kernel prints its banner before it panics** when the root cannot be mounted, so a hard disk boot says "boot
  drive 80h" before "cannot read the boot disk's file system".

## Memory while the loaders run
| Address | What |
|---|---|
| 0000:0600-07FF | the MBR, moved (its partition table, which DS:SI points into, is at 07BEh) |
| 0000:0800 | the MBR's variables (its 446 bytes are full) |
| 0000:1000-1BFF | the second stage's buffers: a block, the last indirect block, the last double indirect block |
| below 0000:7C00 | the stack (SS = 0), as the floppy's boot sector leaves it |
| 0000:7C00-7FFF | the boot block |
| 0000:8000-F7FF | the second stage (at most 30 KB: below 64 KB, in the first DMA page) |
| 1000:0000- | the kernel, as the floppy's boot sector loads it |

## When something is wrong
Each message goes to the screen and to COM1, and the machine stops.

| Message | Said by | Means |
|---|---|---|
| `perdiaOS MBR: no active partition` | MBR | no entry is marked 80h |
| `perdiaOS MBR: disk read error` | MBR | no geometry, a read failed three times, or the partition starts past cylinder 1023 |
| `perdiaOS MBR: partition not bootable` | MBR | the partition's first sector does not end in 55h AAh: no loader was written |
| `perdiaOS boot: the BIOS gives no geometry for the disk` | boot block | int 13h AH=08h failed |
| `perdiaOS boot: disk read error NNh` | boot block, second stage | a read failed three times; NNh is the BIOS's status (04h sector not found, 09h DMA across 64 KB, 10h bad data) |
| `perdiaOS boot: a block past cylinder 1023` | boot block, second stage | out of CHS's reach |
| `perdiaOS boot: no second stage in the boot area` | boot block | the boot area does not start with "pfs2" |
| `perdiaOS boot: not a pfs volume` | second stage | the superblock's magic, version, sizes or features are not what it reads |
| `perdiaOS boot: /boot/kernel: not found` | second stage | a name of the path is missing, or is not a directory |
| `perdiaOS boot: /boot/kernel: not a regular file` | second stage | |
| `perdiaOS boot: /boot/kernel: too large for the memory` | second stage | more than int 12h's KB less 64 |
| `perdiaOS boot: a block number out of range` | second stage | a pointer outside the data area |
| `perdiaOS boot: an inode number out of range` | second stage | 0, or past the inode table |
| `perdiaOS boot: a directory is damaged` | second stage | an entry's length, or a hole in a directory |

## Making a disk that boots
    tools/mkpfs.py --out hdd.img --tree disk --mbr-code build/mbr.bin --boot-code build/pfsboot.bin \
                   --kernel build/kernel_gfx.bin

`--kernel` copies the file to /boot/kernel (making /boot). The partition mkpfs makes is active already. The installer
(step 11e) writes the same bytes from the machine: the MBR's 446 bytes of code (keeping the table), block 0 and the
boot area from pfsboot.bin, the kernel at /boot/kernel, and the partition marked active.

## The kernel's side
The kernel learns where it came from in DL, kept as `boot_drive` (kernel/kernel.asm): 00h the floppy A:, 80h the first
hard disk. A kernel started from 80h mounts `/` from /dev/hda1 (pfs, read and write when it was unmounted cleanly;
`vfs_root_hd`, step 11e: docs/INSTALL.md, "The root from the hard disk"), where the floppy's mounts its FAT; /dev/mounts
names it, and its /dev and /tmp are the kernel's as on the floppy. Nothing else in the kernel changes with the drive.
`/bin/install` makes such a disk from the machine (docs/INSTALL.md).

## Tests
`tests/hdboot_test.py` (the `boot.hd_*` tests) makes disk images on the host and boots them in QEMU from the first hard
disk, with no floppy: the system floppy's files on the disk, started to the shell's prompt (the banner's "boot drive
80h" first), on QEMU's own geometry and on the PS/2's (900 x 15 x 17, no translation); a stand-in kernel (tests/hdload.asm) of 300 blocks, through the double indirect block, with a hole
and three 64 KB lines crossed, that checks every block; and every message above but three (no geometry, too large,
past cylinder 1023), each on a disk damaged for it.

QEMU's BIOS reads across tracks and has no DMA, so the splitting of reads at tracks and 64 KB lines is only checked
on the PS/2 in 86Box, where the install and the start from the hard disk worked on 2026-12-10 (docs/INSTALL.md).
