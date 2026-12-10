<!-- README.md: laid out to PerDia Engine's docs/README_STANDARD.md, in its variant for a system rather than a game
     (Boot it instead of Download and play, Keys instead of Controls, The system and The programs instead of The game).
     Every picture and clip is made from docs/media/shots.cfg by tools/capture_media.py, from QEMU, unless its
     caption says it was taken on the PS/2 in 86Box. -->

<h1 align="center">P E R D I A &nbsp; O S</h1>

<p align="center"><b>An operating system for the 286, written from nothing.</b><br>A UNIX-style system with a tiling desktop, for an IBM PS/2 of 1988, in NASM assembly.</p>

<p align="center">
  <img src="docs/media/perdiaos-tour.webp" alt="The tour's last scene: its narration on the left, btop listing the processes top right, the Game of Life and the Mandelbrot set below it, then the Mandelbrot window closing when its time is up" width="800"><br>
  <sub><b>The tour, scene 5:</b> btop, life and mandel share the CPU; btop lists each one's share, and each window closes when its program ends.</sub>
</p>

<p align="center"><sub>NASM &middot; 286 protected mode &middot; VGA 640 &times; 480, 16 colours &middot; a 287, a mouse, a Sound Blaster 16, an NE2000 &middot; one 720 KB floppy &middot; QEMU and 86Box (IBM PS/2 Model 30-286) &middot; no code from outside, programs in assembly and C</sub></p>

---

perdiaOS is a small operating system for a VGA PC of the 286 era, written from the first byte of the boot sector to
learn how a PC starts and how an operating system is built. It boots from one 720 KB floppy into a terminal drawn in
graphics, switches the 286 into protected mode, and runs programs as processes, each in its own memory, sharing the
CPU on the timer. A UNIX-style shell runs them; a tiling window manager in the manner of Hyprland gives each a
window, tiled or floating, driven from the keyboard or with the mouse; programs draw through requests to the window
manager and share their code in libraries, as OS/2 did on the same chip. It plays sound through a Sound Blaster 16,
computes on a 287 when the machine has one, and reaches a network through an NE2000 card, with its TCP/IP stack a
program of its own. Everything is our own: the boot sector, the drivers, the file systems, the font, the scheduler,
the desktop, the widgets and the programs. Ideas are taken from UNIX, DOS, Windows and Linux where they help; no
code is.

It is written to be read. Every file opens with a block saying what it is for, and the comments say what the BIOS
left in each register, what a segment holds and why an address is where it is. The whole system, kernel and
programs, is smaller than one photograph: the kernel is about 53 KB, the window server about 40 KB, the calculator 1.9 KB.

## ▸ Boot it

There are no releases yet: the floppy image is built from source (below) as `build/perdia.img`, one image for every
machine. Then:

```sh
tools/run-qemu.sh                    # QEMU: boots in about a second; --net adds the network card
tools/run-86box.sh ibmps2_m30_286    # the IBM PS/2 Model 30-286 in 86Box, with its own BIOS
tools/run-86box.sh ibmps2_m30_286 none   # the same, drive A: empty: starts from the hard disk
```

