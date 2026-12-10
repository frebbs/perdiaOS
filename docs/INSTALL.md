# Installing perdiaOS on the hard disk (step 11e)

How perdiaOS is put on the hard disk and started from it: the root mounted from /dev/hda1, the four C programs that
make and check a disk (fdisk, mkfs, fsck, install) and the library they share (libpfs). The format is docs/PFS.md's,
the loaders are docs/BOOT.md's, the drivers docs/STORAGE.md's; PLAN.md, "Step 11's plan", has the decisions.

## A person's view
Boot the system floppy (with the applications disk in drive B:, if the games and extras are wanted on the hard disk
too) and type `install`. It shows the disk ("/dev/hda, 900 cylinders x 15 heads x 17 sectors, 112 MB"), says that
everything on it will be erased, asks y/N, and works; at the end: "perdiaOS is installed. Remove the floppy from drive
A: and restart (reboot)". The machine then starts from the hard disk, / is the disk's pfs volume, read and written,
and /apps holds the applications. The login screen's password (`passwd`, passwd(1)) can be set once the system is on
the hard disk: the floppy is read-only and cannot keep it. `man install` and `man 7 intro` say this to a person.

## What install does
`/bin/install` (user/bin/install.c) checks first that it can finish: /dev/hda answers, /kernel.bin, /boot/mbr.bin and
/boot/pfsboot.bin are on the floppy, and no partition of the disk is mounted (so an installed system cannot install
over the disk it runs from: its root is /dev/hda1). Then, each step only after the one before succeeded:

| Step | What | Through |
|---|---|---|
| 1 | sector 0: one partition over the whole disk (active, type 7Fh, from the second track) and /boot/mbr.bin's code before the table, in one write | /dev/hda; libpfs `pfs_mbr_partition` (fdisk -i's) |
| 2 | an empty pfs on the partition: the metadata area zeroed, the root and /lost+found, the bitmaps, the superblock and its copy | /dev/hda1; libpfs `pfs_mkfs` (mkfs's) |
| 3 | the loader: /boot/pfsboot.bin's first 1024 bytes (the boot block, 55h AAh at 510) to block 0, the rest (the second stage) to the boot area, blocks 2 on | /dev/hda1, raw |
| 4 | /dev/hda1 mounted on /mnt; the running system's tree copied: each directory made, each file copied 4 KB at a time, then its mode (chmod) and its times (utime); a directory's times after its contents | the ordinary file calls |
| 5 | /kernel.bin to /boot/kernel, where the second stage looks for it | |
| 6 | sync, umount /mnt, the message | |

Not copied: /dev and /tmp (the kernel's own: made empty on the disk, and a pfs root covers them as the FAT root
does), /mnt (the mount point, made empty), /kernel.bin (it is /boot/kernel), and any lost+found. /apps is copied as any
directory: with the applications disk mounted there, its tree goes to /apps on the hard disk; with drive B: empty,
/apps is an empty directory. The loaders are on the floppy as the installer's data (CMakeLists.txt puts build/mbr.bin
and build/pfsboot.bin there as BOOT/MBR.BIN and BOOT/PFSBOOT.BIN), and are copied with the tree, so an installed disk
has them too.

Decided 2026-12-10: **install calls libpfs, not the programs.** fdisk and mkfs are programs a person runs; install
makes the same partition and file system through the same library routines (no fork and execve, no output to parse),
so the three cannot differ. The MBR's table and code go in one write, so the disk is never left with a table and no
code.

