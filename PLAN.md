# Plan

## Why
To learn how a PC works and how an operating system is built, from the moment the machine is switched on: the BIOS,
the boot sector, segments, interrupts, the hardware chips, file systems, protected mode, processes, graphics.
perdiaOS is built from nothing, one step at a time, every step booting on an emulated IBM PS/2 Model 30-286.

## What perdiaOS is to become
Decided 2026-12-07: **a graphical operating system with a terminal, in the UNIX tradition**, that drives all of the
machine's hardware itself. It is its own system, not a copy of Linux or any other: UNIX and Linux are where its
ideas come from (system calls, file descriptors, devices as files, processes, a shell with short command names),
because that is the family of systems best known here. No code is taken from another system.

- **System calls through `int 80h`**, as 32-bit Linux makes them: the call's number in AX, its arguments in BX, CX,
  DX, SI, DI, the result in AX, an error as a negative number (`-ENOENT`). Decided 2026-12-07: Linux's call numbers
  and errno values are used, so what is known from Linux carries over (docs/CONVENTIONS.md, "System calls").
- **Everything is a file:** programs `open`, `read`, `write` and `close` file descriptors; devices are files under
  `/dev` (`/dev/tty`, `/dev/fb0`, `/dev/mouse`, `/dev/hda`); file systems sit behind one VFS layer.