**The machine it is for:** an IBM PS/2 Model 30-286 (a 286, set to 16 MHz in its 86Box machine, 4 MB, VGA on the
motherboard; a 287, a PS/2 mouse, a Sound Blaster 16 and an NE2000 are in its 86Box machine, and the system runs
without any of them), run in [86Box](https://86box.net) with the machine's original BIOS. The BIOS is copyrighted and is not in this repository:
`tools/run-86box.sh` finds the 86Box ROM set through `PERDIA_ROMS` (by default a folder `PerDia_PC_ROMs` beside this
one). In 86Box the BIOS stops once at power-on with error 1101 (86Box's serial port fails IBM's loopback test): press
**F1** to go on. Any PC with a 286 or later, 1 MB of memory and VGA should boot it; QEMU (`qemu-system-i386`) runs it
too, much faster than the real machine.

## ▸ Keys

**Two sessions** at the login screen: tiling (Hyprland-like) and desktop (overlapping windows, a taskbar). The desktop
session has its taskbar, launcher menu and icons (/bin/desk); a picture waits until it has run on the PS/2 in 86Box.

**Keys:** perdiaOS starts in a terminal; Alt+F7 shows the login screen (a user, a password and a session, tiling or
desktop), and logging in starts the window manager; `wm` in the terminal starts it with no
login, and Alt+Shift+E logs off. On the desktop the mod key is
**Alt** (the PS/2's keyboard has no Windows key): Alt+Enter opens a terminal, Alt+R the launcher, Alt+Q closes a
window, and the bindings are Hyprland's, read from `/etc/wm.conf`. Everything can be done from the keyboard; a mouse,
when there is one, adds a pointer.

| Action | Keys |
|---|---|
| The login screen and the desktop / the console | Alt+F7 (or `wm`, with no login) / Alt+F1; Ctrl+Alt+Fn and Alt+Shift+Fn too |
| A new terminal | Alt+Enter |
| The launcher: type to filter, Enter to run | Alt+R |
| Close the focused window | Alt+Q (a program has two seconds to end before it is killed) |
| Fill the screen with a window, and back | Alt+F |
| Move the focus / swap windows | Alt+arrows / Alt+Shift+arrows |
| Float the focused window over the tiles, and back / centre it | Alt+V / Alt+C |
| Move / resize a floating window | Alt+Ctrl+arrows / Alt+Ctrl+Shift+arrows |
| Focus the next window, floating ones too | Alt+N |
| Show workspace n / move the window there | Alt+1..9 / Alt+Shift+1..9 |
| Stop a program in a terminal | Ctrl+C |
| **The mouse:** focus a window; press a button, pick a line | click |
| Move / resize / close a floating window | drag its title bar / drag its bottom-right corner / click its close mark |
| The same from anywhere on the window | Alt + left button / Alt + right button |
| Show a workspace | click its number in the bar, or turn the wheel over the bar |

Every binding, gap, colour and rule is a line of `/etc/wm.conf`, written as Hyprland's `hyprland.conf` is
([docs/CONFIG.md](docs/CONFIG.md)). The programs' own keys are in [docs/PROGRAMS.md](docs/PROGRAMS.md).

## ▸ The system

### The desktop

<table>
  <tr>
    <td width="50%"><img src="docs/media/perdiaos-launcher.png" alt="The launcher floating in the middle of the screen over a terminal: a search field, then the installed applications, each with a coloured dot and a line about it, Calculator marked by a cyan pill"><br><sub><b>The launcher</b> (Alt+R), a floating window: the applications' manifests in /usr/share/apps, filtered as one types.</sub></td>
    <td width="50%"><img src="docs/media/perdiaos-terminals.png" alt="Three terminals tiled on a dithered wallpaper under a bar of pills: date in the left one, free top right, uname and ps bottom right in the focused one, which has a cyan border"><br><sub><b>Terminals,</b> each a shell of its own: each new window splits the focused one.</sub></td>
  </tr>
</table>

The desktop is a **dynamic tiling window manager** modelled on Hyprland: each new window splits the focused one, the
focused window has a cyan border, the corners are rounded, and windows can be sent to a workspace by rules, as
Hyprland's are. The **bar** is a row of pills on a dithered wallpaper: the nine workspaces, the focused window's
title, and modules for the CPU's use, the memory used, the date and the time (the network and the volume too, when
asked for). A window may **float** over the tiles, with a title bar and a shadow: the launcher does, and an
application whose manifest asks to. Windows open, close and move with **animations** a 286 can afford: outlines
drawn in XOR, for a time set by the clock and not by a count of frames. It is a program,
`/bin/wm`, the window server, which owns the screen through `/dev/fb0` as an X server does. A terminal window is a
terminal emulator in it, running its own shell on a pseudo-terminal (`/dev/tty2` to `/dev/tty8`). A **graphical**
window belongs to a program, which draws in it through `/dev/win` with requests (rectangles, lines, ellipses, text)
and reads its events (keys, exposes, resizes, timers, close), as an X11 client does: a 640 x 480 window in 16 colours
would be 150 KB, too much to give each program a picture of its own ([docs/WINDOWS.md](docs/WINDOWS.md), [docs/GUI.md](docs/GUI.md)).

<table>
  <tr>
    <td width="50%"><img src="docs/media/perdiaos-apps.png" alt="Files tiled on the right, listing the root directory with sizes and dates; the Calculator floating over the shell on the left, with a cyan title bar, showing 46"><br><sub><b>Files and Calculator:</b> Files is a tile; Calculator floats, as its manifest asks, and was moved aside with Alt+Ctrl+Left.</sub></td>
    <td width="50%"><img src="docs/media/perdiaos-settings.png" alt="Settings floating over the tiles: the system, the CPU, a meter of the memory used, the uptime, then toggles for gaps, rounded corners and animations and a list of border colours with an Apply button"><br><sub><b>Settings:</b> the machine's figures, live, and the window manager's gaps, corners, animations and border colour.</sub></td>
  </tr>
</table>

Calculator, Settings and Files are written with **libui**, a widget library of 3.3 KB shared by every program that
uses it: labels, buttons, toggles, fields, lists and meters, laid out in rows and columns that fill a window of any
size, worked with Tab and the arrows or with the mouse
([docs/APPLICATIONS.md](docs/APPLICATIONS.md), "Writing a libui program").

<p align="center">
  <img src="docs/media/perdiaos-theme.png" alt="The same desktop in a light theme: cream windows on a pale wallpaper, /etc/colours showing the 16 colours in a terminal on the left, the shell that started btop top right and btop below it" width="800"><br>
  <sub><b>A theme:</b> <code>wm /etc/themes/paper.conf</code>. The 16 colours are a palette section of the configuration; the default is "perdia night".</sub>
</p>

### The kernel

- **Boot:** a 512-byte boot sector reads the FAT12 floppy and loads `KERNEL.BIN`; the kernel sets VGA mode 12h from
  its own register tables and draws an 80 x 30 terminal with its own 8 x 16 font
  ([docs/DISK.md](docs/DISK.md), [docs/HARDWARE.md](docs/HARDWARE.md)).
- **Protected mode:** the kernel switches the 286 into 16-bit protected mode with its own GDT and IDT, and from
  then on drives the hardware itself: the interrupt controller, the timer, the keyboard, the floppy controller and
  its DMA, the serial port, the real-time clock and the PS/2's CMOS ([docs/PROTECTED_MODE.md](docs/PROTECTED_MODE.md)).
- **Processes:** each program runs in ring 3 in its own 64 KB segment, described by its own local descriptor table;
  the scheduler shares the CPU in 50 ms turns; `fork`, `execve`, `wait4`, signals, process groups and background
  jobs in the shell (`&`), sessions and job control, each terminal's modes kept as termios, and the time each
  process has had the CPU ([docs/PROCESSES.md](docs/PROCESSES.md)).
- **System calls:** `int 80h` with Linux's numbers and errors, so the calls are the ones a UNIX programmer knows;
  `poll` among them, so the window server sleeps until someone has work for it.
- **Shared libraries:** one copy of libc, libgfx, libwin and libui in memory for every program, reached through far
  calls, as OS/2 1.x shared its libraries on the 286; a library may use another
  ([docs/LIBRARIES.md](docs/LIBRARIES.md)).
- **The 287:** found at start; its state is switched lazily, saved only when a second process uses it. Without
  one, a floating-point instruction ends the program instead of computing rubbish
  ([docs/PROCESSES.md](docs/PROCESSES.md), "The FPU").
- **The mouse:** the 8042's second port and a PS/2 mouse, with its wheel, as `/dev/mouse`
  ([docs/MOUSE.md](docs/MOUSE.md)).
- **Sound:** the PC speaker, and a Sound Blaster 16 as `/dev/dsp`, `/dev/mixer` and its FM chip
  ([docs/SOUND.md](docs/SOUND.md)).
- **Network:** the kernel drives an NE2000 card and hands its Ethernet frames to one program, `/bin/netd`, which is
  the whole TCP/IP stack: ARP, IP, ICMP, UDP, DHCP, TCP and the sockets ([docs/NETWORK.md](docs/NETWORK.md)).
- **Files:** a VFS over FAT12 (long file names included, read only), perdiaOS's own file system (pfs, read and
  written), `/dev` and a 64 KB `/tmp` in memory, behind a block cache that reads a whole track at a time
  ([docs/PFS.md](docs/PFS.md)).
