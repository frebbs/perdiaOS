# The perdiaOS disks

perdiaOS is two floppies (decided 2026-12-10, PLAN.md, "The system disk and the applications disk"): the **system
disk**, one 720 KB FAT12 floppy in drive A: that boots and holds everything the system needs to work and be useful, and
the **applications disk**, one 1.44 MB pfs floppy in drive B: that holds the games, demos and extras (below, "The
applications disk"). The system disk never needs the second to work.

## The system disk

One 720 KB 3.5" double-density disk, FAT12, made by `tools/mkimage.py` from the boot sector's own BIOS Parameter
Block (BPB) and the files listed in `PERDIA_DISK_FILES` (CMakeLists.txt). Any FAT reader can read it: `mdir -i
build/perdia.img ::` lists it, and the `image.fat12` test reads every file back with mtools.

## Geometry (from the BPB in boot/boot.asm)
80 cylinders x 2 heads x 9 sectors of 512 bytes = 1440 sectors. A sector's place in the BIOS's terms (cylinder,
head, sector) and as one number counted from the start (its LBA) are related by:

    LBA = (cylinder * heads + head) * sectors_per_track + (sector - 1)

## Layout
| Sectors (LBA) | What | Size |
|---|---|---|
| 0 | Boot sector: a jump, the BPB, the boot code, 55h AAh | 1 |
| 1 - 3 | File Allocation Table, first copy | 3 |
| 4 - 6 | File Allocation Table, second copy | 3 |
| 7 - 13 | Root directory: 112 entries of 32 bytes | 7 |
| 14 - 1439 | Data area: clusters 2 to 714, 2 sectors (1 KB) each | 1426 |

## Files, clusters and the FAT
A directory entry (32 bytes) holds the name as 11 bytes (8 + 3, upper case, space padded, no dot), an attribute byte
(08h volume label, 10h directory, 20h archive, 0Fh a piece of a long name), the case byte (12), dates and times, the
first cluster (bytes 26-27) and the size (bytes 28-31):

| Bytes | Field |
|---|---|
| 0-10 | the 8.3 name; a first byte of E5h marks a deleted entry, 00h the end of the directory |
| 11 | the attribute |
| 12 | case: 08h shows the base in lower case, 10h the extension (Windows NT, Linux) |
| 13-17 | creation time (to 10 ms) and date |
| 18-19 | the date last read |
| 22-23, 24-25 | the time and date last written |
| 26-27 | the first cluster (0 for an empty file) |
| 28-31 | the size in bytes (0 for a directory) |

A date is 16 bits: `(year - 1980) << 9 | month << 5 | day`; a time is `hours << 11 | minutes << 5 | seconds / 2`. FAT
keeps local time with no time zone; perdiaOS reads it as UTC and stat gives it as UNIX time (seconds since
1970-01-01): st_mtime and st_ctime from the time last written, st_atime from the date last read. mkimage gives every
entry the same date, 2026-12-07, at 00:00, so the same sources always make the same image.
The FAT has one 12-bit entry per cluster: 000h free, 002h-FEFh the file's next cluster, FF8h-FFFh the file's last
cluster. Entries 0 and 1 are not clusters: they hold the media byte (F9h) and FFh FFh. Two 12-bit entries share three
bytes, so entry N is the 16-bit word at byte N * 3 / 2: its low 12 bits when N is even, its high 12 bits when odd.

Cluster N's first sector is `14 + (N - 2) * 2`.

## Long names (VFAT)
Decided 2026-12-07: names are not held to 8.3. A long name is stored as Windows 95 stored it and Linux's vfat and
mtools read it: in extra entries just before the file's 8.3 entry, which every FAT reader still finds. Each of these
PIECES has the attribute 0Fh (a mix no real file has, so DOS passes over it) and holds 13 characters in UCS-2:

| Bytes | Field |
|---|---|
| 0 | the piece's number: 1 for characters 1-13, 2 for 14-26...; 40h is added on the last piece |
| 1-10 | characters 1-5 of the piece |
| 11 | 0Fh |
| 12 | 0 |
| 13 | the checksum of the 8.3 name |
| 14-25 | characters 6-11 |
| 26-27 | 0 (the first cluster, unused) |
| 28-31 | characters 12-13 |

The pieces are stored last piece first, so they count down to 1 and the 8.3 entry follows. A name that does not fill
its last piece ends with the character 0000h, and the rest is FFFFh. The checksum is taken over the 11 bytes of the
8.3 name: `sum = (sum >> 1 | sum << 7) + byte`, in 8 bits. It shows that the pieces still belong to the entry after
them: a program that knows only 8.3 names may have renamed or deleted that entry and left the pieces behind.

`etc/a-long-file-name.txt` on the disk, in its directory:

| Entry | Byte 0 | Attribute | Holds |
|---|---|---|---|
| 2 | 42h (piece 2, the last) | 0Fh | `ame.txt`, 0000h, FFFFh x 5 |
| 3 | 01h (piece 1) | 0Fh | `a-long-file-n` |
| 4 | `A` | 20h | `A-LONG~1TXT`, the clusters and the size |

**Writing them** (tools/mkimage.py). A name that is 8.3 with each part in one case (`KERNEL.BIN`, `readme.txt`) gets
no long name: a part in lower case is marked in byte 12, as Windows NT and Linux do. Any other name gets long-name
pieces, in its case, and an 8.3 name made from it: upper case, spaces and extra dots dropped, characters an 8.3 name
cannot hold made `_`, the extension from after the last dot; when that loses more than case, or is taken in the
directory, the base is cut and ends in `~1`, `~2`... (`Documents` is `DOCUME~1`).

**Reading them** (kernel/storage/fat_names.inc). As a directory is read, the pieces are gathered; at the 8.3 entry the
long name is used if its pieces counted down to 1 without a gap, all carried the same checksum, and that is the
8.3 name's. Otherwise the 8.3 name is shown, in lower case. getdents gives the long name; a path's name is matched,
ignoring case, against the long name and against the 8.3 name, so `/etc/a-long-file-name.txt` and `/ETC/A-LONG~1.TXT`
are the same file. A name is at most 255 characters (NAME_MAX), a path at most 256 (PATH_MAX). Characters beyond
ASCII are shown as `?` for now.

## How the disk boots
The boot sector finds `KERNEL.BIN` in the root directory, reads the FAT, and loads the file cluster by cluster
along its chain to 1000:0000, then jumps there with the boot drive in DL (boot/boot.asm). KERNEL.BIN holds the
kernel's segment and, after it, its storage segment (docs/STORAGE.md), which the kernel moves out at start. The boot sector reads
through the BIOS (int 13h); the kernel reads through its own floppy controller driver (kernel/storage/fdc.inc,
docs/HARDWARE.md). The `boot.chain` test
boots a disk whose kernel chain runs backwards (4 -> 3 -> 2) to show the chain is followed.
A damaged chain stops the boot with "bad KERNEL.BIN": a cluster outside the volume (below 2, or past its last), or a
file that would reach 3000:0000, the end of the room KERNEL.BIN has below STORAGE_LOAD (a chain that loops for ever
ends there). The `boot.chain_loop`, `boot.chain_zero` and `boot.chain_past_end` tests boot such disks. The size in
the directory entry is not checked: that compare does not fit in the sector.

## What is on it
Everything under `disk/` in the repository, with its directories and their names as they are (`mkimage.py --tree`),
the kernel, and the programs:

| On the disk | In perdiaOS | From |
|---|---|---|
| `KERNEL.BIN` | `/kernel.bin` | `kernel/kernel.asm` (built) |
| `README.TXT` | `/readme.txt` | `disk/readme.txt` (longer than one cluster) |
| `ETC/MOTD` | `/etc/motd` | `disk/etc/motd`, shown by the shell when it starts |
| `ETC/RC` | `/etc/rc` | `disk/etc/rc`: commands the first shell runs at start (the start-up chime's line, commented out: docs/SOUND.md) |
| `ETC/A-LONG~1.TXT` | `/etc/a-long-file-name.txt` | `disk/etc/a-long-file-name.txt`: a long name |
| `USR/SHARE/SOUNDS/` | `/usr/share/sounds` | the chime from `disk/usr/share/sounds/`, and `system/`: the .wav files of the system sounds, worked out by `tools/mksound.py` when the image is built (docs/SOUND.md) |
| `APPS/` | `/apps` | empty (`disk/apps/.keep`): where the applications disk is mounted |
| `DOCUME~1/COUNTI~1.TXT` | `/Documents/Counting-Clusters.txt` | `disk/Documents/`: a directory with a long name; the file fills 16 clusters, each line saying which (the tests of long names and of the FAT chain read it: TD-500) |
| `ETC/NET.CONF` | `/etc/net.conf` | `disk/etc/net.conf`: the network's configuration, read by /bin/netd (docs/NETWORK.md) |
| `DEV/` | `/dev` | empty (`disk/dev/.keep`): the device directory is mounted over it |
| `MNT/` | `/mnt` | empty (`disk/mnt/.keep`): where `mount /dev/fd1 /mnt pfs` puts a pfs floppy (docs/PFS.md) |
| `BIN/HELLO`, ... | `/bin/hello`, ... | `user/bin/<name>.asm` (built; docs/EXECUTABLE.md) |
| `BOOT/MBR.BIN`, `BOOT/PFSBOOT.BIN` | `/boot/mbr.bin`, `/boot/pfsboot.bin` | build/mbr.bin and build/pfsboot.bin: the hard disk's loaders, which /bin/install writes (docs/INSTALL.md; with fdisk, mkfs, fsck and install, on this disk only, not on the test images) |

A subdirectory is a cluster chain of 32-byte entries starting with `.` (itself) and `..` (its parent; cluster 0
means the root), with attribute 10h and size 0 in its parent's entry.

**What is not on it** (so that it keeps at least 64 KB free: the test `disk.system_room`, tests/check_room.py): the
games, demos and extras (the applications disk), and the data and programs only the tests use, which are on the test
images (`build/perdia_tests.img` and the others made for tests): the programs of PERDIA_TEST_PROGRAMS, the window
server's, the network's and the launcher's test files (`disk-tests/etc/wm-tests`, `etc/net-tests`,
`usr/share/launch-tests`), the sound tests' sounds (`usr/share/sounds/tests`) and the 131 files of
`usr/share/files-tests`. `mkimage.py --tree disk-tests` puts them there; a test that reads them boots a test image
(`BOOT_TEST_DATA` in CMakeLists.txt).

## The applications disk

`build/perdia_apps.img`, made by `tools/mkapps.py` (which calls `tools/mkpfs.py --no-mbr`): a 1.44 MB disk (80
cylinders, 2 heads, 18 sectors) with a pfs file system filling it from sector 0, the label `perdiaApps` (docs/PFS.md,
"Whole-device volumes"). The kernel reads it as it reads any pfs volume in drive B: (`/dev/fd1`; the floppy driver
learns the 1.44 MB format from the disk, kernel/storage/fdc.inc). /etc/rc mounts it on /apps at start:

    ifmissing /apps/bin mount -q /dev/fd1 /apps pfs

`-q` says nothing when it fails, so with drive B: empty, or holding a disk that is not pfs, the system starts as
before and there is no /apps tree. The mount takes about a second (the motor spins up, the superblock is read); the
first prompt comes after it. `ifmissing` (a command of the shell for scripts) leaves the line out when /apps/bin is
there already: a hard disk that the installer gave the applications (docs/INSTALL.md) keeps its own /apps, not covered by
the floppy (decided 2026-12-10, step 11e).

| On the disk | Is | From |
|---|---|---|
| `/apps/bin/` | the programs: snake, life, mandel, demo (the tour), fetch, calc, fcalc, clock, mines, stack, solitaire, notes | `user/bin/*.asm`, listed in PERDIA_APPS_PROGRAMS (CMakeLists.txt) |
| `/apps/share/apps/` | their manifests (docs/APPLICATIONS.md) | `disk-apps/share/apps/` |
| `/apps/share/man/man1/` | their manual pages | `disk-apps/share/man/man1/` |
| `/apps/share/sounds/` | perdia.tune, ding.wav (worked out by tools/mksound.py) | `disk-apps/share/sounds/` |
| `/apps/share/fcalc/` | fcalc's sample file | `disk-apps/share/fcalc/` |

The tests use `build/perdia_apps_tests.img`, a copy of this disk that also holds /apps/bin/cuitest (a test program the
test floppy has no room for); a person's disk has no test programs.

**How the system finds it.** The shell, the window server (for "exec" binds and the launcher's requests), the launcher
(when it becomes the application itself) and `time` look for a command that has no "/" in /bin, and when execve says
there is no such file, in /apps/bin. The launcher reads the manifests of /usr/share/apps, and those of
/apps/share/apps when that directory is there (a directory named on its command line is read alone). `man` looks for a
page in /usr/share/man, then in /apps/share/man. `man 7 apps` tells a person all this.

**Which program goes where** is decided by PLAN.md's rule, with the table of the programs and their sizes in PLAN.md,
"The system disk and the applications disk". The installer (step 11e) copies the disk's tree to /apps on the hard disk.

**On the machines.** tools/run-qemu.sh attaches it as the second floppy (`PERDIA_APPS` names another image, `none`
leaves drive B: empty); machines/ibmps2_m30_286/86box.cfg has a second 3.5" 1.44 MB drive as B: and
tools/run-86box.sh inserts the image there.
