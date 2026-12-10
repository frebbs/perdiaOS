# Measuring speed on the PS/2

Phase 0 of PLAN.md's "Speed, memory and the hard disk" (decided 2026-12-10): the system is measured on the PS/2 Model
30-286 in 86Box before anything is made faster, so that the phases after it are ordered by numbers, not guesses.
QEMU's `-icount` counts instructions, and the gains it showed (0.41.0) were not seen on the PS/2, where video memory
and the floppy cost what instructions do not (PLAN.md, 2026-12-07). So every number here is taken **by the machine
itself**, on its own timer, and only read by the host over the serial link (docs/LINK.md).

## The fine clock
A jiffy (10 ms) is too coarse to time a key's way to the screen. The timer chip's counter 0, which makes the jiffies,
counts down at 1 193 182 Hz (838 ns a count); latched and read, it says how far the jiffy under way has gone.
`clock_gettime(CLOCK_MONOTONIC, &ts)` (Linux's call 265, `struct timespec`; kernel/syscall/sys_clock.inc) gives the
jiffies and that count together as seconds and nanoseconds since the start (kernel/drivers/pit.inc, "THE FINE
CLOCK"):
- **Mode 2.** Decided 2026-12-10: counter 0 runs in mode 2 (the rate generator), as Linux has it, not the BIOS's mode
  3: in mode 3 the count runs down by 2 twice in each period and a count read back cannot tell which half it is in.
  The interrupt rate is the same.
- **The wrap.** When the counter has started its next period while interrupts are off, IRQ 0 waits in the interrupt
  controller's request register (IRR) and the jiffy is not yet counted: a count near the divisor with IRQ 0 waiting
  adds that jiffy. The answer is never less than the last one (an interrupt held off for more than a jiffy).
- **Its precision.** A count is 838.095 ns and is taken as 838 (the last count of a jiffy is 1.1 us short); the time
  moves by 838 ns steps.
- **Its cost** is a system call: 8.1 us a call in QEMU (`clocktest` prints it; the PS/2's is in the table below).
  Each measured span costs two.

The C library has `clock_gettime` (ordinal 55; `user/include/sys.h` for C). `lib/usec.inc` turns a reading into
microseconds modulo 2^32 (an interval may be up to 71 minutes) and prints them as milliseconds. **/bin/clocktest**
checks the clock (ctest `clock.fine`): another clock refused, 3000 readings that never go back and move within a
jiffy, the rate from one jiffy's start to another's a second later against the jiffies. **/bin/time COMMAND** runs a
command and prints `real 12.345 ms`, from just before the fork to the end of the wait (ctest `clock.time`).

## The measuring window server
`/bin/wm` assembled with `-DPERDIA_PROFILE` (user/wm/prof.inc) counts where its time goes; it is on the measuring
floppy, **build/perdia_prof.img**, with /bin/wmstat. The normal server is built from the same sources with every hook
empty: it is the same file, byte for byte, as without them. For each KIND of work the server counts how many, the
total and longest time (the fine clock), and the bytes of video memory written and read meanwhile:

| Kind | From | To |
|---|---|---|
| key | a key's arrival (the keyboard, or typed by the server for a test) | the end of the first flush that draws, or a graphical window's drawing: the key is seen |
| bind | a bind's action starts | it ends, its drawing and animation included |
| pointer | a pass's reading of the mouse | all that followed from it |
| flush | a terminal's flush starts (cells drawn and rows scrolled are counted too) | it ends |
| open | a window opened for a command (a bind, the launcher, `wmstat -e`) | its program's first output drawn, or its graphical window made: it can be used |
| gopen | a graphical window's creation request | the window drawn |
| move | a floating window moved, or two tiles swapped | drawn |
| close | `wm_close` | the windows round it drawn |
| anim | one drawing of an animation's outlines (a frame draws them twice), or one push of a slide | |
| bar, wall | the bar drawn, the wallpaper painted | |
| gdraw | a graphical window's drawing requests | |
| pass | a pass of the server's loop | its sleep in poll |

The **video bytes** are counted where the drawing routines touch video memory, from their arguments: a character
cell is 16 bytes written (32 for a two-pass attribute), a fill one byte a scan line's byte, a copy through the latches
a byte read and one written; a byte read to load the latches before a masked write is a read. Bytes written to the
VGA's registers are not counted, nor the kernel's console (TD-381), nor the one-time speed probe at the server's start.

**/bin/wmstat** asks the server (a configuration request whose text starts with "@", which works from tty1, where the
serial link types; the counters come back in /tmp/wmprof):

| Command | What |
|---|---|
| `wmstat` | the table: a line a kind (count, total, mean and longest ms, video bytes written and read), then the totals |
| `wmstat -w KIND N` | the table once N of that kind have been done (asked each half second, at most 120 s) |
| `wmstat -r` | every counter to 0 |
| `wmstat -k A M ...` | keys for the server to type, one at a time, each after the last one is seen and 200 ms: A = key code x 256 + character, M = 1 Shift, 2 Ctrl, 4 Alt |
| `wmstat -e COMMAND` | a window for a command, as an exec bind (`wmstat -e [float] calc`) |
| `wmstat -c SECONDS` | the CPU's use over that time, from /dev/procs's ticks: each process that ran, and the idle time |

## tools/ps2_check.py --speed
One run measures everything and prints one table (`--save FILE` writes it as CSV, to set runs before and after a
phase side by side). The workloads (tools/ps2_speed.py):
- **start, read** (the console, before the window server): `time true` twice, `time wmconf -e` (a program that reads
  a file), `time wc /bin/wm` (35 KB read through), each with the disk's reads and sectors and the block cache's hits
  it caused (`/bin/blkstat` before and after: docs/STORAGE.md).
- **the window server**: its first terminal (exec to prompt); typing "echo hello" and Enter (a key to the screen);
  Alt+Enter, Alt+Shift+Left, Alt+R, Esc, Alt+2 and Alt+1, Alt+Q (a terminal, a swap, the launcher opened and closed,
  two slides, a close); a 16 KB file listed in a new window (its flushes).
- **idle**: the server alone, then snake, mandel, btop, clock, launch and calc each opened and left for 5 seconds:
  the CPU's share of the program, of the server, and the idle time's. A program that spins instead of sleeping takes
  close to all of it whatever the machine (`spin` shows 100 %); one that sleeps takes what its drawing costs.
  calc's row also gives "calc opened": exec to window, three libraries loaded.

The columns: `ms` (a mean where there are several), `max ms`, `n`, `video W` and `video R` (bytes), `cpu prog %`,
`wm %`, `idle %`, and a detail. ctest's `link.speed` runs it on QEMU and checks the table's form, not its numbers.

```sh
cmake --build build                                          # build/perdia_prof.img
tools/run-86box.sh --link ibmps2_m30_286 build/perdia_prof.img   # the PS/2, COM1 on build/86box-com1
tools/ps2_check.py --speed --save build/speed-ps2.csv            # a few minutes; --settle 10 is the PS/2's default
PERDIA_IMAGE=build/perdia_prof.img tools/run-qemu.sh --link     # or QEMU
tools/ps2_check.py --speed
```
86Box's speed figure (its status bar's percentage) is read by eye during the run: below 100 % the host is part of
what is measured.

## QEMU's numbers (0.53.1 with step 11a's block cache, 2026-12-10)
**These are not the PS/2's**: QEMU runs the CPU far faster than a 286 and its VGA costs nothing; they show the
measurements work, and what does not depend on speed (the counts, the bytes).

| Workload | ms | max ms | n | video W | video R | CPU (program, wm, idle %) |
|---|---|---|---|---|---|---|
| start: true (first) | 19.898 | - | 1 | - | - | - |
| start: true (again) | 1.538 | - | 1 | - | - | - |
| start: wmconf -e | 575.238 | - | 1 | - | - | - |
| read: wc /bin/wm (35 KB) | 98.431 | - | 1 | - | - | - |
| wm: first terminal | 20.175 | 20.175 | 1 | 73866 | 35486 | - |
| typing: a key to the screen | 2.038 | 20.075 | 11 | 318 | 46 | - |
| Alt+Enter: a terminal | 93.61 | 93.61 | 1 | 88622 | 36542 | - |
| Alt+Shift+Left: tiles swapped | 85.018 | 85.018 | 1 | 83924 | 49780 | - |
| Alt+R: the launcher | 599.882 | 599.882 | 1 | 44120 | 17020 | - |
| Esc: the launcher closed | 85.828 | 85.828 | 1 | 27224 | 25100 | - |
| Alt+2, Alt+1: workspace slides | 98.492 | 102.77 | 2 | 739460 | 601592 | - |
| (their animation steps) | 2.439 | 2.647 | 18 | 662400 | 596160 | - |
| Alt+Q: a terminal closed | 89.948 | 89.948 | 1 | 70036 | 34860 | - |
| cat 16 KB: flushes | 0.121 | 0.121 | 1 | 980 | 4 | - |
| idle: the window server alone | - | - | - | - | - | -, 0.0, 100.0 |
| idle: snake | - | - | - | - | - | 0.0, 0.0, 100.0 |
| idle: mandel | - | - | - | - | - | 0.0, 0.0, 100.0 |
| idle: btop | - | - | - | - | - | 0.0, 0.0, 100.0 |
| idle: clock | - | - | - | - | - | 0.0, 0.0, 100.0 |
| idle: launch | - | - | - | - | - | 0.0, 0.0, 100.0 |
| idle: calc | - | - | - | - | - | 0.0, 0.0, 100.0 |
| calc opened (libui) | 86.657 | 86.657 | 1 | 39652 | 19268 | - |

What QEMU already shows:
- **No program spins.** With nothing to do, every program and the window server take 0 % of the CPU (5 s, 500
  ticks); a spinning one would take nearly all of it on any machine. The PS/2's 100 % while windows and games draw is
  their drawing, not a busy wait.
- **The block cache works:** `true` started a second time reads no sector (1.5 ms against 20 ms the first time; before
  step 11a both took 80 ms). The launcher still takes 0.6 s (1.2 s before 11a) and `wmconf -e` 0.58 s with few disk
  reads: their time is no longer the floppy, which the PS/2's run must confirm.
- **Two slides move 1.3 MB of video memory** (0.74 MB written, 0.60 MB read), a swap of two tiles 134 KB, a close
  105 KB, a key's echo about 30 bytes: on the PS/2 the bytes are the cost to set beside the times.

## The PS/2's numbers
To be filled from `tools/ps2_check.py --speed --save build/speed-ps2.csv` on the PS/2 in 86Box, with 86Box's speed
figure, before phase 1a starts; and again after each phase.

| Workload | ms | max ms | n | video W | video R | CPU (program, wm, idle %) |
|---|---|---|---|---|---|---|
| (not yet run) | | | | | | |

clocktest's cost of a call on the PS/2: (not yet run).

## The hard disk against the floppy (0.63.1, 2026-12-10)
Measured 2026-12-10 on perdiaOS 0.63.1, the PS/2 Model 30-286 in 86Box (4 MB, XTA disk IBM type 9, 112 MB): the same
measuring system (build/perdia_prof.img, which carries the installer too) started from the floppy, and then installed
on the hard disk with `install -y` and started from it, with drive A: empty (`tools/run-86box.sh MACHINE none`).
Both runs are `tools/ps2_check.py --speed --save`.

| Workload | Floppy ms | Hard disk ms | Times faster |
|---|---|---|---|
| start: `true` (first) | 13.7 | 20.8 | (both mostly from the cache) |
| start: `wmconf -e` (a program that reads a file) | 2 396.5 | 295.6 | 8.1 |
| read: `wc /bin/wm` (35 KB) | 3 114.3 | 295.3 | 10.5 |
| wm: first terminal | 230.1 | 226.0 | - |
| Alt+Enter: a terminal | 221.9 | 220.4 | - |
| Alt+R: the launcher | 3 955.6 | 469.0 | 8.4 |
| calc opened (libui, three libraries) | 200.0 | 187.8 | - |
| typing: a key to the screen | 7.2 | 8.2 | - |

- **Reading:** everything that reads the disk is 8 to 10 times faster; drawing and the window server's own work are
  unchanged (they are bound by the CPU and the VGA). The next speed work is in the window server; TD-371 (reading the
  system into the block cache in the background) would bring Alt+R further down on both disks.
- **The install** took 47 s for 188 files, 26 directories and 378 KB, mkfs's sector-at-a-time zeroing included.
- **The start from the hard disk works:** the IBM BIOS starts the MBR with A: empty and the kernel mounts /dev/hda1
  as /. `fsck /dev/hda1` after the machine was closed while running said "not cleanly unmounted (checking
  everything) ... clean, 215/14352 inodes, 1458/114741 blocks", and that root was mounted read-only, as designed.
- **Not yet measured on the PS/2:** /apps from drive B:, a start with B: empty (TD-502).

The numbers are in [speed/ps2-0.63-floppy.csv](speed/ps2-0.63-floppy.csv) and
[speed/ps2-0.63-hd.csv](speed/ps2-0.63-hd.csv). The clip
[media/perdiaos-ps2-hd-vs-floppy.webp](media/perdiaos-ps2-hd-vs-floppy.webp) is a real-time recording of the two runs
side by side (floppy left, hard disk right, Alt+R pressed at the same moment on both, a counter of milliseconds since
Alt+R on each side, stopping at the measured time).