- **Disks:** the floppy controller, and the hard disk through the PS/2's XTA controller or an ATA one. The system
  installs itself on a hard disk with `fdisk`, `mkfs` and `install`, starts from it, and checks it with `fsck`
  ([docs/INSTALL.md](docs/INSTALL.md)).
- **Small on purpose:** the kernel keeps to one 64 KB segment with a reserve kept free, checked by a test; programs
  add no code to it ([docs/CONVENTIONS.md](docs/CONVENTIONS.md), "The kernel's 64 KB").

### The serial link

`tools/perdia-link.py` reaches a running perdiaOS over the serial port from the development machine: it runs a
command, copies a file to `/tmp` or back, or opens a shell, in QEMU or on the PS/2 in 86Box, so a new program can be
tried without making a new floppy ([docs/LINK.md](docs/LINK.md)).

## ▸ The programs

<table>
  <tr>
    <td width="50%"><img src="docs/media/perdiaos-mandel.png" alt="The Mandelbrot set filling the screen: the black set in the middle, bands of indigo, violet, cyan, green, amber and pink round it, the status text Zoom x1 Iter 64 fixed at the bottom"><br><sub><b>mandel:</b> the Mandelbrot set in 16-bit fixed point, and on the 287 where fixed point's 13 bits end; drawn coarse first, then finer.</sub></td>
    <td width="50%"><img src="docs/media/perdiaos-fetch.png" alt="fetch in a terminal: a large P in cyan and violet blocks, and beside it the system, kernel, CPU with its FPU, memory, uptime, shell, window manager, display, processes and libraries, with the 16 colours under them"><br><sub><b>fetch:</b> the system at a glance, as neofetch shows it.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/perdiaos-life.png" alt="Conway's Game of Life filling the screen: a glider gun near the top, pulsars near the bottom, green cells on black"><br><sub><b>life:</b> Conway's Game of Life, a glider gun and a pulsar; only the cells that change are drawn.</sub></td>
    <td width="50%"><img src="docs/media/perdiaos-snake.png" alt="Snake filling the screen: a green snake with an amber head heading for a pink square of food inside a cyan frame, the score at the top"><br><sub><b>snake:</b> the snake game; left alone, it plays itself.</sub></td>
  </tr>
