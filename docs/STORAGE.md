# The storage segment, the block cache and the hard disk (steps 11a, 11b)

Decided 2026-12-10 (PLAN.md, "Speed, memory and the hard disk", phase 1a, and step 11's plan): the kernel's disks and
disk file systems are code of a second segment of the kernel's own, the **storage segment**, and every read of a disk
goes through a **block cache** in extended memory, which the floppy fills a whole cylinder at a time. Two reasons:
the kernel's 64 KB had about 16 KB free and must keep 8 KB (docs/CONVENTIONS.md, "The kernel's 64 KB"), too little
for step 11's hard disk drivers and a writing pfs; and starting a program on the PS/2 waited on the floppy, one
sector a command, each sector waiting most of a turn of the disk (about 200 ms) to come round again.

## The segment
| File (kernel/storage/) | Holds |
|---|---|
| `calls.inc` | the macros of the calls both ways: STORAGE, STORAGE_ENTRY, KCALL, KGATE |
| `gate.inc` | the kernel's side, assembled into the kernel's segment: the segment's placing at start, the floppy's IRQ 6 handler and timer tick, the gates into the kernel |
| `storage.inc` | the section `.storage`, the entry table, the includes |
| `dma.inc` | the 8237's channels 2 (the floppy) and 3 (the XTA disk) |
| `fdc.inc`, `fdc_write.inc` | the floppy controller: a run of sectors in one READ DATA, or one WRITE DATA (11c) |
| `disk.inc` | the block devices: `disk_read_run` and `disk_write_run` (a run, by the drive's driver; a write updates every cached copy of its sectors), the track buffer, one sector read or written, the probe |
| `hd.inc` | the hard disk (11b): which controller, its geometry, runs, retries, the MBR's partitions |
| `xta.inc` | the PS/2's XTA controller: DMA channel 3, IRQ 14 |
| `ata.inc` | an AT's ATA (IDE) controller, polled: QEMU's -hda |
| `bcache.inc`, `bcache_list.inc`, `bcache_write.inc` | the block cache, its hash chains and use list; dirty buffers written back in runs (11c) |
| `fat.inc`, `fat_names.inc` | FAT12 with long names, read through the cache |
| `pfs.inc`, `pfs_cache.inc` | pfs, read through the cache, and its inode cache |
| `pfs_file.inc`, `pfs_alloc.inc`, `pfs_dir.inc`, `pfs_ops.inc`, `pfs_rename.inc`, `pfs_volume.inc` | pfs written (11c): a file's blocks, the bitmaps, directories, the calls, rename, the mount rules and sync |

**One assembly, two segments.** The segment is assembled with the kernel, from kernel/kernel.asm, as the section
`.storage` (`vstart=0`: its labels are offsets in the segment), placed in KERNEL.BIN after the kernel's bytes and the
font. Decided 2026-12-10, over a file of its own: the boot sector already loads all of KERNEL.BIN; nothing has to
find a second file before the FAT reader (which is in it) is running; and both sides share every constant,
structure and variable by name. What NASM would allow and must not happen (a near call from one segment into the
other, the kernel naming a label of the segment, the segment reading its own tables through DS) is refused by
`tests/check_asm.py` (`repo.asm_conventions`).

**Where it is.** At start, in real mode and on the boot sector's stack, `kernel_move_storage` copies the segment's
bytes from the end of KERNEL.BIN (over which .bss and the stack are about to be) to STORAGE_LOAD (30000h). Once in
protected mode and once the memory map exists (pm_main calls `mem_init`, then `storage_init`), the segment gets a
block of its own just its size, above 1 MB when there is memory there (`mem_alloc_high`, owner MEM_OWNER_STORAGE:
/bin/memmap's "storage segment"), the bytes are copied there, and SEL_STORAGE (E8h) is written over it: a readable
code segment, its limit the segment's size less one. On QEMU's 1 MB machine the block is the first of conventional
memory (20000h).

**Its data.** The segment's code runs with DS = ES = the kernel's data, as every kernel routine does
(docs/CONVENTIONS.md, "Calling convention"), so its variables stay in the kernel's .data and .bss (the floppy's
state, the FAT reader's and pfs's, the inode cache, the cache's counts: about 1.3 KB, TECH_DEBT.md TD-370) and the
VFS reads them by name (fat_entry, fat_name, an inode). Decided 2026-12-10, over a data segment of its own: every
routine moved keeps its convention unchanged, and the VFS's buffers and nodes are passed by offset as before. Only
code and constant tables are in the segment; its tables (the kinds of floppy, pfs's superblock rules, the places of
a long name's characters) are read with a CS: prefix. Its large memory is elsewhere: the track buffer in the
kernel's tables, the cache in a block of its own.

**Its size** (2026-12-10, `kernel.layout` prints both): the kernel's segment went from 15 963 bytes free to 19 411;
the storage segment was 4 668 bytes, 60 868 free of its 64 KB. kernel.layout keeps STORAGE_FREE_MIN (16 KB) of it free
for step 11b's XTA and ATA drivers (about 3 KB each) and 11c's writing of pfs (about 8 KB).
Step 11b used 1 781 bytes of the segment (the XTA and ATA drivers, the hard disk's runs and partitions, writing one
sector) and 728 of the kernel's (/dev/hda's devices, their writes and size, the banner's line). Step 11c used 4 817
bytes of the segment and 2 238 of the kernel's: the system calls and the VFS's side (kernel/fs/vfs_pfs.inc), the
write-back's tick and step, and about 1 KB of .bss (the names and nodes of the calls, pfs's variables). After both
(merged, 2026-12-10): the segment is 11 266 bytes (54 270 free: 37 886 beyond the 16 KB kept), and the kernel's
segment has 16 337 bytes free beyond its stack.
The kernel's tables went from 19 568 bytes free to 9 852 (the track buffer's 18 KB in; the FAT's copy, 4.5 KB, and
pfs's four buffers, 4 KB, out).

## Calls
The kernel calls the segment with `STORAGE name`: `call SEL_STORAGE:se_name`, a far call to the routine's entry in
the ENTRY TABLE at the segment's start, which calls the routine (an ordinary near routine) and returns with RETF.
The segment calls the kernel with `KCALL name`: `call SEL_KCODE:kgate_name`, a gate in gate.inc made the same way.
Everything else is docs/CONVENTIONS.md's convention: arguments and results in registers, every other register kept,
CF set on an error with the errno in AX, DS = ES = the kernel's data and the direction flag clear on entry and
exit; the stack is the caller's (a process's kernel stack in the process area). A far call costs a 286 about 30
clocks more than a near one.

| Entries (storage.inc) | Called by |
|---|---|
| `disk_init` | storage_init: the floppy controller, the hard disk's, then the cache |
| `disk_read_sector`, `disk_probe` | the block devices (kernel/fs/blk.inc) |
| `disk_write_sector`, `hd_partition` | /dev/hda and its partitions (kernel/fs/blk.inc) |
| `fdc_media_name` | the banner |
| `bcache_stat` | /dev/blkstat |
| `bcache_flush` | (every dirty buffer of a drive: pfs_sync uses the routine itself) |
| `fat_mount`, `fat_lookup`, `fat_read_chunk`, `fat_dir_scan`, `fat_unix_time` | the VFS (kernel/fs/vfs.inc) |
| `pfs_volume_of`, `pfs_mount`, `pfs_unmount`, `pfs_node`, `pfs_node_inode`, `pfs_lookup`, `pfs_read_chunk`, `pfs_dir_entry`, `pfs_link_target` | the VFS (kernel/fs/vfs_mount.inc, dev.inc) |
| `pfs_make`, `pfs_remove`, `pfs_link`, `pfs_rename`, `pfs_write_chunk`, `pfs_write_end`, `pfs_truncate`, `pfs_set_mode`, `pfs_set_times`, `pfs_release`, `pfs_sync` | the VFS's writing (kernel/fs/vfs_pfs.inc), the timer's write-back and reboot (gate.inc) |

The gates (gate.inc): `pit_wait`, `pit_jiffies`, `kernel_panic`, `math_div32`, `str_len`, `str_equal_nocase`,
`char_lower`, `time_from_civil`, `mem_alloc_high`, `machine_extended_kb`, `gdt_write_descriptor`, `cmos_read` (11b: the
PS/2's hard disk type), `clock_read` (11c: the times pfs stamps). The floppy's IRQ 6 handler and its timer tick, and
the hard disk's IRQ 14 handler, stay in the kernel's segment (the IDT and the tick table hold offsets in its code);
they only set and count the drivers' variables (IRQ 14's only answers the interrupt, which ends the XTA driver's
HLT). Bytes that come out of a block (fat_read_chunk's, pfs_read_chunk's, pfs_dir_entry's,
pfs_link_target's) are a FAR POINTER: the selector in AX, which the caller loads into a segment register of its own
for the copy and puts back; a hole's zeros and a fast symbolic link's target are in the kernel's tables (KTAB_SEG).

## The block cache
A BUFFER holds one BLOCK: two sectors, 1 KB, named by its drive and the LBA of its first sector. Decided
2026-12-10: 1 KB, pfs's block, so that a pfs block is one buffer and one look-up; the FAT reader's sectors are halves
of buffers (the even sector and the odd one after it), and /dev/fd0's too. A file system always asks with the same
alignment (pfs: its start + 2n; FAT and the raw devices: even LBAs), so no sector is in two buffers of one file
system. (A pfs partition at an odd LBA, as the PS/2's disk at LBA 17, has odd names: the cache does not mind.)

**Memory.** One block of the memory map (owner MEM_OWNER_CACHE, /bin/memmap's "block cache"), above 1 MB first. It
starts with the HEADERS segment (SEL_BCACHE, F0h): 256 hash chains' heads (512 bytes), then a 16-byte `bcache_t` per
buffer; the buffers follow, each 64 of them (64 KB) reached through a descriptor of their own, SEL_BCACHE_BUF (F8h)
+ 8 for each 64 KB more, buffer n at offset (n % 64) * 1024 of descriptor n / 64. The GDT has room for 16 (1 MB).

| bcache_t | |
|---|---|
| `lba` (dword), `drive` (byte) | the block's name |
| `flags` | BCACHE_VALID (it holds its block), BCACHE_DIRTY (changed, not yet written: 11c) |
| `hnext` | the next header on its hash chain |
| `older`, `newer` | the use list |
| `dev` | the blockdev_t that last read it (its geometry, for 11c's writes) |

**How many.** Chosen at boot (bcache_init): a third of the memory above 1 MB, in steps of 64 buffers, at most
BCACHE_MAX_KB (1 MB); with less than 64 KB to give (no extended memory), BCACHE_LOW_BUFFERS (32) in conventional
memory. Decided 2026-12-10: a third, so that a 2 MB machine keeps two thirds of its extended memory for programs; 1 MB
at most because a floppy holds 720 KB to 1.44 MB and the hard disk's working set (the window server, the libraries,
the common programs) is about that. Tuned by judgment, not measured (TD-374).

| Machine | Buffers | The cache's block (headers and buffers) |
|---|---|---|
| QEMU, 1 MB | 32 | 33 KB in conventional memory |
| 2 MB | 320 | 326 KB above 1 MB |
| the PS/2, 4 MB | 1024 | 1041 KB above 1 MB |

**Finding and replacing.** A HASH of the drive and the LBA ((LBA / 2) xor the LBA's high word xor the drive, low 8
bits) picks a chain; a block found moves to the newest end of the USE LIST; a miss takes the buffer nearest the
oldest end that is not dirty, off its chain. `bcache_read` hands out the block as AX:BX (a selector and an offset),
valid until the next `bcache_read` that misses: no caller keeps two blocks at once. `bcache_drop` forgets a drive's
blocks (at a probe, a mount, an unmount: the disk may be another); a disk changed while mounted is not noticed
(TD-018). No lock: the kernel switches processes only on the way back to ring 3 or when a call sleeps, and nothing
in the segment sleeps (the floppy driver waits with HLT, TD-082).

## Reading from the cache
Decided 2026-12-10 (fix/read-speed; PLAN.md has the measurements): once a file's blocks are in the cache, a read()
costs the copy to the program and little else.
- **One copy, by words.** `fat_read_chunk` gives the place of a position's bytes in the cache (to the end of their
  sector) and the VFS copies them from there to the program with `copy_to_user_es`, as pfs's `pfs_read_chunk` does
  (to the end of its block); the copies between the kernel and a program move words (REP MOVSW, then the odd byte).
  Before, the FAT reader copied each sector into the VFS's buffer first, a byte at a time, and the VFS copied it again.
- **The cluster chain** is followed from the place the last read reached (`fat_walk`, since 11a): a file read from
  start to end follows each link once.
- **A directory search** (`fat_dir_scan`, `fat_lookup`) takes the 16 entries of a sector at one look in the cache,
  lowers a name's characters in the segment itself, and compares an 8.3 name once; it starts at the file the last
  search of the same directory found (a hint for each of the last FAT_HINTS, 4, directories) and goes round to where
  it started: a file opened again, or the next one in the directory's order, is found at once.
- **A return to the program** checks for a pending signal with one test when none is pending.
Measured in QEMU at -icount shift=8 (256 ns an instruction), /bin/readtest (a test program) reading /bin/wm four times
from the cache: 194 ms before, 92 ms after; /etc/wm.conf: 56 ms and 27 ms (`storage.read_speed`).

## Whole-track reads and the DMA boundary
A miss reads a RUN (`disk_read_run`): the floppy driver reads from the block's first sector to the end of its
CYLINDER, at most `bcache_run` sectors (the track buffer's 36, or half the cache's blocks when that is smaller: 32
sectors on 1 MB), in ONE READ DATA: with the multi-track bit (C6h) when the run goes on from head 0 to head 1, its
DMA count ending the command where the run ends. A cylinder starts at an even LBA (two heads), so a run is whole
blocks. Every block of the run is kept, the one asked for last (the newest); one cached already is left as it is
(11c: it may be dirty). A run that fails is tried again as its first two sectors alone, so a bad sector further on
costs the read-ahead, not the read; a disk whose geometry is not known yet (the probe, the boot sector's BPB) is read
a sector at a time past the cache (`disk_read_direct`).

The 8237 counts only an address's low 16 bits, so a transfer must not cross a 64 KB boundary of physical memory, and
it reaches only the first 16 MB. Every DMA transfer goes through the TRACK BUFFER (`disk_track`, 36 sectors, 18 KB: a 1.44 MB
floppy's cylinder) in the kernel's tables (KTAB_SEG, 90000h on), which kernel.layout checks to lie inside the one page
90000h-9FFFFh; the cache copies each block out (about 5 ms for 18 KB on a 286 at 16 MHz, against 200 ms a turn of the
disk). Decided 2026-12-10, over reading into the buffers themselves: the buffers a run needs are wherever the use
list leaves them, not side by side, and one copy is nothing beside the disk. `dma_setup_read` still checks the
boundary and stops the kernel if a buffer ever crosses it. The XTA controller (DMA channel 3) uses the same buffer, and
the ATA driver moves its words through it with REP INSW and REP OUTSW.

## Writing (step 11c)
Decided 2026-12-10 (PLAN.md; kernel/storage/bcache_write.inc): pfs changes a block in its buffer and marks it DIRTY
(`bcache_dirty`: write-back, written later), or has it written at once (`bcache_sync`: the ordered writes of
docs/PFS.md); a block about to be written whole (one just allocated) is given a buffer without a read, zeroed
(`bcache_new`). Both apply to the block last handed out (`bcache_last`), which the caller changes before it asks for
another. A dirty buffer remembers the blockdev_t to write it through: the volume's, which lasts while it is mounted.
- **Runs**: `bcache_write_back` writes a dirty block with the dirty blocks beside it on the disk, before and after it,
  up to 18 (the track buffer), copied side by side into the track buffer and written by `disk_write_run`, which has the
  driver write a cylinder a command (the floppy: WRITE DATA, kernel/storage/fdc_write.inc). One block on a floppy
  waits for its sector to come round (up to 200 ms); a run of a cylinder costs about the same. Every buffer of the run
  is marked clean once it is written; on an error none is.
- **Room**: a miss takes the oldest buffer that is neither dirty nor busy; when every buffer is dirty, the oldest is
  written back first (with its run). The buffer for the block a miss reads is taken BEFORE the run is read into the
  track buffer (that write would use the track buffer), and is BUSY meanwhile; the run's other blocks take clean
  buffers only.
- **Flush**: `bcache_flush` writes every dirty buffer of a drive, oldest first, each with its run: for sync, fsync,
  umount, reboot and halt, and the TIMER'S WRITE-BACK: `storage_tick` (gate.inc, at every tick) counts the ticks
  since a change was made (`storage_unsynced`) and since a disk was used (`storage_idle`, reset by every command);
  with a change 5 s old and the disks idle half a second it sets `storage_sync_due`, and the kernel's step
  (kernel/syscall/tty_session.inc: at the next return to a program, or in the idle loop) has pfs write everything
  (`storage_step`). Never from the interrupt itself: a write takes interrupts and waits. Tuned, not measured (TD-460).
- **Copies**: decided 2026-12-10 when 11b and 11c met: one policy for every drive. Whoever writes (a run of dirty
  blocks, an ordered write, a write to /dev/hda or /dev/fd1 through `disk_write_sector`), `disk_write_run` puts each
  sector written into every buffer that holds it (`disk_cache_update`): the volume's block and the raw device's block
  start at different LBAs on an odd partition (LBA 17 on the PS/2), so one sector may be in two buffers.
- **Drop**: `bcache_drop` forgets a drive's buffers, dirty ones too. Only a floppy's are dropped (at a probe, a mount,
  an unmount: it may be another disk), and pfs writes its drive whole before it lets go (pfs_unmount), so only a write
  that failed is lost; a hard disk's blocks are kept (it cannot change, and a second partition's volume may have dirty
  blocks there).
- /dev/blkstat's writes and sectors written count the commands and sectors `disk_write_run` gave the drives.

## The counts
`/dev/blkstat` (kernel/fs/dev.inc: unit 3 of /dev/procs' kind of node, minor 246) gives one `blkstat_t`
(kernel/syscall/calls.inc): hits, misses, reads issued to the drives (a run is one), sectors read, writes and sectors
written (11c), and the buffers: how many, how many hold a block, how many are dirty, their size. `/bin/blkstat`
(user/bin/blkstat.c) prints them; `tools/ps2_check.py`'s `cache` row reads /bin/wm twice on the machine and gives
the two times and the first read's counts.

Measured in QEMU (2 MB, 2026-12-10): at the first prompt the system has made 9 reads of 83 sectors; /bin/wm (31 673
bytes) read cold takes 6 reads of 82 sectors (one READ DATA a sector would have been 62 commands), read again 0
reads and 393 hits; the whole 720 KB disk (`sum /dev/fd0`) 85 reads of 1 493 sectors, 17.6 a read. QEMU's floppy
has no turning disk, so its times say nothing: the PS/2 is the measure (TD-375).

## The hard disk (step 11b)
Decided 2026-12-10 (PLAN.md, step 11's plan): the hard disk's two drivers are code of this segment, behind the block
devices' calls, so the cache, pfs and the VFS do not know which controller the machine has (kernel/storage/hd.inc):
- **The XTA driver** (xta.inc) for the PS/2 Model 30-286's controller on its board: a command block of 6 bytes, the
  sectors by DMA (channel 3) through the track buffer, the end seen in the controller's status with HLT between looks
  (IRQ 14 ends the HLT); the geometry from the drive's IBM type (the controller's sense block, else the CMOS's byte
  11h) and IBM's table of types. QEMU has none: it runs on the PS/2 only (TECH_DEBT.md TD-452).
- **The ATA driver** (ata.inc) for QEMU's -hda (the AT's first channel, the master): IDENTIFY, READ SECTORS and WRITE
  SECTORS by LBA28 (CHS when the drive has no LBA), polled with the drive's interrupt off. The short check's hard disk.
- **Which one:** at start the ATA ports are tried first, then the XTA ones (an empty bus reads FFh). The disk is drive
  80h; `hd_dev` is its lasting blockdev_t, which every buffer read from it names (bcache_t.dev), and `hd_sectors` its
  size. The banner prints what the controller gave ("hda: XTA, IBM type 9 (CMOS 9), 900 x 15 x 17, 112 MB").
- **Runs:** a miss reads from its block to the end of the TRACK, rounded up to an even count (a run of whole blocks:
  17 sectors a track is odd, so a run may take the next track's first sector), at most `bcache_run` and at most to
  the disk's end, in one command: both controllers step from head to head and cylinder to cylinder themselves. A
  partition at an odd LBA (the PS/2's at 17) has blocks across tracks: they are read as any others. A failed command
  is tried three times with a reset between, a read tried again cut to its first block. `disk_write_run` writes
  (`hd_write_run`, within the disk); a floppy is still EROFS.
- **One sector written** (`disk_write_sector`, an entry): to the disk at once (write-through), and into every buffer
  that holds it: the block starting at it and the block starting at the sector before it (a raw device's blocks start
  at even LBAs, pfs's at its partition's start + 2n: either may hold the sector). So /dev/hda and a volume on it never
  see two versions of a sector. Counted as a write in /dev/blkstat.
- **Partitions** (`hd_partition`, an entry): partition 0 is the whole disk, 1-4 the MBR's entries, read from sector 0
  through the cache each time (so a table fdisk has just written through /dev/hda is the one used). No 55h AAh, an
  empty entry, or a start past the disk's end is ENXIO; an entry running past the end is cut at it. `pfs_mount` takes
  the partition (AH) and starts the volume there; a volume whose superblock claims more blocks than its partition
  holds is refused (EINVAL).
- **/dev/hda and /dev/hda1-/dev/hda4** (kernel/fs/blk.inc): block devices of the kind NODE_HD (Linux's numbers, block
  major 3, minors 0-4), read and written from the position a sector at a time through the cache (a sector written in
  part is read first), with a size: lseek's SEEK_END (`/bin/blockdev --getsz`). At the end a read gives 0 and a write
  ENOSPC. `mount /dev/hda1 /mnt pfs` mounts a volume there (read-only until 11c); two partitions of the disk may be
  mounted at once, not the whole disk beside one of them (EBUSY).
- **The XTA driver cannot be tested in QEMU.** Its protocol follows 86Box's emulation (src/disk/hdc_xta_ps1.c) and
  IBM's PS/1 and PS/2 references as that file gives them; on the PS/2 the banner's line and tools/ps2_check.py's hda
  row (the first and last sectors' checksums against the host's image, the size) check it.

## What comes next
- **11c, pfs written:** done (2026-12-10): "Writing" above; docs/PFS.md, "Writing".
- **The system read in the background** after start (PLAN.md's phase 1a: /lib and /bin/wm into the cache), not done
  in 11a (TD-371).

## Tests
`hd.read`, `hd.mount`, `hd.write`, `hd.errors`, `hd.none` (tests/hd_test.py; 11b: an image with pfs on /dev/hda1 and a
pattern on /dev/hda2, on QEMU's ATA channel with the PS/2's geometry: the MBR's checksum and the sizes; a volume
mounted on an odd LBA and a file of 40 blocks read; partition 2 written in part, whole and past its end, the host
reading the image back; ENXIO for an empty partition and for no disk; checked by breaking the cache's copy of a
written sector and the partition's start), `storage.counts` (a program read twice reads the disk only the first time), `storage.read_speed` (a file read
from the cache within a bound in instructions the old read path does not meet, and directory searches that go round), `storage.track` (the whole disk read
through the cache has the image's checksum, /bin/sum against the host's, in about one read a cylinder: checked by
breaking it, with runs of 2 sectors it took 729 reads), `storage.size_1mb`, `_2mb`, `_4mb` (the cache's size and
the memory map's two blocks), `pfs.cache` (on 1 MB: blocks let go and read again), `mem.map`; the writing's, since 11c:
`pfs.write_sizes` and `pfs.write_sizes_1mb` (files of every size class written through the cache and the floppy
driver, read back on the host; on 1 MB the cache's 32 buffers fill with dirty blocks and write back to make room),
`pfs.write_order`, `pfs.write_crash`, `pfs.write_timer` (the write-back without sync), `pfs.write_reboot`,
`pfs.write_unclean` and
`pfs.write_errors` (tests/pfs_write_test.py, CMakeLists.txt); `kernel.layout` (the
segment's budget), `repo.asm_conventions` (the calls between the segments; checked by breaking each rule).