## The root from the hard disk
A kernel started with DL = 80h (the loaders hand over so) mounts / from /dev/hda1 instead of the floppy's FAT
(`vfs_root_hd`, kernel/fs/vfs_mount.inc): the volume is mounted in mount slot 0 on the FAT's root, which is never
mounted, so every walk from "/" goes on into the volume's root (`vfs_mount_cover`), and the names "dev" and "tmp" in
that root are the kernel's /dev and /tmp, as they are in the FAT's root (`vfs_pfs_step`). It is mounted read-write
when it was unmounted cleanly, else read-only with the console's message "the volume was not cleanly unmounted:
mounted read-only; run fsck -y on its device", as any pfs mount. `umount /` gives EBUSY; /dev/mounts names it
"/dev/hda1 / pfs rw 0 0" (the FAT's line is left out). The floppy drives stay reachable as /dev/fd0 and /dev/fd1, not
mounted (decided 2026-12-10: a person mounts a pfs floppy on /mnt as on the floppy system; the system floppy is FAT,
which the kernel reads only as the root). Shared libraries are read from /lib of the root, whatever its file system
(kernel/proc/lib.inc: a pfs file as well as a FAT one).

Decided 2026-12-10: **/etc/rc leaves drive B: alone when /apps/bin is there.** Its line is
`ifmissing /apps/bin mount -q /dev/fd1 /apps pfs` (`ifmissing`, a command of the shell for scripts, runs the line when
the file cannot be opened): on the floppy system /apps is an empty directory and the applications disk is mounted as
before; on a hard disk that install gave the applications, they are not covered by a floppy left in B:.

Decided 2026-12-10: **fsck is not run at start.** An unclean root is mounted read-only and the console says to run
`fsck -y /dev/hda1`; fsck may repair the root while it is mounted read-only (it writes through /dev/hda1, and the block
cache's copies take the same bytes), and then says to restart, since the kernel's own view of the volume (its inode
cache, its superblock) is the old one until the next mount (TECH_DEBT.md TD-493).

## The programs
| Program | Does | Bytes |
|---|---|---|
| `fdisk [DEVICE]`, `fdisk -i [-y] [DEVICE]` | shows the geometry, size and partitions; -i writes one partition over the whole disk, keeping the MBR's code | 5 452 |
| `mkfs [-y] [-L LABEL] DEVICE` | an empty pfs, as tools/mkpfs.py makes one (the host's fsck_pfs.py finds it clean) | 5 600 |
| `fsck [-y] [-b] DEVICE` | checks, and repairs with -y, as tools/fsck_pfs.py does (below) | 13 890 |
| `install [-y]` | the whole install | 8 692 |
| /boot/mbr.bin, /boot/pfsboot.bin | the loaders, the installer's data | 446, 2 278 |

fdisk, mkfs and install ask y/N before they erase anything, unless -y is given; when standard input is not a terminal
(TCGETS fails: a script, a pipe) they do not wait for an answer nobody will type, and do nothing. None of them writes a
disk with a partition mounted, nor fsck repairs a volume mounted read-write (/dev/mounts says: libpfs `pfs_mounted`).
They are C programs (docs/C.md), built with Watcom's -os, sharing libpfs (user/libpfs/, user/include/libpfs.h): a
static library from which each takes only what it calls (block.c: blocks, the superblock's checks, inodes; mkfs.c;
mbr.c; ask.c; mounts.c).

**fsck** (user/bin/fsck.c with user/fsck/tree.c) has the passes, problems, repairs and exit status of
tools/fsck_pfs.py (docs/PFS.md, "Checking: fsck"). Its memory is a 64 KB segment, so it keeps no record of every inode:
a nibble an inode (its type, and whether the walk reached it), a byte an inode (the entries naming it, to 255) and the
block bitmap the inodes call for, which also hands out the blocks a repair needs: 36 KB for the PS/2's disk. It reads
the inode table a block at a time. A block held by two files is found in pass 1 and copied for the later holder (a
table block too, its pointers then fixed in the copy) by walking that file again. Its limits (TD-492): at most 512
directories, 64 blocks held twice in one run, link counts to 254, messages that name inodes rather than paths; and the
PS/2's disk leaves about 3 KB of the segment free, so a volume much larger is refused (exit 8).

## Tests
`install.run` (tests/install_test.py): a blank, sparse 112 MB disk with the PS/2's geometry; the floppy booted with
the applications disk in B:; `install -y` must end with status 0. The host's fsck_pfs.py must say "clean", and
pfs_ls.py read /boot/kernel (the kernel built), /bin/sh (the shell built), /boot/pfsboot.bin, /etc/rc and
/apps/bin/snake. The disk is then started with no floppy in A: (the applications disk still in B:): the prompt,
`ls /bin`, / mounted from /dev/hda1 read-write and nothing on /dev/fd1, /apps/bin listed; a file written, `reboot`, the
file read again, and by the host after. `install.fsck`: a disk made and damaged on the host (a link count, a block held
by two files, a file in no directory, a directory that does not start with "." and "..", a bitmap bit); fsck finds
problems (status 4), `fsck -y` fixes them all (status 1), a third run says clean (status 0), the files are read
(a.txt, the file in /lost+found), and the host's fsck_pfs.py agrees. `install.ask`: fdisk and mkfs refuse on a pipe
without -y (status 1); `fdisk -i -y` and `mkfs -y` make a disk fsck finds clean, with fdisk's line for the partition;
a mounted volume is refused by fsck -y, mkfs and install. `boot.hd_kernel` and `boot.hd_ps2_geometry`
(tests/hdboot_test.py): a disk made on the host from the floppy's files boots to the shell's prompt.

## On the PS/2
The install is the XTA driver's first real write of a whole disk (docs/STORAGE.md, "The hard disk"): about 1 MB of
metadata (zeroed through /dev/hda1, a sector at a time) and the floppies' files. In 86Box, boot the floppy with
the hard disk image the cfg names, run `install`, then `reboot` with the floppy out: the IBM BIOS hands the MBR
DL = 80h and the loaders read the XTA disk through int 13h. Then `fsck /dev/hda1` must say clean. Measured 2026-12-10:
the install takes about 47 s on the PS/2 (188 files, 378 KB). `tools/run-86box.sh MACHINE none` starts the machine
with drive A: empty, from its hard disk.