</table>

<p align="center">
  <img src="docs/media/perdiaos-multitasking.png" alt="Four tiles: a shell, btop with its cpu and proc boxes, mandel at the head of the list with the largest share of the CPU, the Mandelbrot set and the Game of Life" width="800"><br>
  <sub><b>btop</b> (top right) lists the processes and the share of the CPU each has had in the last second; k ends the one chosen.</sub>
</p>

| Program | What it is |
|---|---|
| `demo` | **the tour**: runs each program below in a window of its own, one scene at a time, and closes it when its scene is over |
| `fetch` | the system at a glance: the logo, the CPU, memory, uptime, processes and libraries |
| `btop` | a system monitor in the look of btop: the CPU's use over time, memory, the processes; ends a process with k |
| `mandel` | the Mandelbrot set, drawn progressively; arrows pan, + and - zoom, to x2^40 with a 287 |
| `life` | Conway's Game of Life |
| `snake` | the snake game, with a player of its own for when no one plays |
| `mines` | Minesweeper (on the applications disk): three sizes, mouse or keys |
| `stack` | Stack, the falling-blocks game (on the applications disk): seven pieces, hold, levels, mouse or keys |
| `solitaire` | Solitaire, Klondike patience (on the applications disk): draw one or three, drag and drop or keys, undo |
| `edit` | a text editor for the terminal, with nano's keys and menus |
| `notes` | a text editor in a window (on the applications disk), beside the terminal's `edit`: mouse, find and replace, undo, colours |
| `paint` | a picture editor (on the applications disk): nine tools, undo, zoom, PIC1 files such as the icons |
| `clock` | an analogue clock in a window |
| `calc` | Calculator: whole numbers, with buttons for the keys or the mouse |
| `settings` | Settings: the machine's figures, and the window manager's look, applied at once |
| `files` | Files: directories with sizes and dates, a text viewer, programs started from it |
| `fcalc` | a line calculator with real numbers on the 287: `sqrt(2) * sin(pi / 4)` |
| `play`, `mixer`, `beep` | sound: tunes written as text and .wav files, the card's volumes, the speaker |
| `netd` | the TCP/IP stack (`netd &` starts it) |
| `ping`, `host`, `wget`, `nc`, `ifconfig` | the network's tools: `wget` fetches a page over HTTP into /tmp |
| `launch` | the launcher (Alt+R) |
| `wm` | the window server: the window manager, its terminal windows, the bar and the pointer (the login screen starts it) |
| `desk` | the desktop session's taskbar, launcher menu and icons |
| `login` | the login screen on screen 7 (the kernel starts it on Alt+F7) |
| `passwd` | sets or removes the password that /etc/passwd keeps for the login screen |
| `sh` | the shell: programs, background jobs with `&`, `cd`, Ctrl+C; line editing and history come from the terminal |
| `ps`, `kill`, `date`, `stat`, `tail`, `cmos`, `chvt` | the usual small tools; `cmos` reads and repairs the PS/2's CMOS settings |
| `cp`, `mv`, `rm`, `mkdir`, `grep`, `wc`, `head`, `dd`, ... | the file tools a UNIX user expects |
| `fdisk`, `mkfs`, `fsck`, `install` | partition a hard disk, make a pfs on it, check and repair it, install the system |
| `man` | the manual: every program, setting and library installed has a page |
| `wmconf` | reads `/etc/wm.conf` as the window manager does and says what is wrong with it |
| `rx`, `tx` | YMODEM over the serial port, for the serial link |