- **The terminal speaks ANSI escape sequences** (ESC [2J clears it, ESC [1m brightens), as UNIX terminals do, so the
  same programs work on the screen, on a serial terminal and, later, in a terminal window.
- **Processes**, each with memory of its own that others cannot touch, loaded from executable files.
- **Commands have short UNIX-style names** (`help`, `ls`, `cat`, `clear`, `uname`, `free`, `reboot`); a leading
  `/` means a path. Decided 2026-12-07; until then commands were written `/help`.
- **The graphical system:** a window server that owns `/dev/fb0` (VGA mode 12h, 640 x 480 in 16 colours; mode 13h,
  320 x 200 in 256 colours, for programs that want it) and `/dev/mouse`, and a terminal window running the shell.

## The 286 and protected mode
Decided 2026-12-07: **perdiaOS is a 286 system and enters 16-bit protected mode early** (step 7). Protected mode gives
what a multitasking, graphical system needs: memory protection between programs and the kernel, all 4 MB of the
machine's memory (and up to 16 MB), and the 286's hardware task switching. A 286 cannot drop back to real mode
without a reset, so **the BIOS is retired after boot**: the kernel drives every part of the machine itself (the
interrupt and timer chips, the keyboard controller, the floppy and hard disk controllers, VGA, the mouse). This
replaces the decision (also 2026-12-07) that the code would stay 8086-only. The boot sector and the code that runs
before the switch stay 8086-safe (`cpu 8086`), so an 8086 PC can at least boot far enough to say it needs a 286.

## How the code is written
Decided 2026-12-07: today's practice, as far as assembly allows it: layered modules, a written calling convention,
errors in the carry flag inside the kernel and as negative errno values at the system-call boundary, tables instead
of repeated code, named constants, sections with a zeroed .bss, a panic routine, and tests that type at the machine
and read its screen. The rules are docs/CONVENTIONS.md, and a test checks what a script can. Small and readable
before fast or complete.

## The ladder
Each step boots, has a test, and ends with a boot on the PS/2 in 86Box. Steps 0-10 are done (0.27.1): step 9's floppy driver came early; pfs is read in the kernel (read-only, from drive B:) ahead of step 11; each window of the window manager runs its own shell; graphical windows, shared libraries and the serial link came ahead of their steps. Step 14 (the window server) is done (14a-14d, 0.33.0-0.36.0: pseudo-terminals, /dev/fb0, /bin/wm, the kernel's window manager removed): on 2026-12-07 the server ran on the PS/2 in 86Box, with terminals tiling (Alt+Enter), the launcher, the whole tour, Alt+F1 to the console and back, and Alt+Q (see "The applications").

| Step | CPU | Learned | What boots |
|---|---|---|---|
| 0 | 8086 | The BIOS, the 512-byte boot sector, segments, the 8250 UART | "perdiaOS" on screen and on COM1 |
| 1 | 8086 | FAT12 from the boot sector: the root directory, the cluster chain, LBA to cylinder/head/sector, int 13h | The boot sector loads the file KERNEL.BIN |
| 2 | 8086 | VGA text memory, the CRTC cursor, the keyboard through int 16h | A console |
| 3 | 8086 | Line editing, a command table, docs/CONVENTIONS.md | **Milestone 1: the command line** (0.4.0) |
| 4 | 8086 | System calls (`int 80h`, Linux numbers, errno), file descriptors, a tty with ANSI escapes, user and kernel apart | The shell uses only system calls (0.5.0) |
| 5 | 8086 | The VFS, FAT12 in the kernel (through int 13h), paths, `open`/`read`/`getdents`/`stat` | `ls`, `cat`; `/dev` with `tty` (0.6.0) |
| 6 | 8086 | **The drawn terminal:** VGA mode 12h set from our own register tables, our own 8x16 font, a cell grid, hardware scrolling, a drawn cursor | The kernel boots straight into a terminal drawn in graphics, 80 x 30 (0.10.0) |
| 7 | 8086 | Programs: an executable format of our own, `vfork`/`execve`/`exit`/`wait4` (one program at a time) | `/bin/hello`; the shell runs programs from `/bin` (0.9.0) |
| 8 | 286 | 16-bit protected mode: GDT, IDT; the BIOS retired (the interrupt, timer and keyboard drivers of our own already exist) | **Milestone 2: the kernel runs in protected mode** (0.15.0) |
| 9 | 286 | The floppy controller (NEC 765) and DMA (8237) | The file system through our own driver (the driver: 0.11.0, in real mode) |
| 10 | 286 | Processes: an LDT each, the scheduler on the timer, `fork`, the 287 FPU's state | The shell is `/bin/sh`; two programs at once (0.20.0) |
| 11 | 286 | The PS/2's XTA hard disk controller, a partition table, perdiaOS's own file system | `/dev/hda`; perdiaOS installed on the hard disk and booted from it |
| 12 | 286 | `/dev/fb0`, mode 13h, several terminals and Ctrl+Alt+F1..F7 to switch between them and the GUI | Terminal and graphics side by side |
| 13 | 286 | The 8042's second port and the PS/2 mouse | `/dev/mouse`; a pointer |
| 14 | 286 | A window server, windows, a terminal emulator | **Milestone 3: the graphical system with a terminal** (0.36.0) |

Decided 2026-12-07: **the system boots straight into a terminal drawn in graphics** (step 6), not a text-mode command
line: the kernel sets VGA mode 12h itself, and every terminal is a grid of cells drawn into the framebuffer, so the
graphical side exists from the first screen and the GUI later becomes another screen to switch to (step 12). Text
mode stays as a fallback. Decided 2026-12-07: work that does not depend on the step before it is built at the same
time on branches of its own (the interrupt, timer and keyboard drivers ahead of step 8; long file names).

## The graphical system
Decided 2026-12-07: **the GUI is modelled on Hyprland**: a keyboard-driven dynamic tiling window manager (the dwindle
layout: each new window splits the focused one), gaps between windows and a coloured border on the focused one,
workspaces 1-9, a top bar (workspaces, the focused window's title, the clock), a text configuration file in
Hyprland's style (`/etc/wm.conf`: `general { gaps_in = 4 }`, `bind = ALT, RETURN, exec, terminal`), and simple
animations as far as a 16 MHz 286 allows. **The mod key is Alt** (the PS/2's keyboard has no Windows key): Alt+Enter
a terminal, Alt+arrows focus, Alt+1..9 workspaces. Until processes existed (step 10) the window manager ran in the
kernel, its windows terminals drawn from terminal cell grids; since step 14 it is a program, /bin/wm, owning
`/dev/fb0` and the keys, as a Wayland compositor does, reached with Alt+F7 and left with Alt+F1. docs/GUI.md has the
design.

## Machines
Decided 2026-12-07: QEMU for the fast loop and the tests; 86Box, with the original BIOS, as the real machine. QEMU's
oldest CPU is a 486 and its BIOS needs a 386, so it cannot show what an older chip would refuse; NASM's `cpu`
directive catches that at build time and 86Box at run time.

Decided 2026-12-07: **one real machine, the IBM PS/2 Model 30-286** (86Box `ibmps2_m30_286`): a 286 at 16 MHz with a
287XL, 4 MB (2 MB until 2026-12-10), VGA on the motherboard, a 1.44 MB drive (which reads the 720 KB disk), a PS/2 mouse port and a 112 MB
hard disk. It carries the best its chip family and bus took in its day; the system is to drive all of it
([docs/HARDWARE.md](docs/HARDWARE.md)). The Amstrad PC2086 (an 8086) was a second machine until 2026-12-07; its
`machines/pc2086/86box.cfg` is kept, unused. Each machine's `86box.cfg` is committed under `machines/<id>/` (no ROMs).

## Disks
Decided 2026-12-07: **one 720 KB 3.5" FAT12 image** (the PS/2's 1.44 MB drive and QEMU read it). The boot sector
carries the disk's BIOS Parameter Block, and `tools/mkimage.py` lays the disk out from it, so the geometry has one
source (docs/DISK.md).

## File systems
Decided 2026-12-07: **FAT12 from step 1.** The kernel is a file (`KERNEL.BIN`) that the boot sector finds by name,
and programs and data live on the same disk. FAT12 is small enough to learn whole, and any other system can read
and write the disk, so files are put on it from the workstation (`tools/mkimage.py`) and checked by a reader that
is not ours (mtools). It sits behind the VFS (step 5).

Decided 2026-12-07: **long file names on the floppy** through VFAT (the extra directory entries Windows 95 added and Linux's
vfat reads), so names are not held to 8.3 while the disk stays readable everywhere. Decided 2026-12-07: **the hard disk
gets perdiaOS's own file system** (step 11), on UNIX lines: long names, inodes, directories as files, permissions and
times, checked by an fsck of our own. The VFS lets it sit beside FAT.

Decided 2026-12-10: **pfs keeps a copy of its superblock in the partition's last block** (docs/PFS.md, "The superblock's
copy"), made by mkpfs and refreshed by fsck_pfs; the version stays 1 and no features bit is set, so the kernel's
read-only driver mounts images with and without it. **fsck repairs** a block held by two files (the later holder gets a
copy), a hole in a directory (a new block of no entries) and a directory that does not start with "." and ".." (they
are written over its first 16 bytes; the entries overwritten go to /lost+found).

## Tools
Installed 2026-12-07: NASM 3.02 (with `ndisasm`), mtools, QEMU 11.1 (with `qemu-ui-gtk`), 86Box 6.0, gdb, CMake,
Ninja, Python, clang.
- **NASM** for everything up to and including the 286 (decided 2026-12-07).
- **`tools/mkimage.py`** (ours) writes the FAT12 floppy image; mtools is the cross-check in a test.
- **`tools/run-qemu.sh`**, **`tools/run-86box.sh`** start a machine in a window, closing its earlier window.
- **Tests** (`tests/boot_test.py`): QEMU with no window, driven through QMP; they type on COM1 and the keyboard and
  read COM1 and the screen.
- **Build:** CMake + Ninja + ctest; NASM is run by custom commands (`nasm -f bin`), since nothing is linked.
- **Open Watcom v2** (installed 2026-12-10 in /opt/watcom, or `$WATCOM`) for C programs: `wcc` compiles for the 286
  in the small model, `wlink` links a raw image, `wlib` holds the helpers; `tools/mkpex.py` (ours) writes the PEX
  header and the import table, `tools/inc2h.py` (ours) turns the kernel's constants into C headers. The rules are in
  `cmake/c.cmake`; docs/C.md has the whole of it.
- **Debugging:** `tools/run-qemu.sh --gdb` and gdb (`set architecture i8086`); `-d int,cpu_reset` logs the triple
  faults that protected-mode work is full of. The 86Box 6.0 build here has no gdb stub.

## Speed, memory and the hard disk (the plan of 2026-12-10)
Decided 2026-12-10: the system is slow to the eye on the PS/2 in two ways, and they have different causes.
**Starting things** (a program, a window, the window server) waits on the floppy: `disk_read_sector` reads one
sector a command and nothing keeps what was read, so each sector may wait most of a turn of the disk (about 200 ms)
for the next to come round under the head. **Responding and drawing** (the pointer, typing, scrolling, moving windows,
graphical programs) is the window server's own work and the VGA's bus: a hard disk or more memory does not change it.
The work is done in this order, each phase measured on the PS/2 before and after:

| Phase | What | Why |
|---|---|---|
| 0 | Measure on the PS/2: the timer chip's counter (about 1 µs) and a count of video memory bytes in the window server and the kernel; `tools/ps2_check.py` runs set workloads over the serial link and prints key-to-screen, pointer-to-arrow, scrolling, a window's move and opening, a program's start, one sector read against one track read, and a copy from extended memory to the VGA. 86Box's speed figure is read too (below 100 % the host is part of the cause) | QEMU's `-icount` counts instructions and gave gains that were not seen on the PS/2 (0.41.0) |
| 1a | Whole tracks read in one command; a block cache in extended memory (1-2 MB, in segments of its own, outside the kernel's 64 KB) under the floppy and, later, the hard disk; the window server, the libraries and the common programs read into it in the background after start | A program started a second time is a copy from memory (about 4 MB/s on a 286 at 16 MHz) instead of floppy reads |
| 1b | Response: the window server reads every waiting mouse packet and draws the arrow once; its loop builds its poll table only when something changed and reads the clock once a second; keys and the pointer are handled before drawing; drawing at most once a frame | A pointer packet costs a whole pass of the loop today (TD-266) |
| 2 | Drawing: damage gathered into rectangles and drawn once a frame; windows moved and terminals scrolled by copying through the latches (8 pixels of 4 planes a byte) instead of drawn again; the console's scroll moves by all the new rows once a frame (TD-031); the VGA's spare memory (26 KB a plane beyond mode 12h's 150 KB) holding save-under copies, the bar's pills and title bars drawn once, and the pointer's background; tables for scan-line addresses and the font's bytes as plane masks; the window server's code and data in two segments (done 2026-12-10, 0.65.0: code 26 KB of its 64, data and stack 24 KB of theirs) | Video memory is the PS/2's cost; a copy inside the VGA is its fastest operation |
| 3 | Moving graphics for programs: Mode X (320 x 240 x 256) with page flipping and an ioctl to wait for the vertical retrace on `/dev/fb0`; a sprite and blit library in libgfx through the latches; back buffers in extended memory; for windows, a blit request and a pixel buffer shared by a program and the server (one segment in both LDTs) with a request to show a rectangle of it, in place of each request copied twice (TD-174) | Animation without flicker, and windows that scroll without drawing again |
| 4 | Step 11: the hard disk (XTA on the PS/2, ATA for QEMU's tests), pfs written, the boot loader, the installer; then a program's code shared by its copies (as UNIX's shared text), and backing store for covered graphical windows | Loading from a disk about 20 times faster than the floppy |

Decided 2026-12-10: **phase 0's tools** (docs/SPEED.md). Time is read by the machine on its own timer and only
carried over the serial link: the fine clock is `clock_gettime(CLOCK_MONOTONIC)` (Linux's call 265), the jiffies and the
timer's latched count, with counter 0 moved to mode 2 so that a count read back says how far the jiffy has gone (198
bytes in the kernel's segment). The window server's measuring build is the same sources assembled with
`-DPERDIA_PROFILE` (user/wm/prof.inc: macros empty otherwise, so the normal server is unchanged byte for byte), on a
second floppy, build/perdia_prof.img; its numbers go out through a file in /tmp that it writes when asked by
`/bin/wmstat`, whose requests ride the configuration request (VT_WMCONFIG, text starting with "@"), which reaches the
server from tty1 with no kernel change; a new ioctl would have cost kernel bytes for a tool used at a phase's ends. To
drive the window server without a keyboard, the measuring server types keys queued by `wmstat -k` itself, one at a time,
each when the last one has been seen: a key's time is its own. `tools/ps2_check.py --speed` runs the workloads and
prints and saves (CSV) one table. Programs are timed by `/bin/time`, with the disk's reads, sectors and the block
cache's hits each start caused (/dev/blkstat, step 11a, read by `/bin/blkstat` before and after).

Decided 2026-12-10: **the PS/2 has 4 MB** (`mem_size = 4096`), the most its board takes, for the block cache, back
buffers and more programs. The BIOS tests all memory on a cold boot and cannot be told to skip it (IBM's BIOS has no
such setting, and no ROM is changed); a warm restart (Ctrl+Alt+Del, or `reboot`, which stores 1234h at 0040:0072)
skips the test. The first cold boot after the change may give POST error 164 (memory size); `cmos fix` writes the
size the BIOS counted.

Decided 2026-12-10: **step 11's plan: perdiaOS installed on the hard disk, and the disk written.** An installed
system that cannot keep a file is not worth installing, so pfs is written by the kernel as part of the step. The
kernel's segment has about 17 KB free and must keep 8 KB, too little for the drivers, a cache and a writing file
system, so they take the way docs/CONVENTIONS.md gives for a driver that does not fit: **the storage segment**, a
code segment of the kernel's own (kernel/storage/), reached with far calls as the shared libraries are. In it: the
floppy driver and the FAT reader (moved out of the kernel's segment, which so gains room), the XTA driver (the PS/2)
and an ATA driver (QEMU has no XTA controller: the whole install is tested there), the block cache in extended memory
(phase 1a above), and pfs, read and written: the write-back cache, the order of writes and the mount rules of
docs/PFS.md ("What is to come with the hard disk"), `sync`, and `reboot` and `halt` writing every dirty block and the
clean bit first. A volume found unclean mounts read-only and says that fsck must run; `/bin/fsck` checks and repairs
on the machine as `tools/fsck_pfs.py` does on the host. The loaders use the BIOS (int 13h works before the switch to
protected mode): the MBR loads the active partition's boot block, which loads a second stage from the boot area,
which finds the kernel by its path in pfs; a kernel started from drive 80h mounts `/` from `/dev/hda1`, read and
write. The installer: `/bin/fdisk` (the MBR and the partition), `/bin/mkfs` (an empty pfs, through libpfs), then
`/bin/install` copies the floppy's tree through ordinary file calls, writes the loaders and marks the partition
active; `install -y` asks nothing, for the tests, and the host's `tools/fsck_pfs.py` checks the disk it made. fdisk,
mkfs, fsck and install are written in C (the pilot of "The language"). The branches: 11a the storage segment (the
floppy and FAT moved, the block cache), 11b the XTA and ATA drivers and `/dev/hda`, 11c pfs written, 11d the loaders,
11e the installer and fsck.

Decided 2026-12-10 (11a, docs/STORAGE.md): **the storage segment is assembled with the kernel**, as a section of its
own placed in KERNEL.BIN after the kernel and moved to a block of its own at start (above 1 MB first), not as a file
of its own: nothing has to find a file before the FAT reader is running, and the two sides share names; a script
check stands in for the separation NASM does not make. Its code keeps the kernel's convention (DS = the kernel's
data), so its variables stay in the kernel's .bss; only code and constant tables are in it. **The block cache's
buffers are 1 KB**, pfs's block, keyed by drive and first sector; their number is a third of extended memory in steps
of 64 (one descriptor each), at most 1 MB, 32 on a machine with none. **A miss reads to the end of the cylinder** in
one command, into an 18 KB track buffer in the kernel's tables (one 64 KB page, so no DMA boundary is crossed), and
the cache copies the blocks out: the buffers are not side by side, and the copy is nothing beside a turn of the disk.
The background read of the system after start (phase 1a's last part) is left for later (TECH_DEBT.md TD-371).

Decided 2026-12-10 (fix/read-speed, docs/STORAGE.md, "Reading from the cache"): **a file in the block cache is read
with one copy, by words, and an open looks first where the last one in its directory found its file.** Measured in
QEMU by its instruction count (each repeated MOVS counted once a byte or word moved), /bin/readtest reading /bin/wm
(35 KB) four times from the cache took 777 000 instructions: about 44 % were the two byte-by-byte copies of every byte
(the FAT reader into the VFS's buffer, then to the program), 8 % the check for a pending signal at every return to the
program (a loop over the 16 signals even with none pending), 7 % the names built and compared at each open's search
of /bin (every 8.3 name compared twice, each character lowered through a gate into the kernel's segment). After: 394 000
(fat_read_chunk gives the bytes' place in the cache and the VFS copies them to the program by REP MOVSW, as pfs's
read already did; a signal check with none pending is one test; a directory search takes a sector's 16 entries at
one look in the cache, compares an 8.3 name once, and starts at the file the last search of that directory found,
from a hint kept for 4 directories). The walk of a file's cluster chain was already kept from one read to the next
(fat_walk) and is not changed. The PS/2's rows that started this work (0.54.0: wc /bin/wm 3 221 ms, wmconf -e 3 288
ms, the launcher 3 597 ms) were not this path: each read the floppy (5, 4 and more cylinder reads) and waited for its
motor to spin up (0.5 s; the motor stops 3 s after a read, and the tool types each command over the serial link
later than that); cached, wc /bin/wm takes 0.15 s before and 0.12 s after at QEMU's 286 pace (-icount shift=8), most
of it wc's own loop. That is TD-480. pfs's read path already had
this shape and is left alone (11c is changing pfs); its holes are read 64 bytes a chunk (TD-482).

Decided 2026-12-10 (11d, docs/BOOT.md): **the loaders read by LBA, turned into CHS with the geometry the BIOS gives**
(int 13h AH=08h), not by a partition entry's CHS fields, which are written for one geometry (QEMU's BIOS shows the
same disk with another); the PS/2's BIOS has no int 13h extensions, so what they read must lie below cylinder 1024.
The MBR (boot/mbr.asm) boots any active partition and hands its boot block DL and DS:SI (the entry), as PC MBRs do;
the boot block and the second stage are **one binary** assembled from 7C00h (build/pfsboot.bin), split by mkpfs
between block 0 and the boot area, so that in memory the second stage calls the boot block's routines. **The
kernel's path on a pfs disk is `/boot/kernel`**, as UNIX keeps it, not the floppy's 8.3 name. The kernel is read in
runs of blocks side by side on the disk, a run split only at a track's end and a 64 KB line (the disk's DMA), and
handed over exactly as the floppy's boot sector does, with DL = 80h. The kernel's banner comes before its panic when
the root cannot be mounted, so a hard disk boot says where it came from until 11b and 11e mount / from /dev/hda1.

Decided 2026-12-10 (11b, docs/STORAGE.md, "The hard disk"): **both hard disk drivers are in the storage segment,
behind the block devices' calls**, and the kernel uses the controller it finds (the ATA ports first, then the XTA
ones: an empty bus reads FFh). The XTA driver, for the PS/2, sends a command block and moves the sectors by DMA
(channel 3) through the track buffer, resting with HLT until IRQ 14 or the tick; its protocol follows 86Box's
emulation of the controller, as QEMU has none (it is checked on the PS/2: the banner's line and ps2_check's hda row).
The ATA driver, for QEMU's tests, is polled with the drive's interrupt off, by LBA28. The geometry comes from the
controller (the XTA drive's IBM type through IBM's table, the CMOS's type as the fallback; ATA's IDENTIFY), never from
a constant. **A miss reads the rest of its track**, rounded up to whole blocks, in one command (a judgment: TD-450).
**/dev/hda is the whole disk and /dev/hda1-/dev/hda4 the MBR's partitions** (Linux's names and numbers), read from
sector 0 through the cache at each use, so a table just written is used; they are read and written from the position
and have a size (SEEK_END). **A write to them is write-through**: each sector goes to the disk at once and into every
buffer holding it (a raw device's blocks and pfs's start at different LBAs on an odd partition), so a raw device and
a volume on it never disagree; 11c's writes of pfs go through the cache's dirty buffers instead. Two C programs serve
them: /bin/dd (if, of, bs, count, skip, seek) and /bin/blockdev (--getsz, --getsize64), Linux's tools by name.

Decided 2026-12-10 (11c, docs/PFS.md and docs/STORAGE.md): **pfs is written by the kernel, in the storage segment,
through the block cache.** A change is made in a buffer and the buffer marked dirty (write-back); the writes docs/PFS.md
orders are made at once (a new inode before its entry, a link count up before a new link, an entry removed before its
inode's count drops, the new name of a rename before the old one goes, a new block of pointers or of a directory before
the pointer to it). Two more were added to that list: **a freed inode is zeroed and written at once**, after its blocks
are cleared in the bitmap (in memory) and before any of them can be allocated again, and **a truncation writes each
block of pointers it keeps and then the inode at once**: without them a crash could leave two inodes holding one block,
which fsck can only repair by guessing (a copy for each). **The inode cache keeps dirty inodes** (stored in their block
at a sync or when the entry is taken), still 8 entries in the kernel's .bss (TD-103).

Decided 2026-12-10 (11c): **the floppy driver writes** (WRITE DATA, a run to the end of a cylinder in one command), so
that pfs is written and tested in QEMU on /dev/fd1 before 11b's hard disks; the cache writes a dirty block together with
the dirty blocks next to it on the disk (up to the track buffer's 18 KB), so a sync of a file written in one go is a
few commands. **The write-back every few seconds** is counted by the timer's tick (a change 5 s old, the disks idle for
half a second) and done by the kernel's step (kernel/syscall/tty_session.inc) at the next return to a program or in the
idle loop: never from an interrupt, and never in the middle of a system call. Tuned, not measured (TD-460).

Decided 2026-12-10 (11c): **a clean pfs volume is mounted read-write** unless mount asks for read-only (MS_RDONLY); the
mount clears the clean bit, counts the mount and writes the superblock at once. An unclean one (or one on a
write-protected disk) is mounted read-only and the console says why. umount, and reboot and halt (which unmount
nothing but stop all writing), write everything, set the clean bit last and then write the superblock's copy.

Decided 2026-12-10 (11c): **the system calls that change a disk's files** are Linux's: link, unlink, rename, mkdir,
rmdir, symlink, chmod, utime, truncate, ftruncate, sync, fsync; the commands that use them (sync, cp, mkdir, rmdir, ln,
chmod, touch) are small C programs in /bin; rm and mv, which were /tmp's, work on pfs too. Permissions are not checked
(one user); fsync writes the file's whole volume.

Decided 2026-12-10 (11e, docs/INSTALL.md): **a kernel started from the hard disk mounts / from /dev/hda1** in the
mount table's first slot, over the FAT's root (which is then never mounted), so walks from "/" go on into the volume and
its "dev" and "tmp" are the kernel's as on the floppy; read-write when clean, else read-only with the console's message
to run `fsck -y /dev/hda1`. The floppy drives stay devices for the person to mount. Shared libraries are read from /lib
of the root, whichever file system it is. **fsck is not run at start** (TD-493): the message says to run it, and fsck
may repair the read-only root and then asks for a restart.

Decided 2026-12-10 (11e): **the installer is four C programs sharing a static library**, libpfs (the format, an empty
pfs, the MBR's one partition, the y/N question, "is it mounted"): fdisk (show; -i one partition over the disk), mkfs
(as tools/mkpfs.py), fsck (as tools/fsck_pfs.py: its passes, repairs and exit status, in 64 KB: a nibble and a byte an
inode and the block bitmap, TD-492) and install, which calls libpfs's routines rather than running fdisk and mkfs. Each
asks y/N before it erases, does nothing when its input is not a terminal unless -y is given, and does not write a disk
that is mounted. install writes the MBR's table and code in one sector write, the loader before the copy, then copies
the running tree through ordinary file calls (the kernel to /boot/kernel; /dev, /tmp, /mnt made empty; /apps copied as
any directory, so the applications disk in B: comes along). The loaders are on the system floppy as its data:
/boot/mbr.bin and /boot/pfsboot.bin. The four programs and the loaders take 36 KB of the system floppy (fdisk 5 452
bytes, mkfs 5 600, fsck 13 890, install 8 692, the loaders 2 724), which keeps 280 576 bytes free.

Decided 2026-12-10 (11e): **/etc/rc mounts the applications disk only when /apps/bin is missing**
(`ifmissing /apps/bin mount -q /dev/fd1 /apps pfs`; `ifmissing`, the shell's third command for scripts, the opposite
of `ifexists`): a hard disk the installer gave the applications keeps its own /apps, a floppy left in B: does not cover
it, and a hard disk installed without them still mounts the disk in B:.

## The language
Decided 2026-12-10: **C, with Open Watcom v2, for new user programs and libraries**; the kernel, the boot code, the
drivers and the window server stay in NASM. Open Watcom was chosen over gcc-ia16 for its register calling
convention, `#pragma aux` (a system call or a call into an assembly library is written in place, with its
registers named) and its OMF linker, which places segments as the one-segment PEX format needs. Watcom's own C
library is not used (it is DOS's or OS/2's): programs reach the kernel through `int 80h` and the shared libraries
only, with a small static helper library of our own (docs/C.md). The pilot is /bin/chello; the first C code after
it is step 11's installer (libpfs, mkfs, fdisk, install), after which C is judged on code size, the time to write
it and the bugs found.

## The applications
Decided 2026-12-07 (docs/APPLICATIONS.md): perdiaOS provides what an application needs for its interface as
libraries built into the system. The launcher is Alt+R; installed applications are described by manifest files in
/usr/share/apps; libraries are shared segments reached with far calls, as OS/2 1.x had them on the 286; graphical
programs draw through requests to the window manager, clipped by it, rather than into framebuffers of their own.
The order: the launcher for terminal programs, shared libraries, room in the kernel, graphical windows with libgfx
and libwin, libui and the first applications, then the mouse and the window server.

Decided 2026-12-07: **the window server comes next** (step 14 brought forward, before libui, sound and the mouse).
The kernel's 64 KB segment had 5.8 KB left, and the window manager, its configuration reader, the drawing code and
the font (about 23.5 KB) are kernel code only because the window manager was built before there were processes. As
a program, the window server keeps /dev/win's requests and events, so libgfx, libwin and the clock do not change;
widgets and the mouse are then built where they belong. The rules that keep the kernel small from now on are in
docs/CONVENTIONS.md, "The kernel's 64 KB".

Decided 2026-12-07: **step 14's shape.** Terminal windows are pseudo-terminals (/dev/ptmx, 0.33.0) run by a terminal
emulator in the window server; the window server owns the hardware through /dev/fb0 (the planes' selector and IOPL 3,
0.34.0), taking screen 7 in turn with the console as Linux's VT_PROCESS mode does; the console keeps the kernel's own
text drawing, its font moved to the kernel's tables; the kernel starts /bin/wm the first time screen 7 is shown, and
plain Alt+F1 / Alt+F7 switch screens (a host's desktop takes Ctrl+Alt+Fn). Four branches: 14a ptys, 14b /dev/fb0,
14c /bin/wm, 14d the kernel's window manager removed.

Decided 2026-12-07: **the window server's form (14c, 0.35.0; docs/GUI.md, "The window server").** /bin/wm is the
kernel's window manager lifted whole into a program (user/wm/), with a terminal emulator per terminal window on a
pseudo-terminal and the kernel's drawing code. The console, tty1, stays the console: the server's first window is a
shell on tty2. The kernel starts the server the first time screen 7 is asked for, on tty1 and as its parent; "wm FILE"
becomes the server's argument, or a message to the running server. /dev/win is a relay: the kernel keeps each window's
owner, size, timer and event queue, passes the drawing records to the server as messages (a 1 KB ring, a writer
waiting for room) and takes the server's events into the queues; a message hands the server the CPU at once
(sched_hand_to), the one exception to round robin, so programs that keep the CPU busy do not starve the drawing. The
terminals' grids live in a second segment that /dev/fb0's owner may ask for (FBIOMEM), the only program given two
until programs have several (TD-180). A process may hold 16 descriptors (the server holds a master per window). The
kernel's own window manager stays built, unreached, until 14d.

Decided 2026-12-07: **the kernel without its window manager (14d, 0.36.0).** The kernel's window manager, drawing
library, configuration reader (lib/conf.inc stays for /bin/wm, /bin/wmconf and /bin/launch), its file reader
(vfs_read_file), the window terminals' grids at 90000h and the window shells' spawning left the kernel. The screens'
switching moved into kernel/fs/fb.inc, beside /dev/fb0, whose owner is the only other screen; the kernel starts one
program of its own, the window server (proc_spawn); the keyboard types into tty1 only, and the step sends SIGHUP to
hung-up pseudo-terminals in both kernels. The kernel's tables moved down to 90000h and the selectors after the grids'
moved down by 8. The kernel's segment went from 7.7 KB to 25.7 KB free; KERNEL_FREE_MIN is 8 KB and no large table
is left in the segment (the serial device's buffer moved to the tables). The window server keeps its terminals'
grids in FBIOMEM's second segment: measured, its image (29.7 KB) and the grids (33.7 KB) would fit one segment with
2.1 KB to spare, too little to grow (TD-180).

Decided 2026-12-07: **the next batch** (after step 14), all of it wanted: floating windows with a floating launcher
(Alt+R) that closes once an application is chosen; the bar's CPU, memory and date (network and volume once they
exist); libui; sound, the PC speaker first, then a **Sound Blaster 16** driven first through its Sound Blaster 2.0
compatible DSP and its OPL (the most widely supported card, and the simplest way into it); the mouse (step 13); and
**networking** on an **NE2000** (the most widely supported ISA network card, emulated by 86Box and QEMU), its driver
in the kernel and the TCP/IP stack a server program, as the window server is, so the kernel stays small.

Decided 2026-12-07: **the kernel counts each process's CPU time** (0.31.0; docs/PROCESSES.md, "CPU time"), an
exception accepted to the rule that applications add no kernel code. /bin/btop asked for it, but the counter is the
system's, not the program's: Linux keeps the same (utime in /proc/<pid>/stat, the idle field of /proc/stat), and
ps's TIME and times() will read it too (TD-084). It costs 4 bytes per process and 256 bytes of the kernel's segment
(5.8 KB free became 5.6 KB), which the window server's move (step 14) more than pays back.

Decided 2026-12-07: **the look is "perdia night"** (0.37.0; docs/GUI.md). The VGA's 16 DAC entries are a dark theme
(a near-black background, cool grey text, neon accents, cyan the accent) numbered in ANSI's order (red 1, blue 4), one
table in lib/palette.inc for the kernel and the window server; each number keeps a role in every theme (0 background,
7 text, 8 lines, 14 the accent, 10/11/9 good, warning, error). A theme is a `palette { colorN = rgb() }` section;
`source = FILE` reads one more file; the server writes the DAC and the console keeps the kernel's colours. The
wallpaper is a two-colour ordered dither by scan line, painted with set/reset; the bar is pills on the wallpaper with
a table of modules (CPU, memory, date, time; network and volume to come).

Decided 2026-12-07: **the window server sleeps in poll and paints by damage** (0.41.0; docs/GUI.md, "Speed" and
"Painting without flicker"). `poll` (168, Linux's number and meaning) replaces WIN_WAIT; /dev/procs is pollable;
timed sleeps and hand-offs carry a key to the server, the shell and back without waiting for a tick. Writing to a
terminal never draws: flushes are paced by their cost (jump scroll). Windows that stay put keep their pixels, the
background is painted only in the gaps, and WIN_EV_EXPOSE names the damaged part (the size comes with WIN_EV_RESIZE).
Fills use write mode 3 with cached registers; no glyph cache in off-screen video memory, which is kept for the
wallpaper's pattern (9600h-C5FFh) and save-under (C600h-FFFFh).

Decided 2026-12-07: **libraries may import libraries** (0.39.0; docs/LIBRARIES.md), which libui needed: a library's
far pointers are written once at load into its own code segment, and a process gets the libraries its libraries
need. libui (/lib/libui.so, the fourth and last library slot) is a static widget table and handlers per program; the
pointer event it expects from /dev/win is type 8 (x, y, the buttons held).

Decided 2026-12-07: **sound** (0.38.0; docs/SOUND.md). The speaker is reached by Linux's KIOCSOUND and KDMKTONE on
any terminal, and BEL sounds it; /dev/dsp takes OSS's requests and has one owner at a time; 8-bit mono uses the Sound
Blaster 2.0 commands on DMA 1, 16-bit and stereo the 16's own on DMA 5; /dev/mixer is a file of six bytes; FM is a
kernel device (/dev/dmfm0) of register and value pairs, because a program in ring 3 has no ports; libsnd is static.
The first shell runs /etc/rc, where the start-up chime is a commented-out line.

Decided 2026-12-07: **networking** (0.40.0; docs/NETWORK.md). The kernel drives the NE2000 (300h, IRQ 9) and gives raw
frames to one program through /dev/eth0; TCP/IP is the program /bin/netd. Programs reach it through /dev/net, a
rendezvous relay (one request a socket at a time), not socket system calls: a socket is a descriptor, read, write and
close are the ordinary calls, the rest are ioctls; the resolver is in the static libnet. /dev/net read before any
request gives the stack's state as a line, for the bar.

Decided 2026-12-07: **the 287** (0.42.0; docs/PROCESSES.md, "The FPU"). The FPU's state is switched lazily (TS at each
switch, #NM gives the FPU to the process that uses it); the 94-byte save areas are in the process area, not in the
kernel's 64 KB nor the program's slot; programs ask sysinfo's `fpu` byte and never probe; without an FPU the kernel
sets EM and an FPU instruction is SIGILL (no emulator); an unmasked error is SIGFPE through IRQ 13 (or #MF). user/libm
is static and uses 8087 instructions only. /bin/mandel keeps fixed point and uses the FPU past its zoom limit; its
slices follow each other without waiting for the timer (0.43.1).

Decided 2026-12-07: **the mouse** (0.43.0; docs/MOUSE.md). The device is /dev/mouse, with the packets of Linux's
/dev/input/mice (/dev has no subdirectories): motion accumulates between reads, button changes are queued; one
handler serves IRQ 1 and IRQ 12 and sorts bytes by the 8042's AUX bit. A pointer event in /dev/win is type 8 (x, y,
buttons), and unread motions merge in the queue.

Decided 2026-12-07: **floating windows and the pointer** (0.44.0; docs/GUI.md). A float's left edge and width are
multiples of 8 pixels; whoever draws a window leaves out the floats above it; save-under (off-screen video memory)
serves the topmost small float, larger ones are repaired. Alt+R is a floating launcher that asks the server to start
the application (`ioctl VT_WMSPAWN`) and closes. Animations are XOR outlines for a time by the clock (100 ms), ended
by a key. The pointer is drawn with save-under, appears when the mouse is first used, and a drag is an outline
applied on release; a click reaches a terminal's program as GS, column, row.

Decided 2026-12-07: **speed is judged on the PS/2 in 86Box, not in QEMU.** QEMU's -icount counts instructions and
takes an access to video memory for one; on the PS/2 the fast tour takes 100 s where QEMU at a 286's speed takes 65 s.
The next speed work measures on the machine (over the serial link) and counts the bytes of video memory touched.

Decided 2026-12-10: **the window server's configuration** (docs/CONFIG.md, docs/GUI.md). The file is read a line at a time
(`conf_feed`, 128 bytes of the file at once into a record: no 6 KB buffer in the server's segment), so a file may be of any
length; `source = FILE` is read **in the line's place** and nests three deep (`conf_enter`, `conf_leave`), as Hyprland reads
it; a gradient colour (several colours and an angle) is read as its first; `exec-once` names the windows the server opens
at its start in place of its shell; the Hyprland keywords the window manager has no use for are errors that name them;
`/bin/wmconf` says a value held to a range or a setting not used (warnings, not errors) and `wmconf -e` prints only those
and the errors, which the `showconfig` dispatcher (Alt+E) shows in a window. The exec table grew from 192 bytes to 1 KB
(places in units of 4 bytes), a window's command passes 8 words. Window rules match a terminal window's program
(`class:`) and the start of its command (`title:`).

Decided 2026-12-10: **time zones** (docs/HARDWARE.md). The clock keeps UTC; `/etc/TZ` holds a zone in POSIX's TZ form with
`Mm.w.d` daylight saving rules (lib/tz.inc), which `date`, the bar and /bin/clock show; the floppy ships no `/etc/TZ`
(UTC), the tests use floppies that have one. `date -s`, `time()` and the files' times stay UTC.

Decided 2026-12-10: **the bar** (docs/GUI.md). When the title would have less than 9 characters of room beside nine
workspaces the bar is compact (the used workspaces only) and the modules are placed again; a title that is cut ends in
dots; the date and the clock are written from formats (strftime's letters, 14 characters at most). Each terminal keeps
the name of its own program, so a floating window's title bar names it while another window has the focus.

Decided 2026-12-10: **a login screen, and a second session in the look of the mid-1990s desktops.** Now that perdiaOS
installs on a hard disk, screen 7 opens on a login screen (docs/GUI.md once built): the user (one, for now, in
/etc/passwd) and the session to start, `tiling` (the Hyprland-like window manager of step 14, the default) or
`desktop`: overlapping windows with bevelled grey frames and a dark blue title bar with minimise, maximise and close
buttons, a taskbar at the bottom with a start button, a menu built from /usr/share/apps, a button for each window and
a clock, icons on the desktop opened by a double click, and libui's widgets drawn bevelled to match. The art and the
names are perdiaOS's own. A password is optional: a user with none logs in with a click or Enter. The login screen
comes when screen 7 is first asked for (Alt+F7), where the window server starts today; the console still starts at
boot. Both sessions are /bin/wm, whose code and data are first split into two segments (phase 2 of the speed plan
above), which gives the room. The branches, in order: the split of /bin/wm; the login screen; the desktop session
(windows, taskbar, start menu, its theme); then the desktop's icons and libui's look.
Decided 2026-12-10, the same day: **the desktop session is two programs, as the desktops of 1995 were.** /bin/wm (NASM)
draws the windows' look (the bevelled frames, the title bars and their buttons, moving and resizing): the hot path,
where video memory is the cost. The taskbar, the start menu and the desktop's icons are **/bin/desk, a C program**
(Open Watcom, "The language" above) drawing through libwin like any graphical program: UI logic, where speed hardly
matters and C is quicker to write and to read. /bin/wm gives it what a client cannot do alone: a window kind that
stays on top and is never covered (the taskbar), the desktop's window kept below all others, the list of windows and
their titles, and requests to minimise, restore and focus one. The window server's segment so keeps its room, and
the desktop follows the rule that applications add no code to the core.
Decided 2026-12-10, the same day: **the desktop's look is dark and modern, not a replica of 1995.** The layout keeps
what that era got right (overlapping windows, a taskbar, a launcher menu, icons on the desktop) in a style of perdiaOS's
own, taken from the best of Linux, UNIX, macOS and Windows: perdia night's dark palette and its cyan accent (as the
tiling session); flat dark surfaces with a thin line border, the focused window's border in the accent, rounded
corners and the soft shadow; a title bar of one piece with the window, its three buttons on the right as small
coloured dots (minimise amber, maximise green, close rose) that show their glyph when the pointer is over them; a
**floating taskbar**, a rounded bar a few pixels above the bottom edge, the launcher button on the left, a button for
each window in the middle (the focused one marked in the accent), the tray (date, clock) on the right; a **launcher
menu** rising from its button with a field that filters the applications as one types, the list of /usr/share/apps,
and Log off and Shut down at its foot; the login screen in the same style. A window is moved by its title bar,
resized by its edges, maximised by its middle dot or a double click on its title bar, and minimised to the taskbar.
Decided 2026-12-10: **the applications after the desktop session**, each working in both sessions (tiling and desktop),
in C (Open Watcom), with what is reusable in a library: (1) a text editor that is a **terminal program first**, drawn
with a text-UI look in character cells (a menu bar, dialogs, a scroll bar, a status line, in perdia night's colours),
with nano's core keys, line numbers, search and replace, cut and paste, undo and redo, and syntax colours (assembly, C,
shell, configuration files), run in any terminal: a window, a window made full screen, the console; a clear key always
quits to the shell. Its widgets are a **text-UI library (libtui, C)** for every terminal program, and its text buffer
(lines, undo, search) a library shared with (2) a **windowed text editor**, a graphical program on libui. (3) **Mouse
in terminals:** the window server's terminal emulator and the console report clicks and the wheel to a program that
asks, as xterm does (its DEC private modes 1000/1006), so a text-UI program's menus and scroll bar can be clicked: done in the window server (0.76.0: modes 1000, 1002 and 1006, the wheel, a grab from a press to the last release); the console does not report the mouse (TD-507 says why). (4)
A **Paint program** for 16-colour pictures (pencil, line, rectangle, ellipse, fill, the palette), which also opens and
saves the icons' PIC1 files. (5) **Games, as windows only:** Solitaire (Klondike, on a card library), Minesweeper and a
falling-blocks game of perdiaOS's own name and look (all three are done: Minesweeper 0.68.0, Stack 0.70.0, Solitaire 0.71.0; Solitaire is built on the card library, libgame's cards.c, and its drag shows an outline: decided in user/solitaire/table.c's header). The C programs reach libwin, libgfx and libui through C headers.

Decided 2026-12-10 (step/edit, 0.69.0): **libtui and libtext are static libraries**, as libpfs is (cmake/c.cmake,
`perdia_c_library`): a shared library cannot yet be written in C (TD-361), and wlink takes only the objects a program
calls. /bin/edit is about 20 KB on the disk with both. The cost is memory only when several text-UI programs run at
once (each has its copy, a few KB). **libtui keeps the screen as a grid of cells** (80 x 30 at most, the console's: two
grids, 9 600 bytes of bss) and sends only the cells that changed, since the terminals know only ESC [ H, ESC [ m and
ESC [ 2 J; the bottom-right cell is never written (it would scroll). **libtext is a gap buffer**, not a list of lines:
no bytes per line, typing costs nothing, and an edit elsewhere moves the gap with one REP MOVSB (user/crt/memmove.asm);
a line's start is found from the last line found. Undo is a list of records in a 4 KB block, a group of edits undone
whole or not at all. **edit holds files of up to 24 576 bytes**: the largest block malloc gives in the segment after
the code, the grids, the stack and the history, less 1 KB for typing; it refuses a larger file before the screen
changes. **Keys:** a terminal gives a key's bytes whole in one read, so an ESC alone after a tenth of a second is the
Esc key, ESC and a printable character Alt+that character; F10, Esc, or Alt and a letter open the menus (the console
and the windows send no F5-F12 and no Alt+letter to programs yet: Esc then the letter works everywhere). The window
server's terminals send PgUp, PgDn and F1-F4 as the console does. **Mouse:** libtui asks for xterm's modes 1000 and
1006 and reads both SGR reports and the window server's GS click, so menus can be clicked in a window now.

Decided 2026-12-10 (step/desk-wm): **the desktop session's protocol** (docs/WINDOWS.md, "The desktop's protocol";
docs/GUI.md, "The desktop session"). /bin/desk asks through /dev/win as any program: windows of a KIND (desktop, dock,
popup: `WIN_CREATE_KIND`, the kind in the create message's flags), request records (WIN_REQ_ACT on a window named by
its server-given SERIAL, WIN_REQ_PLACE, WIN_REQ_ICON) and events (WIN_EV_LIST, WIN_EV_MENU, WIN_EV_DISMISS); the list
of windows, more than an event holds, is kept by the kernel as the theme is (`WIN_LIST_SET`, `WIN_LIST_GET`: 530
bytes in its tables, about 110 bytes of code). The wallpaper under the desktop's window is the server's: a request is
copied twice, and the desk draws only its icons. Icons are drawn by the server with their masks, from
/usr/share/icons by name (kept: 8 slots) or from a small picture in the request. The kernel's and the server's
graphical windows went from 4 to 8 (the desk alone has two or three) and the server's windows from 8 to 16. C programs
reach libwin through user/include/win.h.

Decided 2026-12-10 (step notes): **the windowed editor's text area is the program's own C** (user/notes/view.c), not a
libui widget: libui is an assembly shared library with no variables and cannot call libtext, a static C library; a
widget would need a text of its own or a call back into the program, which a library in another segment cannot make.
Decided 2026-12-10 (step notes): **the colouring of source text is libtext's** (user/libtext/syntax.c, syntax.h), shared
by /bin/edit and /apps/bin/notes; it gives each byte a class and each editor maps classes to its colours (the same
palette indices).
Decided 2026-12-10 (step notes): **notes asks its questions in a bar of libui widgets under the text** (hidden rows of
its table), each in a loop of its own on ui_next_event, so the text stays in sight; libui keeps its one dialog
(ui_message).
Decided 2026-12-10 (step notes): **libui's UI_STATE_TAB** (ui_t.state, set by the program after ui_open): while no
widget has the focus Tab is the program's key, so an editor types tabs.
Decided 2026-12-10 (step/paint): **Paint is C** (user/bin/paint.c and user/paint/: app.h, view.c, stroke.c, canvas.c,
tools.c, file.c, paint.h), on the applications disk (/apps/bin/paint, manifest paint.app, page paint(1)); it uses libui
and libgfx only, not libgame.
Decided 2026-12-10 (step/paint): **the picture is PIC1 in memory exactly as the file keeps it** (4 bits a pixel, a 1-bit
mask). A side is a multiple of 8 up to 248 (PIC1 keeps it in a byte, so 320 x 200 cannot be a picture) and a picture has
at most 40 000 pixels (200 x 200, 248 x 161): 25 000 bytes of the program's 64 KB segment. The undo log is 16 strokes and
4 096 changed pixels (12 KB); the oldest strokes are forgotten to make room, and one stroke past 4 096 pixels cannot be
undone and empties the log. The program is 15 KB on the disk, its bss about 42 KB, its stack 3 KB.
Decided 2026-12-10 (step/paint): **a picture is masked or not.** A file is masked when its mask has a clear bit; "new"
asks. A masked picture has a 17th palette entry, transparent, which any button may draw with, and its eraser makes pixels
transparent; an unmasked picture saves a mask of all ones and its eraser paints the background colour.
Decided 2026-12-10 (step/paint): **shapes are shown as an accent outline over the canvas while the button is down** (not
in the picture, so no undo log is needed to take them back) and drawn at the release: one stroke each. The ellipse is the
one inscribed in the rectangle of the press and release pixels: a pixel is in it when its centre is (an integer square
root a row, no multiplication past 2^32); its outline is the inside pixels with a 4-neighbour outside.
Decided 2026-12-10 (step/paint): **flood fill is a scan-line fill with a list of 600 seeds** (1.2 KB, no recursion); a
region so tangled that the list fills is painted as far as it went and the status line says so.
Decided 2026-12-10 (step/paint): **screen drawing touches only the pixels cv_put marked changed**, a run of equal pixels
a fill. The canvas shows the part of the picture that fits at the zoom (1, 2, 4, 8), scrolled by the arrows (the
keyboard's pixel) or the middle button, with thin bars at its right and lower edges.
Decided 2026-12-10 (step/paint): **room:** the system floppy is untouched (Paint and its page are on the applications
disk, which has 1.3 MB free) and build/perdia_tests.img too: the test boots the login disk (hard disk image) and the
apps disk.
Decided 2026-12-10 (step/wm-split, 0.65.0): **/bin/wm is a program of two segments** (docs/EXECUTABLE.md, "Two
segments"). The executable format gained a flag, PEX_FLAG_SPLIT: the header, the import table and the code are the code
segment, the constants, data, bss and stack a data segment from offset 0, each up to 64 KB; the same selectors (07h,
0Fh), the code first in the process's block. It is a general mechanism (the game's "programs of several segments" may
build on it) and small in the kernel: about 170 bytes of code and a word per process (proc_t.text). Moving the server's
variables into its FBIOMEM block was refused: every access would need a segment override or a segment register loaded
and put back, through the whole server, where the split costs nothing at run time (CS and DS are loaded as before; the
import stubs call through CS, one byte more each). A program of two segments has no signal handlers for now (a
handler's frame runs on the stack through the code selector; TECH_DEBT.md TD-504). The server went from 50.9 KB in one
segment to 26 KB of code and 24 KB of data and stack: about 38 KB and 40 KB free. user/wm/term.inc, at the 800-line
limit, was split first: the windows' processes (their ends, holds and titles) are user/wm/term_procs.inc.

Decided 2026-12-10: **how the login screen is built** (step/login). /bin/login (user/bin/login.asm, user/login/) is a
program of its own, which the kernel starts where it started /bin/wm (kernel/fs/fb.inc, fb_start_server): it owns
/dev/fb0, draws the card of the desktop's dark look (perdia night's palette: a dot grid, a flat card with a line
border, rounded corners and a shadow, the accent for the chosen session and "Log in", a bright ring for the focus),
and on a right password BECOMES /bin/wm by execve ("wm -s tiling|desktop [FILE]"), keeping /dev/fb0 open, so the
pid stays the kernel's child and the console is never drawn between the two; the owner's second open of /dev/fb0
while its screen is shown sends FB_EV_ACQUIRE. A separate program was chosen over code in /bin/wm (whose segment was
full) and over a resident dispatcher that forks the session (a process and its memory kept for nothing, and every pid
moved by one). LOG OFF: /bin/wm's "exit" dispatcher (Alt+Shift+E) ends it with status 0, and the kernel then starts
/bin/login again (fb_step); any other end leaves the console, so a broken session cannot loop. The console's "wm"
(ioctl VT_WMSTART) starts /bin/wm with no login, as startx is run from a logged-in console; the tests that start the
server with Alt+F7 press Enter at the login (LOGIN_ENTER). /etc/passwd has five fields, UNIX's seven less the uid and
gid (name:password:comment:home:session); a password is kept as "$f$ssss$hhhhhhhh", FNV-1a (32 bits) of a 16-bit
salt's hex digits and the password: two MULs a character on a 286, and no claim of security (perdiaOS has no
permissions). /bin/passwd writes it, so it needs a root it may write: the floppy's FAT is read-only, the hard disk's
pfs is not (the tests of passwords boot a disk made from the floppy: tests/hdboot_test.py's "disk"). The login screen
writes nothing on the console (its prompt waits there). The kernel keeps 13 185 bytes free after its part.

Decided 2026-12-10: **a program asks for the theme's colours** (docs/WINDOWS.md): `ioctl WIN_THEME_SET` by the server
and `WIN_THEME_GET` by a window's program (libwin's `win_theme`, ordinal 6); the kernel keeps the 48 bytes
(kernel/fs/win_theme.inc, about 100 bytes of the kernel). A file in /tmp was tried and refused: the first file made in
/tmp takes a 64 KB memory slot, which a 1 MB machine cannot spare.
Decided 2026-12-10: **user/libm's decimal text stays as it is, not correctly rounded** (was TD-243; "Not goals" below).
fp_format and fp_parse scale by powers of ten worked out in the FPU's 64 bits; exact conversion (tables of powers
with their errors, or big-number arithmetic) costs more code than twelve digits shown from nineteen kept need. libm
has fp_atan from FPATAN (the 8087's range, 0 <= y < x, kept by reducing the argument), fp_asin and fp_acos built
on it, and 0^0 = 1. /bin/mandel counts an escape the same way in fixed point and on the FPU (a fixed-point overflow
is the escape of the next step), so the two pictures agree; poll and times are libc's (ordinals 51 and 52).

Decided 2026-12-10: **open files are counted, for the whole system** (TD-081 paid; docs/PROCESSES.md, "Open files").
One table of OFILE_MAX (44) open files in the kernel's data, each process's descriptors pointers into it; fork, dup
and dup2 share, the last close runs the device's close hook. So a serial line, a pseudo-terminal's master, a window
and a socket belong to their open file, not to a pid (TD-150, TD-176, TD-178 and TD-220 in part). pipe gives 8 pipes
of 512 bytes (in the kernel's tables); lseek takes its 32-bit offset in DX:CX, whence in SI, and gives DX:AX;
/dev/fd0 and /dev/fd1 read the disk (their end fixed at 80 cylinders); /tmp gained unlink, rename, O_APPEND and the
clock's times. The shell has "<", ">", ">>" and "|", every command of a pipeline in a child; /bin has wc, grep,
head, rm and mv. The kernel's segment gave about 3 KB for it (2 861 bytes; vfs_ctx_t shrank from 564 to 312 bytes).

Decided 2026-12-10: **execve runs one process at a time** (kernel/syscall/sys_exec.inc): its variables are global
and it sleeps on the disk; a pipeline's children start together. Simpler than giving each process its own
execve state, which would take several hundred bytes of the process area each.

Decided 2026-12-10: **the current directory's text is worked out from the directory** when chdir's walk follows no
symbolic link (TD-030 paid; kernel/fs/vfs_cwd.inc): each name is found in its parent and spelled as its entry is
("cd ETC" gives "/etc"); through a link the text stays logical, as decided 2026-12-07. fchdir (133) works the same
way. /dev/mounts lists the mounts as Linux's /proc/mounts does (TD-102 paid), and "mount" alone shows it.

Decided 2026-12-10: **the programs and libraries of user/ lose their old debts** (docs/APPLICATIONS.md, docs/LIBRARIES.md,
docs/LINK.md, docs/SOUND.md, docs/PROGRAMS.md). libgfx imports libc and libwin imports libc and libgfx (no int 80h of
their own). The launcher matches a filter against names, comments and categories, shows "..." where a name or a
comment is cut, and keeps no cache of the manifests (a start costs 1.9 s at a 286's pace). libui gains a hidden flag, a
message box (`ui_message`), the dragging of a list's scroll bar and an edge event for a list; menus, file dialogs, radio
groups and the rest are not wanted. Files shows 160 entries of names up to 63 characters, wraps a text and reads it a
window at a time, and takes arguments in a field (F2); copying, deleting, renaming and making directories wait for
kernel calls that do not exist. Settings opens with the file in use and applies a copy of it (a sourced file's settings
are read last and win, so a file that sources /etc/wm.conf could not change what /etc/wm.conf sets). rx takes a batch
into a directory, tx sends several files and both use 128-byte blocks after repeated errors. libsnd converts 16-bit and
stereo samples to 8-bit mono for older cards, and the system sounds are sampled sounds on the card with the speaker
as the fallback (/etc/sound.conf).

Decided 2026-12-10: **memory is given in blocks of the size asked for** (docs/PROCESSES.md, "Memory"; TD-080's first
part, TD-017, TD-131, TD-180). The unit is 256 bytes, not a 16-byte paragraph, so a unit's number (the physical
address >> 8) fits a word for all of a 286's 16 MB and the allocator needs no 32-bit sums; a block wastes at most
255 bytes. A memory map of records (first unit, size, owner) covers all of memory from 0: its fixed records are the
regions kernel.layout checks, the rest is given first fit with free neighbours merged. A process is one block, its
libraries' instance data then its image; the executable's header is unchanged (its sizes already said what a
program needs), so every program built before loads as it is. brk (45) grows a program's segment above its stack.
Each library is a block of its own; the library table has eight entries (a byte's mask). FBIOMEM gives the size
asked. On 1 MB the window server, seven terminal windows and their shells now fit with 194 KB to spare.

Decided 2026-12-10: **shared libraries have instance data**, as OS/2's (docs/LIBRARIES.md, "Instance data"; TD-130).
A library's .data and .bss (offsets from 0) are copied into each importing process's block before its image; library
n's copy is LDT entry 10 + n everywhere, its selector written into the library's header at load; a routine reaches
it between LIBRARY_DATA and LIBRARY_DATA_END. The shared libc so has stdout's error indicator (ordinals 53 and 54).

Decided 2026-12-10: **every test runs on 2 MB of memory** (the PS/2 had 2 MB until 2026-12-10, and 4 MB since) unless it says `--memory 1` (TD-085): a QEMU of 2 MB boots
as fast as one of 1 MB, so running all on 2 MB costs nothing, where running the proc.* tests twice would add their
time; the tests about 1 MB (shell.free, proc.memory, wm.memory_1mb) say so. Tests that compare free memory before and
after use boot_test's `--same`, so a program's size can change without breaking them.

Decided 2026-12-10: **signals with handlers, stopped processes and job control** (docs/PROCESSES.md, "Signals";
TD-021, TD-083, TD-177, TD-178, TD-111 and TD-242 paid). sigaction, sigprocmask, sigpending, sigsuspend, pause and
sigreturn with Linux's numbers and 32-bit masks; a handler runs on a frame the kernel writes on the program's stack,
which begins with the kernel's own code (it saves the registers the kernel does not hold in one place, calls the
handler and makes sigreturn): Linux's early i386 way, with no "restorer" from a C library, possible because a
program's code and data segments cover the same memory. A call a stop or an SA_RESTART handler interrupted starts
again (its INT 80h run once more). SIGSTOP, SIGTSTP, SIGTTIN and SIGTTOU stop a process (PROC_STOPPED), SIGCONT
continues it, wait4 has WUNTRACED; SIGCHLD goes to the parent. Sessions (setsid; TIOCSCTTY only for a session's
leader without a terminal), and SIGTTIN and SIGTTOU for a background process at its controlling terminal. The shell
has jobs, fg and bg, and collects its children on SIGCHLD at its prompt. The process table kept its size under 1 KB
by moving a process's name to the process area (with its 32 actions, 256 bytes).

Decided 2026-12-10: **termios is each terminal's own, and the line editor is the shell's** (TD-120, TD-004 paid;
kernel/syscall/sys_tty.inc, user/sh/edit.inc). The kernel keeps the flags and the special characters per terminal and
acts on ISIG, ICANON, ECHO, TOSTOP, ICRNL, OPOST and ONLCR, VINTR, VQUIT, VERASE, VKILL, VEOF, VSUSP, VMIN and VTIME;
its canonical mode only erases and kills, as UNIX's. The shell reads its command line in the non-canonical mode, a
byte at a time (so what is typed after Enter is the next program's), with the arrows, Home, End, Delete and a history
of eight lines. /dev/ttyS0 has VMIN, VTIME and the speed (TD-150 in part). poll says a terminal is readable when a
read would not wait (TD-230 in part). The keyboard's ring holds 128 keys, in the kernel's tables (TD-113 in part).
O_CLOEXEC (0x8000 in perdiaOS: Linux's is beyond CX's 16 bits) and fcntl (TD-301 in part). The kernel's segment gave
2 584 bytes for all of it (bss_end B049h to BA61h, on 0.61.0).

Decided 2026-12-10: **the shell's syntax grows by a hidden-character code, not a parser** (docs/PROCESSES.md, "The shell"; TD-302,
TD-196). sh_expand takes the quotes out of a line and writes each special character inside them as a code from 1 to 8, so
the splitting, redirecting and piping code, which looks for those characters, passes them by; a word is given its
characters back just before it is used. "2>", "2>>" and "2>&1", pipelines of eight commands and "<< WORD" (the text
into /tmp/h) are in the same files. The error messages of the libc (`complain`) go to descriptor 2, so "2>" has
something to take. The shell's script language is two commands, `rc [FILE]` and `ifexists FILE COMMAND`: no variables.

Decided 2026-12-10: **a file's time is shown in the zone, the inodes keep UTC** (TD-320, TD-322; docs/HARDWARE.md). ls -l,
stat and /bin/files turn a modification time with tz_local; `date -s` takes the zone's time and turns it back with
tz_unlocal (the standard offset tried first, then the daylight saving one: an hour that happens twice means the later
time, an hour that never happens the standard time's). Zones may have Julian-day rules (Jn, n). /bin/wmconf follows
`source` as the window server does (TD-321), a line at a time through lib/conf.inc, and the bar knows %I and %p.

Decided 2026-12-10: **the C runtime has a heap, errno and descriptor streams** (docs/C.md, "The heap", "System calls"; TD-360,
TD-362). malloc is the classic first-fit ring over brk; a "stream" is a descriptor (stdout is 1, stderr 2); the
kernel's `struc` blocks become packed C structures with the sizes checked at compile time; a call numbered 256 or more has
SYS_CALL16; a long argument is two words, because Open Watcom's register pair puts the low word first. A shared library
in C (TD-361) is left: it needs a new object format and calling convention.

Decided 2026-12-10: **the test libraries are on the test image only** (TD-312): libtest.so and libbad.so are in /lib of
build/perdia_libtests.img, not of the floppy a person gets.

Decided 2026-12-10 (step/minesweeper, 0.70.0): **C programs reach libgfx and libui through headers** (user/include/gfx.h,
ui.h; docs/C.md): each routine a `#pragma aux` far call through its import pointer, as libc_so.h's; a routine that sets CF
with an errno returns 0 or the errno ("sbb cx, cx", "and ax, cx": no label needed); one that gives several registers
(ui_next_event, ui_pointer) stores them into a `ui_event_t` in the pragma's own code. /dev/win's constants and records
are made from kernel/syscall/win_format.inc by tools/inc2h.py (build/include/perdia_win.h), which now also writes each
structure's `NAME_size` and turns `NAME.field` into offsetof. libwin's `win_t` is written in ui.h as `ui_win_t` until
libwin's own header comes. **What the games share is libgame**, a static C library (user/libgame/, game.h: chance by
xorshift, a board of cells, seven-segment counters, a timer from the window's timer events, the new-game face), not
libui: libui is a shared assembly library for every program, and none of this needs its widgets; a static library's
objects that import shared libraries are read by `mkpex start` with the program's (cmake/c.cmake, IMPORTING). **libui
gives every key to the program while no widget has the focus**, the arrows too (until then an arrow with no focus was
swallowed looking for a widget), so a game's board can take them. Minesweeper is /apps/bin/mines (a game: the
applications disk); the first cell opened and its neighbours are never mines when the board has room. The test
floppy had 1 KB free, so the C headers' test program is on a test copy of the applications disk
(build/perdia_apps_tests.img), and Mines uses the `app` icon (a new icon on the system floppy would not fit the test
floppy).

Decided 2026-12-10 (step/blocks, 0.70.0): **the falling-blocks game is "Stack"**, /apps/bin/stack on the applications disk
(about 1.3 MB of it free; the system floppy and the test images are untouched). Its clock is the window's timer set to
the level's fall time (ui_timer), off when paused or over. Drawing goes by a picture of the well: only the cells that
differ are drawn. The piece's turns are made at the start by turning the cells in the piece's box. libgame's
`game_counter` takes a long. Open for the desktop session: a mouse that moves the piece (the pointer is a click only),
and an icon (TD-505).

## The system disk and the applications disk (decided 2026-12-10)
Decided 2026-12-10: **the operating system is one floppy, always**: everything perdiaOS needs to work and to be useful
boots from the one disk in drive A: (the kernel, the shell and the everyday programs, the window server with its
libraries, terminal windows, the launcher, Files, Settings, the network's programs, `man` and the pages of what is on
that disk, and the installer with fsck). **Everything else goes on an applications disk** in a second drive, B: (the
games, the demos, the graphical extras, sounds beyond the system's, and their pages), and on the hard disk once
perdiaOS is installed there: the installer copies both disks. So the system disk never needs a second disk to work, and
extras never crowd it.
- The PS/2 in 86Box gets a second 3.5" drive as B: (86Box adds one to the Model 30-286's single bay).
- The applications disk is a 1.44 MB pfs volume (the kernel reads pfs on /dev/fd1 already); /etc/rc mounts it on
  /apps when a disk is in B: (`ifexists`), the shell finds programs in /apps/bin after /bin, the launcher reads the
  manifests in /apps/share/apps too, and `man` the pages in /apps/share/man.
- Which program goes where is decided by the branch that splits them, by this rule, and recorded with its sizes; a
  test keeps at least 64 KB of the system disk free, so that the next feature of the system has room.

Decided 2026-12-10 (step/disk-split): **the split, as made.** The system floppy had 36 864 bytes free; it has 321 536 (the
test refuses less than 65 536: `disk.system_room`). The applications disk (`build/perdia_apps.img`, tools/mkapps.py) is a
1.44 MB pfs volume with no MBR, 99 of its 1 440 blocks used. The kernel changed by no byte: it already reads a 1.44 MB
pfs disk in drive B: (the floppy driver learns the format from the disk) beside the 720 KB FAT system disk in A:.
- **Layout:** `/apps/bin` (programs), `/apps/share/apps` (manifests), `/apps/share/man/man1` (pages),
  `/apps/share/sounds` (perdia.tune, ding.wav), `/apps/share/fcalc` (fcalc's sample file); the source of what is not built
  is `disk-apps/`. `/apps` is an empty directory of the system floppy (`disk/apps/`). /etc/rc's line `mount -q /dev/fd1
  /apps pfs` mounts it (the shell's `mount -q` says nothing when it fails: no disk, or no pfs); it costs a second before the
  first prompt (TD-502). The installer (11e) copies the tree of the applications disk to /apps on the hard disk.
- **Finding it:** a command with no "/" is tried in /bin, then in /apps/bin, by the shell, the window server (its "exec"
  binds and the launcher's requests), the launcher (when it becomes the application) and `time` (four copies: TD-501); the
  launcher also reads /apps/share/apps when it is there; `man` and `man -k` look in /apps/share/man after /usr/share/man. The tour
  (demo, itself on the disk) runs its siblings by /apps/bin paths. `man 7 apps` tells a person.
- **Test-only things left the system disk** (CLAUDE.md): the window server's, the network's and the launcher's test files
  and the sound tests' sounds are in `disk-tests/` and `usr/share/files-tests` is made by CMake, all put on every image made for
  a test (`PERDIA_TEST_PROGRAM_ARGS`; `BOOT_TEST_DATA` boots `build/perdia_tests.img` for the tests that read them). The test
  programs that stay in /bin are the diagnostics a person runs on the machine, which their pages say, checked one by one:
  clocktest, dsptest, fptest, memtest, mousetest (tests of the machine, run by hand on the PS/2: docs/SPEED.md, docs/HARDWARE.md), and
  hello (the first example, 200 bytes; its manifest and the launcher's tests use it). /Documents (a 16 KB FAT-chain fixture) stays
  for now: too many tests read it from `build/perdia.img` (TD-500).
- **The tests' machine** has the applications disk in drive B: (`BOOT_TEST` and the harnesses of the link, sound and time zone
  tests); a test that mounts another disk there unmounts /apps first (the pfs tests), and one that wants B: empty (`disk.no_apps`,
  `pfs.no_disk`) uses `BOOT_TEST_NO_B`. tools/run-qemu.sh and tools/run-86box.sh put the disk in drive B: (`PERDIA_APPS=none`
  leaves it empty); the PS/2's cfg has `fdd_02_type = 35_2hd`.
- **Which program goes where**, by the rule (bytes of the file; KB is what it takes on the FAT floppy, 1 KB clusters;
  the page and the manifest are a cluster each, 1 KB):

| Program | Bytes | KB on FAT | Disk | Reason |
|---|---|---|---|---|
| snake | 2 296 | 3 | applications | a game |
| life | 1 652 | 2 | applications | a demo (Conway's Game of Life) |
| mandel | 2 764 | 3 | applications | a demo (the Mandelbrot set) |
| demo | 2 672 | 3 | applications | the tour: it runs the demos above |
| fetch | 1 480 | 2 | applications | a graphical extra (the logo and the system's lines) |
| calc | 1 900 | 2 | applications | a graphical extra |
| fcalc | 2 908 | 3 | applications | an extra; its sample file (199 bytes) goes with it |
| clock | 2 710 | 3 | applications | a graphical extra (the bar has a clock) |
| ding.wav, perdia.tune | 4 044, 467 | 5 | applications | sounds the system does not play (it plays startup.tune and system/*.wav) |
| btop | 2 994 | 3 | system | looks at the system, as ps and memmap do |
| play | 2 980 | 3 | system | plays /etc/rc's start-up chime and the tunes of the system |
| mixer | 1 730 | 2 | system | the volume of the system's own sound |
| cmos | 2 026 | 2 | system | the machine's configuration: needed to fix it, and by the installer |
| wmconf | 8 224 | 9 | system | checks the desktop's settings (wm.conf), which Settings and the launcher's tests rest on |
| themes (3 files) | 4 330 | 6 | system | what wm.conf's `source` and Settings read |
| Files, Settings, launch, sh, wm, man, the network programs, the everyday tools | | | system | the system works and is useful without a second disk |
| wm-tests (40 files), net-tests, launch-tests | 28 373, 347, 947 | 53, 1, 5 | test images | data of the tests |
| sounds/tests (5 wavs and 4 files), files-tests (131 files) | 28 296, 1 074 | 34, 131 | test images | data of the tests |

  The 43 KB moved to the applications disk and the 224 KB of test data left the system floppy.

## Manual pages (the plan of 2026-12-10)
Decided 2026-12-10: **everything installed on the machine has a manual page**, as UNIX has them: a person at the
machine can find out what a program does, how to call it, and what each setting in /etc changes, without the source
or docs/ (which are written for someone working on perdiaOS).
- **The pages** are plain text in the terminal's character set (code page 437), at most 80 columns and about 40 lines
  (two screens), under /usr/share/man/man1 (programs), man5 (files a person edits: /etc/wm.conf, /etc/rc,
  /etc/sound.conf, /etc/net.conf, /etc/TZ, the themes, the applications' manifests) and man7 (overviews: the desktop
  and its keys, the shell's syntax, perdiaOS itself). The sections of a page: NAME (one line, which `man -k`
  searches), SYNOPSIS, DESCRIPTION, OPTIONS, EXAMPLES, FILES, SEE ALSO; written in plain words for someone using the
  machine.
- **`/bin/man`** (in C): `man ls`, `man 5 wm.conf`, `man -k word` (the pages whose NAME line has it), shown a screen
  at a time (Space, Enter, q); the shell's `help` names its builtins and points to `man` for programs. Graphical
  applications open their page on F1 later (libui).
- **The rule** (CLAUDE.md): a program, a file in /etc, a library or a setting comes with its page in the same branch;
  `repo.manpages` fails when a program in /bin or an editable file in /etc has none, or a page is over its length.
- **Programs only for the tests** (badcalls, forktest, segv, spin, winflood and the like) move to the test images, as
  the test libraries did (0.53.0): the system's /bin holds what a person uses, and the 720 KB floppy, with about
  150 KB free, keeps its room for the pages. Diagnostics a person runs on the machine (fptest, mousetest, dsptest,
  memtest) stay, with pages.
  Decided 2026-12-10, the list (`PERDIA_TEST_PROGRAMS` in CMakeLists.txt, which tests/man_test.py reads): badcalls,
  badord, chello, cmem, fbtest, filetest, forktest, libbad, libtest, nolib, polltest, ptrtest, ptytest, segv, sigtest, spin,
  ttytest, uitest, winflood, wintest. Each is run only by tests (checked against every test and docs/PROGRAMS.md); /bin/hello
  (the first example), fptest, mousetest, dsptest, memtest, and the tools that look at the system (blkstat, memmap,
  ps, btop) stay. They are in /bin of build/perdia_tests.img, which every other image made for a test has too
  (`build/perdia.img` alone is the floppy a person gets); a test that runs one boots that image (`--image
  ${PERDIA_TESTS_IMAGE}`); tools/ps2_check.py needs the PS/2 booted from it, for /bin/segv.
- **The pages' list of files** (decided 2026-12-10, `repo.manpages`): the files of /etc that a person edits are wm.conf,
  rc, sound.conf, net.conf, motd, colours and TZ (a page each, when the disk has the file; TZ's page is there for the
  file a person makes), the files of /etc/themes (theme(5)) and the manifests of /usr/share/apps (app(5)); the data of
  the tests (/etc/net-tests, /etc/wm-tests) are not. A page has at most 44 lines of 78 columns. The shell's own
  commands (ls, cat and the others) are described in sh(1). `help NAME` of a program says "see: man NAME".

## A first-person game (the plan of 2026-12-10)
Decided 2026-12-10: perdiaOS gets **a first-person 3D game of its own**, in the genre Doom made (rooms of different
heights, a BSP tree, textured walls), as the showcase of moving graphics on a 286. It is original: its own engine,
code, name, levels and art. id Software's Doom source (GPL v2) is read to learn its techniques (the BSP tree and its
traversal, walls drawn as columns, visplanes for floors and ceilings, 16.16 fixed point and tables in place of floating
point), and the docs say which idea came from there; no code of it is copied (perdiaOS copies no code from another
system), and no WAD or other id data is used. The art is made by tools from formulas, as the sounds are
(tools/mksound.py): no picture or level is drawn by hand into a binary file.

| Stage | What | Aim on the PS/2 (a 286 at 16 MHz, about a sixth of the 386DX-33 Doom was made for) |
|---|---|---|
| 0 | **Programs of several segments**: an executable with code and data segments of their own (the PEX flags byte has room for it: docs/EXECUTABLE.md), a call that gives a program another segment of any size up to 64 KB (as OS/2 1.x's DosAllocSeg), and C's large or compact model with Open Watcom (far pointers). The 286 limits a segment to 64 KB, not a program (TD-080) | a program of several hundred KB |
| 1 | A raycaster on a grid: textured walls, flat floors and ceilings, doors, sprites, in Mode X (320 x 240 x 256) with page flipping and a smaller view than the screen | 15 to 20 frames a second |
| 2 | Sectors with their own floor and ceiling heights and light, a BSP tree made by a host tool from a text level format, a low-detail mode (pixels drawn two wide) | 8 to 15 frames a second at low detail |

The game is written in C (Open Watcom), with the column and span drawers in assembly. It waits for phase 3 above
(Mode X, page flipping, the wait for the retrace on /dev/fb0) and for stage 0.

## Not goals

Decided 2026-12-10: lists of limits with no end are not built. Each line says what is left out and why; the limits
that a user would notice and that are small stay in TECH_DEBT.md as entries.

- **Keyboard layouts other than the US one, and Scroll Lock as a pause** (was TD-032): a table a country would need
  has no end, and the terminal has no flow control to pause; Scroll Lock only switches its light.
- **MIDI files, drums, chords of more than three notes, more instruments** (was TD-194): libsnd plays system sounds and
  a short tune on the FM chip; a song player is a program of its own. Only the chip's sharing between programs stays
  an entry (TD-194).
- **The network stack's protocol limits** (was TD-221): IP fragments, TCP round-trip estimation and congestion control,
  window scaling, more sockets than the stack has, DNS caches. The stack serves a first network step in one 64 KB
  program; docs/NETWORK.md lists the limits protocol by protocol and is the record. That the stack is started by
  hand stays an entry (TD-221).
- **An FPU emulator** (was TD-240): the PS/2 has a 287XL, and an emulator of the 8087's instructions is several KB.
  On a machine without a coprocessor a program is ended at its first FPU instruction, fcalc says why it cannot run
  and mandel stays in fixed point.
- **Correctly rounded decimal text** (was TD-243): see "user/libm's decimal text" above.
- **Window rules by regular expression, initialClass, Hyprland's `move`, `pin` and `opacity`** (TD-175): nothing on 16
  colours and 640 x 480 needs them.
- **Menus, file dialogs, radio groups, text of several lines and a clipboard in libui** (TD-200): the applications
  needed none of them.
- **A wallpaper picture, a third colour or a gradient across** (was TD-212): the wallpaper is two colours dithered by
  scan line, which costs as little as a fill.
- **Sound Blaster settings other than base 220h, IRQ 5, DMA 1 and 5, and DSPs before 4.xx** (was TD-192): the machine's
  card, and QEMU's, are set so; the Pro's mixer registers, the OPL3's extra voices and stereo are not used.