The graphical programs are small: `life` is 1.7 KB, `calc` 1.9 KB, `snake` 2.3 KB, `mandel` 2.6 KB, `btop` 3 KB,
because they draw through the window manager and call the shared libraries rather than carry their own copies. Each is described,
with its keys, in [docs/PROGRAMS.md](docs/PROGRAMS.md).

### The tour

`demo` (in the launcher: **Tour**) shows the system to someone who has not seen it. It moves from workspace to
workspace, and on each starts one program, or several side by side, in windows of their own, says in its own window
what to notice, and closes them when the scene is over, so the memory each took is given back before the next scene
starts: the process table has room for sixteen processes, and a 286 with 4 MB for not many more segments of 64 KB. The last scene runs btop
beside life and mandel, so the share of the CPU each gets can be watched as they run together.

<table>
  <tr>
    <td width="33%"><img src="docs/media/perdiaos-tour-intro.png" alt="The tour's first scene: its title and a few lines about perdiaOS, then fetch's logo and the system's details"><br><sub><b>Scene 1:</b> the machine, by fetch.</sub></td>
    <td width="33%"><img src="docs/media/perdiaos-tour-life.png" alt="The tour's narration about the Game of Life beside the life window, with the free memory before and while it runs"><br><sub><b>Scene 2:</b> life beside the narration; the free memory drops by its 64 KB.</sub></td>
    <td width="33%"><img src="docs/media/perdiaos-tour-mandel.png" alt="The tour's narration about fixed-point arithmetic beside the Mandelbrot window"><br><sub><b>Scene 3:</b> mandel, and why it counts in 1/8192ths.</sub></td>
  </tr>
</table>

### On the real machine

<p align="center"><img src="docs/media/perdiaos-ps2-hd-vs-floppy.webp" alt="Two PS/2 Model 30-286 screens side by side, each with a counter of milliseconds since Alt+R: on the left, the system started from the floppy, whose launcher opens after 3 992 ms; on the right, the same system installed on the hard disk, whose launcher opens after 469 ms" width="100%"><br><sub><b>Floppy against hard disk:</b> Alt+R pressed at the same moment on the same system, started from the floppy (left) and installed on the hard disk (right). A real-time recording of 86Box, not made by capture_media.py.</sub></p>

On the PS/2 the hard disk makes everything that reads the disk 8 to 10 times faster: the launcher on Alt+R opens in
0.47 s instead of 3.96 s, and a 35 KB file is read in 0.30 s instead of 3.1 s. Drawing is as fast on both. The
numbers, and how they were measured, are in [docs/SPEED.md](docs/SPEED.md).

<table>
  <tr>
    <td width="50%"><img src="docs/media/perdiaos-ps2-multitasking.png" alt="The tour's multitasking scene on the PS/2 in 86Box: btop shows the CPU at 100%, mandel 90%, life 8%, btop 2%, with life and the Mandelbrot set drawing below it"><br><sub><b>The PS/2 Model 30-286, in 86Box:</b> mandel takes 90% of the CPU while it draws, life 8% and btop 2%; the scheduler shares the 286 between them.</sub></td>
    <td width="50%"><img src="docs/media/perdiaos-ps2-btop.png" alt="btop alone on the PS/2 after life and mandel have ended: the CPU history graph falls from full to almost nothing, the memory meters show the free memory, the process list has three entries"><br><sub><b>A moment later:</b> life and mandel have ended; the graph falls away and their memory is free again.</sub></td>
  </tr>
</table>

These two were taken from the 86Box window while the tour ran on the PS/2 with its own BIOS (scaled down from the
window), at 0.32.1: they show the desktop before its present colours, wallpaper and bar. Every other picture here
comes from QEMU, which is far faster than a 286, except the clip above: it too is recorded from 86Box.

## ▸ Where it stands

At 0.77.0 perdiaOS has stopped being a collection of features and become a small system that is whole for one
machine: using it, one notices what is missing rather than what is there. It starts from a floppy or from its own hard
disk, keeps each process apart from the others with the 286's segments, shares the CPU preemptively, and gives programs
signals, sessions, job control, terminal modes, files that can be written, shared libraries, a C compiler on the
development machine, a network and sound. On top of that sit two desktop sessions, a terminal that understands ANSI and
the mouse, about sixty programs and a manual page for each. The source is about 110,000 lines of NASM and C.

**What it does not do.** Nothing prints: there is no printer driver and no spooler. FAT floppies are read but never
written, so files reach another machine over the serial link, not on a DOS disk; this is the gap that matters most
when the system is used beside other machines. There is no modem or BBS program yet. `/tmp` holds 64 KB; sixteen
processes run at once, each in at most 64 KB; one family of machines, one sound card, no PCI. Most of these are work
not done yet. Two are the chip's: the 64 KB segment and the lack of virtual memory, which a 286 does not have.

**How it is kept.** The 391 tests boot the system in QEMU and check what it does; [TECH_DEBT.md](TECH_DEBT.md) lists
every known gap and what would close it; a review of the code was answered finding by
finding. At 0.77.0 ten findings were fixed, three moved to the debt list, two disputed with reasons, and a static
check added so the worst kind cannot come back; a regression brought in by one of the fixes was caught by the tests
within the hour, and two small debts left by the fixes were written down rather than hidden.

**The limit ahead.** The kernel's 64 KB segment has about 12 KB free against a reserve of 8 KB, and recent versions
have each used about a kilobyte. The next kernel table (another kind of window, another driver, more system calls)
will need a decision on where kernel data lives, not one more addition.

The changes, version by version and with their reasons, are in [CHANGELOG.md](CHANGELOG.md).

## ▸ Build from source

Requirements: Linux, CMake 3.25 or later, Ninja, NASM, Python 3, Open Watcom v2 (in `/opt/watcom`, or where
`$WATCOM` says: it compiles the programs written in C, docs/C.md); QEMU (`qemu-system-i386`) for the tests and
`tools/run-qemu.sh`; 86Box and its ROM set for the PS/2; Pillow (Python) for the README's pictures.

```sh
cmake -S . -B build -G Ninja
cmake --build build                          # build/perdia.img: the 720 KB floppy
ctest --test-dir build -j8 --output-on-failure    # the short check: QEMU boots, types, and reads the screen
tools/run-qemu.sh                            # a window; --gdb waits for gdb on :1234
```

NASM turns each assembly file into a flat binary; the few programs written in C are compiled and linked by Open
Watcom and given perdiaOS's header by `tools/mkpex.py`; `tools/mkimage.py` lays them out on the floppy image with
the files of `disk/`.

## ▸ For developers

- **The short check:** `ctest` runs 391 tests, about two minutes with `-j32`. Most boot the image in QEMU, type on
  its keyboard and serial port, move its mouse, and read the screen back, as characters from the terminal's cell
  grid and as pixels from QEMU's screendump (`tests/boot_test.py`); the sound tests record what QEMU's sound card
  plays, the network tests talk to servers on the host's loopback, and some run QEMU at about a 286's pace. Others
  check the file systems, the font, the CMOS checksum, the kernel's size and the code's conventions. A change is done when the build has no warnings and `ctest` passes.
- **Every NASM file states the oldest CPU it targets** (`cpu 8086`, `cpu 286`): code a 286 cannot run is an error at
  build time. QEMU's oldest CPU is a 486, so a step is finished only when it boots on the PS/2 in 86Box.
- **Debugging:** `tools/run-qemu.sh --gdb`, then gdb with `set architecture i8086`.
- **The pictures:** `tools/capture_media.py docs/media/shots.cfg build/perdia.img` makes every picture and clip of
  this README again, from QEMU.

| Document | What it holds |
|---|---|
| [PLAN.md](PLAN.md) | the steps, from the boot sector to the graphical system, and the decisions with their dates |
| [docs/CONVENTIONS.md](docs/CONVENTIONS.md) | how the code is written: modules, names, the calling convention, comments |
| [docs/HARDWARE.md](docs/HARDWARE.md) | every part of the PS/2 that is driven, and how |
| [docs/GUI.md](docs/GUI.md) | the window server: tiles, floating windows, the pointer, the bar, themes, speed, animations |
| [docs/APPLICATIONS.md](docs/APPLICATIONS.md) | what a program gets: manifests, the launcher, the libraries, writing a libui program |
| [docs/PROGRAMS.md](docs/PROGRAMS.md) | the applications, their keys and their tests |
| [docs/SOUND.md](docs/SOUND.md), [docs/NETWORK.md](docs/NETWORK.md), [docs/MOUSE.md](docs/MOUSE.md) | the sound card, the network card and its stack, the mouse |
| [TECH_DEBT.md](TECH_DEBT.md) | the known gaps, kept on purpose, and what would remove each |
| [CLAUDE.md](CLAUDE.md) | the working rules for anyone, human or agent, changing the code |

## ▸ How it is made

perdiaOS is made by a human director working with an AI coding agent: the steps and the decisions are written in
[PLAN.md](PLAN.md), and the system is built one step at a time, each step booting in QEMU, passing its tests and
then booting on the PS/2 in 86Box. No code is taken from another operating system. The font is drawn as text in
`fonts/perdia8x16.txt` and built by `tools/mkfont.py`.

## ▸ Licence and credits

perdiaOS is under the MIT licence: see [LICENSE](LICENSE). The PS/2's BIOS, which 86Box needs, is IBM's and is never
in this repository. The window manager's look and its configuration's syntax follow
[Hyprland](https://hyprland.org); btop's look follows [btop](https://github.com/aristocratos/btop); fetch follows
neofetch. Their ideas are borrowed, not their code.
