# Changelog

Newest first. A version is given when a branch is merged to `main` (the `VERSION` of `project()` in CMakeLists.txt).

## 0.77.1 (2026-12-10): docs/readme-desktop
README.md brought up to 0.77.0.
- **Docs:** a section "Where it stands" (what the system now covers, what it does not do, how it is kept, the kernel
  segment's room); the kernel's list gains the disks, the installer, the block cache, sessions and termios, and pfs as
  read and written; the programs' table gains desk, the file tools, the installer's tools and man; 391 tests.

## 0.77.0 (2026-12-10): docs/review-0.77
The code review's fixes (REVIEW.md).
- **Fixed:** the floppy boot sector bounds its FAT chain walk: a cluster outside the volume or a chain past a 30000h
  ceiling stops with a message (F-10, `fix/boot-bounds`; the 32-bit size compare did not fit).
- **Fixed:** `fix/review-small`: F-04 (vfs_cwd_rebuild zeroes the parent's position), F-06 (ANSI parameters saturate at
  255), F-08 (a mount on /tmp is EBUSY), F-09 (the unused keyboard filter removed), F-15 (vt_resize blanks in the default
  attribute), F-16 (fat_next refuses a cluster outside the volume with EIO), F-17 (a trailing / after a non-directory is
  ENOTDIR). F-03 has its test (filetest reads at and past a floppy file's end). F-13 was read and disputed: only a comment
  changed.
- **Fixed:** `fix/user-copy` (F-01, F-02, F-11): copy_from_user zeroes the buffer on a bad pointer and every lasting
  effect tests CF first; `repo.user_copy` checks it; /bin/badcalls tests it; TD-011 paid. ramfs.inc split: unlink and
  rename are in ramfs_names.inc.
- **Fixed:** `fix/ansi-private-modes`: the window server's private modes keep their low byte, so the xterm mouse modes
  work after F-06 (TD-524).
- **Docs:** REVIEW.md statuses, TECH_DEBT.md (TD-523, TD-524), HANDOVER.md.
- **Tests:** 391.

## 0.76.0 (2026-12-10): step/term-mouse
The mouse in the window server's terminals.
- **Added:** a terminal window reports the mouse to a program that asks, as xterm does: DEC private modes 1000 (presses
  and releases), 1002 (drags), 1006 (the SGR form, ESC [ < b ; x ; y M for a press and m for a release, cells counted
  from 1) and the wheel as buttons 64 (up) and 65 (down). Without 1006 the launcher's GS click stays as it was. ESC c
  (RIS) resets the screen and the modes.
- **Changed:** the modes go when the terminal's foreground group changes from the one that set them (a crashed or killed
  program leaves no reports for the shell), when a held window's program has ended, and at ESC c.
- **Changed:** the kernel takes a mouse report written to a pseudo-terminal's master whole or drops it whole (never half
  a report, and the window server never sleeps on a program that does not read); a terminal's input queue holds 31 keys
  (was 15).
- **Changed:** libtui drops releases and drags (a dialog no longer closes at the release of the click that opened it).
- **Changed:** edit: a click on the scroll bar jumps to that part of the file; the wheel and clicks in the text work in
  a window.
- **Tests:** `edit.mouse` extended (text click, wheel, scroll bar), `edit.mouse_reset` new.
- **Sizes:** the kernel's segment about 330 bytes smaller (the queue 8 x 32 bytes, pty_report); the window server's code
  about 600 bytes larger; nothing added to the floppies but edit's few bytes.
- **Not done:** the console does not report the mouse (TD-507).
- **Docs:** GUI.md, MOUSE.md, PLAN.md, HANDOVER.md.

## 0.75.0 (2026-12-10): step/desk
The desktop session's taskbar, launcher menu and icons.
- **Added:** /bin/desk (user/bin/desk.c, user/desk/): a floating rounded taskbar (a launcher button with the perdia logo,
  a button for each window with its application's 16 x 16 icon, the date and the time of /etc/TZ); the launcher menu
  (Alt+Space or the button: a field that filters by name, the applications of /usr/share/apps and /apps/share/apps read
  once, Log off, Shut down); and the desktop's icons (/etc/desktop, desktop(5): click to choose, double click or Enter to
  open; an icon whose program is missing is left out). Manual pages desk(1) and desktop(5).
- **Changed:** the kernel takes VT_WMSPAWN from tty1 when the caller is the window server's child (kernel/fs/fb.inc).
- **Changed:** the window server clears a dock's inside to the wallpaper, as the desktop window's (user/wm/desk.inc).
- **Added:** sys.h: reboot(). Shut down halts the machine with it.
- **Changed:** /bin/desk is on the system floppy only (PERDIA_SYSTEM_ONLY_PROGRAMS), not on the test images.
- **Tests:** `desk.bar`, `desk.no_apps`, `desk.launch`, `desk.shutdown`, `desk.zone_CET`, `desk.zone_AEST`;
  `login.session`, `login.mouse` and `login.hash` now look for the desk's first icon instead of a terminal window.
- **Sizes:** /bin/desk is 10 868 bytes (code 10 KB; 24 KB of the segment with its bss; stack 2 KB).
- **Docs:** GUI.md ("The desk"), C.md, APPLICATIONS.md, README.md, HANDOVER.md, TECH_DEBT.md (TD-519).

## 0.74.0 (2026-12-10): step/paint
Paint, the picture editor, on the applications disk.
- **Added:** /apps/bin/paint, a painting program for 16-colour pictures (libui and libgfx): nine tools, undo of the last
  16 strokes, zoom 1 to 8 with scrolling, PIC1 files (so the icons can be edited), New / Open / Save dialogs. Its manual
  page is paint(1); its manifest is /apps/share/apps/paint.app. A side is a multiple of 8 up to 248, at most 40 000 pixels.
- **Changed:** `disk.apps` and `launch.console` look for "Mines" and "Paint" in the launcher's first screen (Snake
  scrolls off a list that has grown past 16 rows).
- **Tests:** `paint.keys`, `paint.draw`, `paint.launcher`.
- **Sizes:** the program is 15 200 bytes on the disk, its bss about 42 KB, its stack 3 KB. The system floppy and the test
  floppy are untouched.
- **Docs:** README.md, PLAN.md, HANDOVER.md, PROGRAMS.md, ICONS.md, C.md.

## 0.73.0 (2026-12-10): step/notes
The windowed text editor, on the applications disk.
- **Added:** /apps/bin/notes, a text editor in a window (libui and libtext), in both sessions: open, save, save as, new;
  the caret and Shift selections, a clipboard of its own (Ctrl+C, X, V), undo and redo, find (Ctrl+F, F3) and replace
  (Ctrl+H: Replace and All), line numbers (Ctrl+L), a scroll bar, the mouse (click, drag, the scroll bar, the wheel),
  and the syntax colours /bin/edit has. Files of up to 34 816 bytes. Its manual page is notes(1); its manifest is
  /apps/share/apps/notes.app.
- **Changed:** syntax.c moved from user/edit/ to libtext (user/include/syntax.h: the classes; each editor maps them to
  its own colours).
- **Added:** libui's UI_STATE_TAB: while no widget has the focus, Tab is the program's key (a program sets it in
  ui_t.state after ui_open).
- **Tests:** `notes.keys`, `notes.find`, `notes.pointer`, `notes.disk`; `launch.console` now ends at Notes and Snake
  (Stack is off the list's visible rows).
- **Docs:** README.md, PLAN.md, HANDOVER.md, APPLICATIONS.md, PROGRAMS.md, C.md, DISK.md, TECH_DEBT.md (TD-513 to TD-518).

## 0.72.0 (2026-12-10): step/desk-wm
The window server's half of the desktop session.
- **Added:** the desktop session, `wm -s desktop` (the login screen's "Desktop"): every window floats in perdia night's
  one-piece look (a one-line border, the accent colour when focused, rounded corners, a shadow, a title bar with three
  dots: minimise amber, maximise green, close rose, their glyphs shown under the pointer). Move a window by its title
  bar, resize it by any edge or corner, maximise it by the green dot or a double click (to the work area, above the
  taskbar), minimise it, close it. Alt+Tab switches windows (a minimised one comes back), Alt+Space opens the window
  menu. /bin/desk is started when it exists, else a terminal.
- **Added:** the desk's protocol on /dev/win: WIN_CREATE_KIND (desktop, dock, popup), WIN_REQ_ACT, WIN_REQ_PLACE and
  WIN_REQ_ICON, the events WIN_EV_LIST, WIN_EV_MENU and WIN_EV_DISMISS, and WIN_LIST_GET (docs/WINDOWS.md, "The
  desktop's protocol"). The kernel's part is kernel/fs/win_desk.inc: about 110 bytes of code and 530 of tables.
- **Added:** icons drawn by the window server with their masks (PIC1): named, kept, or from a picture in the request.
  The icons are on the test floppies too.
- **Added:** libwin entries 7 to 12 (win_open_kind, win_list, win_act, win_place, win_icon, win_icon_data), and
  user/include/win.h: all of libwin from C (ui.h's window is now win.h's `win_t`); `poll` in sys.h.
- **Changed:** graphical windows at once: 8 (were 4); the window server's windows: 16 (were 8). The "menu" dispatcher.
- **Added:** /bin/desktest on the test floppy.
- **Tests:** `desk.session`, `desk.pointer`, `desk.requests`; `login.session`, `login.hash` and `login.mouse` now see
  the desktop session.
- **Sizes:** the window server is 30 032 bytes of code (the header and import table included), 8 992 of constants and
  data, a bss of 20 326 and a stack of 3 072.
- **Docs:** GUI.md, C.md, README.md, HANDOVER.md.

## 0.71.0 (2026-12-10): step/solitaire
Solitaire (Klondike patience) on the applications disk, and the card library in libgame.
- **Added:** /apps/bin/solitaire, Klondike in a window in both sessions, at any window size: stock, waste, four
  foundations and seven tableau piles. Draw one or three (the button Draw 1 / Draw 3, the keys 1 and 3, the option -3).
  Drag and drop of a card or a run (an outline follows the pointer; the cards move at the release); a click on the
  stock deals, and on an empty stock turns the waste over; a double click or the right button sends a card to a
  foundation. Keyboard play: the cursor, Space to pick up and put down, F, D, U, N or F2, Esc, Q. Undo of every move
  back to the deal (a ring of 256), a moves counter and a timer (libgame), and a win animation (the cards leap from
  the foundations and bounce, leaving a trail). `-s SEED`, `-v` (the deal and every move on stdout), `-t` (a deal
  four kings from the end, for the test of the win). Manifest disk-apps/share/apps/solitaire.app.
- **Added:** the card library, user/include/cards.h and user/libgame/cards.c (in libgame): a card as a byte, piles, a
  Fisher-Yates shuffle on libgame's random numbers, and card faces and backs drawn at 40 x 56 (box) with suit pictures
  of perdiaOS's own (WIN_REQ_BITMAP records written into the gfx batch) and the rank in the font.
- **Tests:** `solitaire.pointer`, `solitaire.keys`, `solitaire.launcher`.
- **Sizes:** /apps/bin/solitaire is 13 520 bytes; /apps/bin/mines grew by a few bytes of import table (libgame's new
  object imports gfx_text, gfx_flush and gfx_ellipse; an import of an object not linked costs 4 bytes). The system
  floppy is untouched; the applications disk had 1 292 blocks free after it (with Stack); no file was added to the
  test floppy.
- **Manual:** solitaire(1) is new.
- **Docs:** C.md, LIBRARIES.md, PROGRAMS.md, DISK.md, ICONS.md, PLAN.md, README.md, HANDOVER.md. TD-510 to TD-512 new.

## 0.70.0 (2026-12-10): step/blocks
Stack, the falling-blocks game, on the applications disk.
- **Added:** /apps/bin/stack (user/bin/stack.c), a window in both sessions: seven pieces, a well of 10 x 20, turns with
  wall kicks, soft and hard drop, a ghost outline where the piece lands, the next piece, hold, lines, score, level
  and speed rising every ten rows, pause, game over. `-s SEED`, `-t`, `-v`. Manifest
  disk-apps/share/apps/stack.app (floating, 400x440, icon app).
- **Changed:** libgame's `game_counter` takes a long, for a six-figure score.
- **Tests:** `stack.keys`, `stack.over`, `stack.clock`, `stack.tiles`, `stack.launcher`.
- **Manual:** stack(1) is new.
- **Docs:** C.md, APPLICATIONS.md, PROGRAMS.md, DISK.md, PLAN.md, README.md, HANDOVER.md.

## 0.69.0 (2026-12-10): step/edit
/bin/edit, the terminal's text editor, and the two static C libraries it is built on.
- **Added:** /bin/edit, with nano's keys (Ctrl+O, Ctrl+S, Ctrl+X, Ctrl+W, F3, Ctrl+\, Ctrl+K, Ctrl+U, Ctrl+G, Ctrl+Z,
  Ctrl+Y, Ctrl+_), a menu bar (F10, Esc, Alt+letter, a click in a window), dialogs, line numbers, a scroll bar, a
  status line, syntax colours for assembly, C, shell and settings files, and auto-indent. Files up to 24 576 bytes;
  FILE.save when the terminal goes away. On the system floppy (about 20 KB).
- **Libraries:** libtui (user/libtui/, user/include/tui.h) and libtext (user/libtext/, user/include/textbuf.h), static C
  libraries built by cmake/c.cmake's new `perdia_c_library`, which libpfs uses too.
- **Added:** memmove in the C helpers (user/crt/memmove.asm, REP MOVSB).
- **Changed:** the window server's terminals send PgUp, PgDn (ESC [ 5 ~, 6 ~) and F1 to F4 (ESC [ P to S).
- **Fixed:** a two-segment program's .data was placed 2 bytes off when .rodata had an odd length (NASM aligned it by 8
  in the segment, by 2 in the file), so /bin/wm died at its start after any change of that parity. `valign=2` in
  user/libc/crt0_shared.inc; the test repo.pex_sizes checks every built program's size against its header.
- **Test image:** the test floppy had 0 to 1 KB free; the 130 items of usr/share/files-tests are now empty files but
  item-99 (no cluster each), which gives it about 110 KB.
- **Tests:** `edit.console`, `edit.commands`, `edit.window`, `edit.resize`, `edit.mouse`, `edit.disk`; `repo.textbuf`
  (libtext on the host: random edits against an array, undo and redo through every state, with ASan and UBSan);
  `repo.pex_sizes`.
- **Manual:** edit(1) and tui(7) are new.
- **Docs:** CONVENTIONS.md, C.md, PROGRAMS.md, GUI.md, README.md. TD-506 to TD-509 new.

## 0.68.0 (2026-12-10): step/minesweeper
Minesweeper, C headers for the graphics and widget libraries, and a static library for games.
- **Added:** Minesweeper, /apps/bin/mines (user/bin/mines.c), a window in both sessions. Small 9x9 with 10 mines,
  Medium 16x16 with 40, Large 30x16 with 99, or COLSxROWS,MINES. The left button opens (a chord on a satisfied number),
  the right flags, the middle chords; the arrows, Space or Enter, F, N or F2, 1 to 3, Q or Esc play from the keyboard.
  The first cell and its neighbours are never mines. A counter, a face and a timer; `-s SEED`, `-v`. Manifest
  disk-apps/share/apps/mines.app (floating, 400x440, icon app).
- **Headers:** user/include/gfx.h and ui.h for libgfx and libui (every entry point; `ui_event_t`; the widget-table
  macros). build/include/perdia_win.h is made from kernel/syscall/win_format.inc; inc2h writes `NAME_size` and
  `offsetof` for `NAME.field`.
- **libgame:** a static C library for games (user/libgame/, user/include/game.h).
- **Changed:** in libui, with no widget focused every key, the arrows too, is the program's (user/libui/keys.inc).
- **Test image:** build/perdia_apps_tests.img, a test copy of the applications disk, holds test programs the test
  floppy has no room for (/apps/bin/cuitest).
- **Tests:** `mines.pointer`, `mines.keys`, `mines.launcher`, `c.ui_headers`.
- **Manual:** mines(1) is new.
- **Docs:** C.md, APPLICATIONS.md, PROGRAMS.md, LIBRARIES.md, DISK.md, README.md. TD-505 new.

## 0.67.0 (2026-12-10): step/login
The login screen: Alt+F7 shows it first, and logging in starts the window manager (docs/GUI.md, "The login screen").
- **Added:** /bin/login (the login screen on screen 7), /bin/passwd, /etc/passwd (passwd(5)), wm's "exit" dispatcher
  (Alt+Shift+E, log off) and "-s SESSION", the ioctl VT_WMSTART (the shell's `wm`), the tests `login.*` (screen,
  session, logoff, password, hash, mouse, disk fixture).
- **Changed:** Alt+F7 shows the login screen first; the shell's `wm` starts the session with no login; /etc/wm.conf has
  45 binds; the owner's second open of /dev/fb0 sends FB_EV_ACQUIRE.
- **Manual:** login(1), passwd(1) and passwd(5) are new; wm(1), wm.conf(5), keys(7) and sh(1) say the new parts.
- **Docs:** GUI.md ("The login screen"), INSTALL.md (the password after install), README.md.

## 0.66.0 (2026-12-10): step/icons
The desktop's icons: a picture format, a builder, the art and a check.
- **Format:** PIC1 (docs/ICONS.md, icons(5)): 16 palette colours a pixel and a mask, 32 x 32 and 16 x 16.
- **Tool:** tools/mkicon.py turns the text-drawn icons/*.txt into /usr/share/icons/*.icn on the system disk, and draws
  a contact sheet (build/icons.png, target icons_sheet).
- **Art:** perdia, terminal, folder, files, document, computer, settings, chart, clock, chip, list, sliders, wave, app,
  logoff and shutdown, each at 32 x 32 and 16 x 16.
- **Manifests:** every .app names its icon (`icon = NAME`, a key the reader already kept); app(5) says so.
- **Check:** `repo.icons`.

## 0.65.0 (2026-12-10): step/wm-split
/bin/wm is a program of two segments (docs/EXECUTABLE.md, "Two segments"; PLAN.md; docs/GUI.md, "Its memory"). TD-504 new.
- **The window server:** code 26 368 bytes in one segment (about 38 KB free), constants, data, bss and stack 24 542
  bytes in another (about 40 KB free); before, about 50.9 KB in one segment.
- **The format:** the executable flag PEX_FLAG_SPLIT (2); crt0_shared.inc's PROGRAM_SPLIT; the loader writes the text
  through the code descriptor, made writable for the while; fork and brk know the code segment (proc_t.text). A program of
  two segments may have no signal handlers (-EINVAL; TD-504).
- **The kernel's segment:** 206 bytes used (13 505 to 13 299 free: about 170 of code, 32 of the process table, 2 of
  execve's).
- **Source:** user/wm/term.inc is split; term_procs.inc is new.
- **Test:** `exec.split` (/bin/splittest, on the tests' image only). The server's behaviour and speed are unchanged.

## 0.64.0 (2026-12-10): speed/hard-disk
The hard disk measured on the PS/2 (docs/SPEED.md, "The hard disk against the floppy"; docs/speed/*.csv).
- **Measured:** the same measuring system from the floppy and from the hard disk in 86Box: everything that reads the
  disk is 8 to 10 times faster (Alt+R 3 956 ms to 469 ms; a 35 KB file read 3 114 ms to 295 ms); drawing and the window
  server's work are unchanged. A clip of the two side by side is in the README (docs/media/perdiaos-ps2-hd-vs-floppy.webp).
- **Answered on the PS/2:** install -y took 47 s (188 files, 378 KB), so TD-491 is deleted; the IBM BIOS starts the MBR
  from the hard disk with A: empty and the kernel mounts /dev/hda1 as /, so TD-471 is deleted.
- **Tools:** build/perdia_prof.img carries the installer (fdisk, mkfs, fsck, install, /boot) too, so the measuring
  system can be installed; `tools/run-86box.sh MACHINE none` leaves drive A: empty (the machine starts from its hard disk).

## 0.63.1 (2026-12-10)
- HANDOVER.md for the next session: the state at 0.63.0, no open branches, the PS/2 run first.

## 0.63.0 (2026-12-10): step/11e-install
Step 11e: perdiaOS installed on the hard disk and started from it (docs/INSTALL.md; PLAN.md, step 11's plan). TD-473
paid; TD-490 to TD-494 new. The kernel's segment: 214 bytes more (13 505 free after 0.62.0). The system floppy: 271 360 bytes free
(321 536 before).
- **The root from the hard disk:** a kernel started with DL = 80h mounts / from /dev/hda1 (pfs; read-write when clean,
  else read-only with a message to run fsck -y), its /dev and /tmp the kernel's; `umount /` is EBUSY; /dev/mounts
  names it; ioctl HDIO_GETGEO on /dev/hda and its partitions. Shared libraries are loaded from /lib of the root,
  whatever its file system (kernel/proc/lib.inc took only FAT files: programs using libc.so failed on a pfs root).
- **libpfs** (user/libpfs/, user/include/libpfs.h): a static C library of the pfs format, an empty pfs, the MBR's
  partition, the y/N question and the mounted check; `perdia_c_program(... LIBRARIES)`; a C program's other files in
  user/<name>/. sys.h: mount, umount, time.
- **/bin/fdisk** (5 452 bytes), **/bin/mkfs** (5 600), **/bin/fsck** (13 890: tools/fsck_pfs.py's passes, repairs and
  exit status on the machine) and **/bin/install** (8 692), with their pages; /boot/mbr.bin and /boot/pfsboot.bin on
  the system floppy (2 724 bytes). These are on the system floppy only, not on the test images (full).
- **The shell:** `ifmissing FILE COMMAND`; /etc/rc mounts the applications disk only when /apps/bin is missing, so an
  installed disk's /apps is not covered. sh(1), rc(5), apps(7) and intro(7) (an install section) say so.
- **Tests:** `install.run` (install -y on a blank disk, the host's fsck_pfs.py, the disk started alone, a file kept
  across a restart), `install.fsck` (a disk damaged on the host, found and fixed), `install.ask` (no erasing on a pipe
  without -y; a mounted volume refused); `boot.hd_kernel` and `boot.hd_ps2_geometry` reach the shell's prompt.
- **At the merge:** the shell reads up to 1 024 bytes of /etc/rc (512 before: the longer /etc/rc lost its last line,
  the start-up chime's); files.browse counts the floppy's new /boot.

## 0.62.0 (2026-12-10): debt/signals-tty
Signals, job control, sessions and the terminal's modes (TD-021, 083, 177, 178, 111, 120, 004, 242 paid; 113, 150,
301, 230 in part; TD-400 to TD-404 new).
- **Signals** (docs/PROCESSES.md, "Signals"): `sigaction` (67), `sigprocmask` (126), `sigpending` (73),
  `sigsuspend` (72), `pause` (29), `sigreturn` (119); handlers run on a frame the kernel writes on the program's
  stack, with every register kept; 32-bit masks; SIGQUIT, SIGCHLD, SIGCONT, SIGSTOP, SIGTSTP, SIGTTIN, SIGTTOU, SIGWINCH;
  stopped processes (ps: T) and wait4's WUNTRACED; a call a stop or an SA_RESTART handler interrupted starts again;
  nanosleep writes rem; the faults go to a program's handler; an FPU error to a SIGFPE handler with its status word,
  or thrown away under SIG_IGN.
- **Sessions**: `setsid` (66), `getsid` (147), `getpgid` (132); TIOCSCTTY only for a session's leader without a
  terminal (the window server's terminal child and /bin/ptytest call setsid first); SIGTTIN and SIGTTOU for a background
  process; a hung-up terminal's read gives 0 and its processes lose it, so its unit is free at once.
- **termios** per terminal: ISIG, ICANON, ECHO, TOSTOP, ICRNL, OPOST, ONLCR, the special characters (Ctrl+\ is SIGQUIT,
  Ctrl+Z SIGTSTP), VMIN and VTIME, TCSETSF; SIGWINCH when a pseudo-terminal's size changes; poll's terminal readable
  when a read would not wait; /dev/ttyS0's VMIN, VTIME and speed; the keyboard's ring 128 keys.
- **The shell**: its own line editor and an eight-line history (user/sh/edit.inc), the kernel's canonical mode only
  erasing and killing; jobs, `fg`, `bg`, Ctrl+Z; it collects orphans on SIGCHLD; a window's shell ends at Ctrl+D.
- **O_CLOEXEC** (0x8000) and `fcntl` (55: F_DUPFD, F_GETFD, F_SETFD, F_GETFL); libc's `sigaction`, `sigprocmask`,
  `setsid`, `fcntl` (ordinals 56-59), and C's in user/include/sys.h; `kill` knows STOP, CONT, QUIT, HUP, USR1 ...;
  ps shows "?" for a process with no terminal.
- **Tests**: sig.handlers, sig.orphan (/bin/sigtest), shell.jobs, shell.job_read, shell.history, tty.termios,
  tty.serial_modes (/bin/ttytest), wm.shell_eof. The kernel's segment: 2 584 bytes more than 0.61.0's (bss_end B049h to
  BA61h; 16 309 free beyond the stack before, 13 725 after). The system floppy: 321 536 bytes free before, 316 416 after.
- **The serial link with the window server up** (link.ps2_check's second run lost bytes or the prompt): /dev/ttyS0's
  read slept with ES = KTAB_SEG, which sched_switch does not keep, so it woke with the kernel's data in ES and wrote
  the bytes received into the kernel's data. ES is now KTAB_SEG only around the store and the copy (TD-404 new: the
  switch keeps no segment register).
- /bin/sigtest and /bin/ttytest are test programs (PERDIA_TEST_PROGRAMS, on build/perdia_tests.img); the tests that
  run them, and shell.jobs (spin), boot that image. Pages: sh(1) (line editing, history, jobs, fg, bg, Ctrl+Z,
  Ctrl+D), kill(1) (the new signal names), ps(1) (T, "?"), keys(7) (Ctrl+\, Ctrl+Z, Ctrl+D); jobs, fg and bg in
  /usr/share/man/builtins.

## 0.61.0 (2026-12-10): step/disk-split
The system disk and the applications disk (PLAN.md, "The system disk and the applications disk", the split as made;
docs/DISK.md). The kernel is unchanged (its segment keeps 16 309 bytes free). TD-500 to TD-503 new.
- **The applications disk:** `build/perdia_apps.img` (tools/mkapps.py, a 1.44 MB pfs volume) holds snake, life, mandel,
  demo (the tour), fetch, calc, fcalc and clock with their manifests and pages, fcalc's sample file, ding.wav and
  perdia.tune. /etc/rc mounts it on /apps (`mount -q /dev/fd1 /apps pfs`: the shell's mount has a quiet flag, -q);
  with drive B: empty the system starts as before. The shell, the window server, the launcher and `time` look in
  /apps/bin after /bin; the launcher reads /apps/share/apps too; `man` and `man -k` look in /apps/share/man; `man 7
  apps` (new) and intro(7), sh(1), launch(1), app(5), rc(5), time(1), wm(1), man(1) say so.
- **The system floppy:** 36 864 bytes free before, 321 536 after; `disk.system_room` fails below 65 536. The test-only
  data (the window server's, the network's and the launcher's test files, the sound tests' sounds, the 131 files of
  Files' test) is on the test images (`disk-tests/`; `BOOT_TEST_DATA`); `/apps` is an empty directory.
- **Machines:** tools/run-qemu.sh and tools/run-86box.sh put the disk in drive B: (PERDIA_APPS names another image,
  `none` leaves it empty); the PS/2's cfg has a second 1.44 MB drive. `BOOT_TEST` and the link, sound and time zone
  tests have it in B:; the pfs tests unmount /apps before they mount their own disk.
- **Tests:** `disk.system_room`, `disk.apps` (a moved program by name from the shell, in the launcher's list and run
  from it, its page by `man`), `disk.no_apps` (drive B: empty: the shell, `man`, the launcher's list, a terminal window).
  Changed: shell.uptime (the first prompt follows the mount), cmos.fix (B: is there), man.search, man.pager,
  fs.long_names and files.* (the root has /apps; clock is not in /bin), pfs.write_reboot (ends at the kernel's banner),
  the tests of sound, time zones, fpu, net and link (the image and the disk they boot).
- **Pages:** repo.manpages checks the pages of both disks (a program of the applications disk has its page there).

## 0.60.1 (2026-12-10)
HANDOVER.md brought up to the day: the state at 0.60.0, the two open branches, the next steps.

## 0.60.0 (2026-12-10)
### Reading a file from the block cache
PLAN.md (the decision of 2026-12-10, fix/read-speed); docs/STORAGE.md, "Reading from the cache". TD-480 to TD-482 new.
The storage segment: 6 449 bytes before, 6 512 after (63 used); the kernel's segment: 18 377 bytes free before,
18 349 after (28 used: the directories' hints).
- **One copy, by words:** `fat_read_chunk` (an entry of the storage segment, in place of `fat_read`) gives a
  position's bytes in the cache and the VFS copies them straight to the program; `copy_to_user_es` and
  `copy_from_user` move words. /bin/readtest reading /bin/wm four times from the cache: 777 000 instructions before,
  394 000 after (QEMU's count); 194 ms and 92 ms at -icount shift=8.
- **Directory searches:** a sector's 16 entries at one look in the cache; an 8.3 name compared once and lowered in the
  segment (no gate call a character); each search starts at the file the last search of that directory found (4
  directories remembered). /etc/wm.conf opened and read four times: 56 ms before, 27 ms after.
- **Signals:** the check at every return to a program is one test when none is pending (it looped over 16).
  `time true` started from the cache: 11.8 ms before, 4.7 ms after (QEMU, shift=8).
- **/bin/readtest** (a test program) and `storage.read_speed` (tests/storage_test.py speed): the cached reads timed
  under QEMU's instruction count against bounds the old path does not meet; searches that go round a directory.
- The PS/2's slow start and read rows (wc /bin/wm 3.2 s) are the floppy's cylinder reads and its motor's spin-up,
  not the read path (TD-480).

## 0.59.0 (2026-12-10)
Step 11c: pfs written by the kernel, in the storage segment, through the block cache (TD-100 and TD-373 paid; TD-072
and TD-103 in part; TD-460 to TD-467 new).
- **The floppy writes**: WRITE DATA, a run to the end of a cylinder in one command, from the track buffer
  (kernel/storage/fdc_write.inc); `disk_write_run` writes a run of any length, a cylinder a command.
- **The cache writes back** (kernel/storage/bcache_write.inc): dirty buffers, `bcache_new` (no read for a new block),
  runs of dirty neighbours written together, a miss's buffer taken before its run is read; the timer's write-back
  (a change 5 s old, the disks idle half a second) run by the kernel's step (kernel/storage/gate.inc).
- **pfs written** (kernel/storage/pfs_file.inc, pfs_alloc.inc, pfs_dir.inc, pfs_ops.inc, pfs_rename.inc,
  pfs_volume.inc): files grown through direct, indirect and double indirect blocks, truncated, made, removed, linked,
  renamed; directories, symbolic links, chmod and times; the bitmaps next-fit; dirty inodes in the inode cache; the
  order of writes of docs/PFS.md, with a freed inode, a truncation and a directory's new block written at once too;
  the mount rules (read-write when clean, the clean bit cleared at once; unclean or write-protected: read-only, with a
  message); umount, reboot and halt write everything, the clean bit last, then the superblock's copy.
- **System calls** (kernel/fs/vfs_pfs.inc): open with O_CREAT, O_TRUNC and O_APPEND and write on pfs; unlink and rename
  on pfs; link, symlink, mkdir, rmdir, chmod, utime, truncate, ftruncate, sync, fsync; mount's MS_RDONLY; /dev/mounts
  says "rw". errno EEXIST, EMLINK, ENOTEMPTY.
- **Programs**: /bin/sync, cp, mkdir, rmdir, ln, chmod, touch (C); rm and mv work on pfs; C's sys.h has the calls.
- **Tests**: pfs.write_sizes, pfs.write_sizes_1mb, pfs.write_order, pfs.write_crash, pfs.write_timer,
  pfs.write_reboot, pfs.write_unclean, pfs.write_errors (tests/pfs_write_test.py; boot_test.py's --floppy-b-writes); pfs.mounts says "rw".
- **With 11b's hard disk** (merged): one write policy for every drive: `disk_write_run` writes the floppy (a cylinder a
  command) and the hard disk, counts, and puts every sector written into each cached copy of it (`disk_cache_update`:
  pfs's blocks and the raw device's start at different LBAs on an odd partition); pfs on /dev/hda1 is mounted
  read-write when clean (the partition in AH, mount's flags in DX); a pfs mount or unmount no longer drops a hard
  disk's blocks (another partition's dirty ones were lost: TD-373). Test hd.pfs_write; hd.mount says "rw".
- **Manual pages**: sync(1), cp(1), mkdir(1), rmdir(1), ln(1), chmod(1), touch(1); rm(1), mv(1) and sh(1)'s mount
  line say what pfs allows.
- tests/pfs_test.py's small volume is 2.7 MB (was 1.3): disk/ with its manual pages needs more than its 176 inodes.
- The kernel's segment: 2 238 bytes used (16 337 free); the storage segment: 4 817 bytes (11 266 in all).
## 0.58.0 (2026-12-10)
With the merge: dd(1) and blockdev(1), the pages of the two programs step 11b added (repo.manpages asked for them).
### The hard disk: the XTA and ATA drivers, /dev/hda
Step 11b (PLAN.md, step 11's plan; docs/STORAGE.md, "The hard disk"; docs/HARDWARE.md). TD-062 paid; TD-104, TD-300 and
TD-373 in part; TD-450 to TD-454 new. The storage segment: 4 668 bytes before, 6 449 after (1 781 used; 59 087 of its
64 KB free); the kernel's segment: 19 303 bytes free before, 18 575 after (728 used).
- **The XTA driver** (`kernel/storage/xta.inc`) for the PS/2 Model 30-286's own controller: a 6-byte command block,
  the sectors by DMA channel 3 through the track buffer, IRQ 14 ending the HLT between looks at its status, three
  tries with a reset between; the geometry from the drive's IBM type (the sense block; the CMOS's byte 11h as the
  fallback) and IBM's table of types. Not testable in QEMU: the banner's line and `tools/ps2_check.py`'s new hda row
  check it on the PS/2.
- **The ATA driver** (`kernel/storage/ata.inc`) for QEMU's -hda: IDENTIFY, READ SECTORS and WRITE SECTORS by LBA28 (CHS
  without it), polled. `kernel/storage/hd.inc` picks the controller found, reads the rest of a track a miss, retries,
  and reads the MBR's partitions; `disk_write_run` writes the hard disk; `dma.inc` drives channel 3 too.
- **/dev/hda and /dev/hda1-/dev/hda4** (`kernel/fs/blk.inc`, block major 3): read and written from the position (a
  write goes to the disk at once and into the cache's copies of its sectors), a size for lseek's SEEK_END, ENXIO for a
  missing disk or partition, ENOSPC at the end. `mount /dev/hda1 /mnt pfs` mounts a volume at its partition's start,
  its size checked against the partition; /dev/mounts names it. The banner says what the controller reported
  ("hda: ATA, LBA, 900 x 15 x 17, 112 MB").
- **/bin/dd** (if, of, bs, count, skip, seek) and **/bin/blockdev** (--getsz, --getsize64), in C; ENXIO and EFBIG in
  the C runtime's strerror.
- The sound devices' kinds are a range now (NODE_SND_LAST), so a kind after them (NODE_HD, 27) is not taken for one.
- `tests/boot_test.py --hda IMAGE [--hda-write]` (QEMU's ATA disk with the PS/2's geometry); tests hd.read, hd.mount,
  hd.write, hd.errors, hd.none (`tests/hd_test.py`); link.ps2_check runs the hda row. The build of
  build/perdia_libtests.img waits for the test libraries (it could start before them).
## 0.57.0 (2026-12-10)
The manual page system (PLAN.md, "Manual pages"; CLAUDE.md's rule).
- **/bin/man** (user/bin/man.c): `man NAME`, `man SECTION NAME`, `man -k WORD`; a page a screen at a time on a terminal (Space,
  Enter, q), whole when the output is not one. Tests man.page, man.missing, man.search, man.pager.
- **The shell's `help`** points to `man`; `help NAME` of a program says "see: man NAME" (shell.help).
- **Pages written**: man(1), sh(1); wm.conf(5), rc(5), sound.conf(5), net.conf(5), motd(5), colours(5), theme(5), TZ(5),
  app(5); intro(7), desktop(7), keys(7), in disk/usr/share/man.
- **repo.manpages** (tests/man_test.py): a program of the system's /bin or an editable file of /etc without a page, or a
  page over 44 lines or 78 columns or without its sections, fails. time(1) and clocktest(1) written; `man ls` (any
  command of the shell, listed in /usr/share/man/builtins) says "see sh(1)".
- **Programs only for the tests** (PERDIA_TEST_PROGRAMS in CMakeLists.txt: badcalls, badord, chello, cmem, fbtest,
  filetest, forktest, libbad, libtest, nolib, polltest, ptrtest, ptytest, segv, spin, uitest, winflood, wintest) are in /bin of
  build/perdia_tests.img (was perdia_libtests.img) and the other test images only, not of the floppy a person gets; the 38
  tests that run one boot that image.

## 0.56.0 (2026-12-10)
### The hard disk's loaders
Step 11d (docs/BOOT.md); TD-071 paid; TD-470 to TD-473 new. The kernel's segment: 2 bytes more (the banner before a
panic); the storage segment: nothing.
- **The MBR** (`boot/mbr.asm`, 443 of its 446 bytes): moves itself to 0000:0600, finds the active partition, reads its
  boot block by the entry's LBA and the BIOS's geometry, checks 55h AAh, and jumps with DL and DS:SI; else "no active
  partition", "disk read error" or "partition not bootable".
- **The boot block and the second stage** (`boot/pfsboot.asm`, `boot/pfsload.inc`, one binary): the boot block loads
  the second stage from the boot area; the second stage checks the superblock, walks `/boot/kernel`, loads it
  (direct, indirect and double indirect blocks; holes; runs of blocks read a track at a time, split at 64 KB lines)
  to 1000:0000 and starts it with DL = 80h. Every pointer, inode number and directory entry is checked; each failure
  has its message. `boot/bios.inc`: COM1, printing, the geometry and the LBA-to-CHS sum, shared.
- **tools/mkpfs.py**: `--boot-code` (block 0 and the boot area, `pfs.write_boot_code`) and `--kernel` (to /boot/kernel).
- **The kernel** prints its banner before the panic when its root cannot be mounted ("boot drive 80h" from the disk).
- **Tests** `boot.hd_*` (tests/hdboot_test.py): a host-made disk booted with no floppy to the kernel's banner, on
  QEMU's geometry and the PS/2's; a stand-in kernel (tests/hdload.asm) of 300 blocks that checks each; and the
  loaders' messages on damaged disks.
- The test floppy with the test libraries now depends on them (a clean build failed on libbad.so).
## 0.55.0 (2026-12-10)
The manual pages (section 1) of the programs a person uses in /bin, one file each under /usr/share/man/man1: the
tools (grep, head, tail, wc, rm, mv, stat, sum, ps, kill, date, cmos, ...), the network programs, the sound programs,
the graphical applications, the diagnostics and wm(1). man(1) and sh(1) come from another branch.

## 0.54.2 (2026-12-10)
A decision (PLAN.md): the operating system is one floppy, complete and useful on its own; games, demos and extras go
on an applications disk in drive B: (1.44 MB, pfs, mounted on /apps) and on the hard disk after the install.

## 0.54.1 (2026-12-10)
A build from an empty build/ stopped at perdia_libtests.img: the test libraries (libtest.so, libbad.so) were built only
as part of no target, so nothing asked for them. The image now depends on them.

## 0.54.0 (2026-12-10)
Phase 0 of "Speed, memory and the hard disk" (PLAN.md): measuring on the PS/2 (docs/SPEED.md, new).
- **The fine clock**: `clock_gettime(CLOCK_MONOTONIC)` (call 265; libc ordinal 55; `user/include/sys.h`), the jiffies and
  the timer's latched count, to 838 ns (`pit_fine`, kernel/drivers/pit.inc); counter 0 runs in mode 2 (the rate
  generator) instead of mode 3, at the same rate. 198 bytes in the kernel's segment. `lib/usec.inc`: microseconds and
  their printing for programs.
- **/bin/time** (a command's time from fork to wait, `real 12.345 ms`; ps2_check --speed adds /dev/blkstat's reads,
  sectors and cache hits to each start) and **/bin/clocktest** (ctest `clock.fine`,
  `clock.time`).
- **The measuring window server** (`user/wm/prof.inc`, `-DPERDIA_PROFILE`; the normal /bin/wm is unchanged byte for
  byte): spans per kind of work (key, bind, pointer, flush, open, gopen, move, close, anim, bar, wall, gdraw, pass)
  with their times and the video memory bytes read and written; keys it types itself; **/bin/wmstat** to ask it, and
  the CPU's shares from /dev/procs. Both on a second floppy, **build/perdia_prof.img**.
- **`tools/ps2_check.py --speed [--save FILE]`** (`tools/ps2_speed.py`): starts, the window server's workloads and the
  idle CPU shares in one table, and as CSV; ctest `link.speed` runs it on QEMU. QEMU's run: no program spins while
  idle; with the block cache a second start reads no sector.
## 0.53.2 (2026-12-10)
A rule and a plan: everything installed on the machine has a manual page (CLAUDE.md, PLAN.md "Manual pages"):
/bin/man, pages under /usr/share/man for every program, editable file and setting, and the test-only programs moved
to the test images.

## 0.53.1 (2026-12-10)
The plan for a first-person game of perdiaOS's own (PLAN.md): programs of several segments first, then a raycaster in
Mode X, then sectors and a BSP tree; Doom's source read for its techniques, none of its code or data used. CMake no longer walks .claude/worktrees for the top level's documents
(0.51.2's filter came after the walk).

## 0.53.0 (2026-12-10)
Programs, the shell's syntax, the C runtime and small user-side debts (TD-302, 312, 320, 321, 362 paid; 196, 322, 323, 360
in part; 361 and 161 left, with their reasons; TD-410 and TD-411 new).
- **The shell**: single and double quotes, "2>", "2>>", "2>&1", pipelines of eight commands, "<< WORD" here-documents
  (user/sh/quote.inc); `rc [FILE]` runs a file's lines again and `ifexists FILE COMMAND` is a condition (user/sh/rc.inc);
  the libc's `complain` writes on descriptor 2.
- **Time zones**: the Julian-day rules (`Jn`, `n`) of a TZ; `ls -l`, `stat` and /bin/files show the zone's time; `date -s`
  takes it (`tz_unlocal`). Tests: tz.julian, tz.files_cet, tz.files_west, tz.files_window.
- **/bin/wmconf follows `source`** a line at a time (its 8 KB buffer is gone); the bar's `%I` and `%p`.
- **The C runtime**: malloc, calloc, realloc, free, errno, strerror, fprintf, fputs, puts, lseek (32-bit), exit, abs; the structures of
  calls.inc as C types (inc2h.py) and `SYS_CALL16`; test c.runtime (/bin/cmem).
- **The test libraries** (libtest.so, libbad.so) are in /lib of build/perdia_libtests.img only.
## 0.52.0 (2026-12-10)
### The storage segment and the block cache
Step 11a and phase 1a of the speed plan (PLAN.md, "Speed, memory and the hard disk"; docs/STORAGE.md); TD-103 paid in
part (the block cache). The kernel's segment: 15 963 bytes free before, 19 411 after (3 448 gained); the storage
segment is 4 668 bytes (60 868 of its 64 KB free, 16 KB kept for 11b and 11c); the kernel's tables 19 568 bytes free
before, 9 852 after.
- **The storage segment** (`kernel/storage/`, SEL_STORAGE E8h): the floppy driver and DMA, the block devices, the FAT
  reader and pfs moved out of the kernel's segment into a code segment of the kernel's own, assembled with the
  kernel as the section `.storage`, placed in a block of its own at start (above 1 MB first), reached through an
  entry table (`STORAGE name`) and calling back through gates (`KCALL name`); its variables stay in the kernel's data.
  `repo.asm_conventions` refuses a near call across, and a table of the segment read without CS:.
- **The block cache** (`kernel/storage/bcache.inc`): buffers of 1 KB in a block of the memory map (owner "block
  cache"), each 64 reached through a descriptor; a hash by drive and sector, least recently used replacement, valid
  and dirty flags, `bcache_flush` and `bcache_write_back` ready for 11c. A third of extended memory, at most 1 MB:
  1024 buffers on 4 MB, 320 on 2 MB, 32 in conventional memory on 1 MB. Every read goes through it: the FAT reader's
  copy of the FAT (4.5 KB) and its last sector, and pfs's 4 buffers, are gone.
- **Whole-track reads**: a miss reads from the block to the end of its cylinder in one READ DATA (multi-track), into
  an 18 KB track buffer in the kernel's tables (one 64 KB page: no DMA boundary crossed), and the cache keeps every
  block; /bin/wm read cold is 6 commands instead of 62, read again none.
- **The counts**: /dev/blkstat (minor 246) and `/bin/blkstat` (C): hits, misses, reads, sectors, buffers;
  `/bin/sum` (C), BSD's checksum; tools/ps2_check.py's `cache` row times /bin/wm read cold and warm.
- **execve** asks for a switch on its way back to ring 3: the new program starts after the processes that are
  runnable (a program found in the cache had started within its quantum, and `ps` saw the window server and the
  shells it had woken still runnable). **The window server** reads what a window's program wrote before it ended
  before it writes "[press a key to close]" (`term_read_one`, user/wm/term.inc).
- **Memory**: the map is made before the disks start (pm_main); `mem_alloc_high` (above 1 MB first); /bin/memmap names
  the storage segment and the block cache.
- **Tests**: `storage.counts`, `storage.track` (tests/storage_test.py), `storage.size_1mb`, `_2mb`, `_4mb`; `pfs.cache`
  runs on 1 MB; `mem.map` shows the two new blocks; kernel.layout checks the storage segment.

## 0.51.3 (2026-12-10)
PLAN.md has a section "Not goals": limits with no end (other keyboard layouts, MIDI, the network stack's protocol limits,
an FPU emulator, exact decimal rounding, window rules by regular expression, more libui widgets, a wallpaper picture,
other Sound Blaster settings) are recorded there as out of scope. TD-032, 192, 212, 240 and 243 are deleted; TD-175,
194, 200 and 221 keep only what a user would notice.

## 0.51.2 (2026-12-10)
CMakeLists.txt: the list of sources for the IDE no longer takes in the other branches' working copies under
.claude/worktrees (each made CMake configure again when it changed).

## 0.51.1 (2026-12-10)
TECH_DEBT.md put right after the merge of debt/wmconf, which had taken older rows from its branch: TD-085, TD-172 and
TD-180 (paid by debt/memory and debt/apps) were back, and about 25 rows had their earlier text. The table is now the
one before that merge, less the entries debt/wmconf paid, with its rewritten entries and TD-320 to TD-323.

## 0.51.0 (2026-12-10)
The window server's configuration, the bar, the themes and time zones (TD-050, 051, 090, 094, 121, 171, 210, 213, 264
paid; 092, 093, 175, 182, 211, 212, 265 in part; 052 left, with its reason).
- **The configuration is read a line at a time** (`lib/conf.inc`: `conf_begin`, `conf_feed`, `conf_end`, `conf_enter`, `conf_leave`;
  `user/wm/config_read.inc`): any length of file, 6 KB less in the server's segment (it is 50 KB of its 64 KB: text
  34 636, data 146, bss 12 620, stack 3 072; the kernel gained 104 bytes, 19 974 free); `source` is read in the line's
  place and nests; a gradient colour is read as its first colour; `exec-once`; the Hyprland keywords with no use here
  are errors that name them; the commands of `exec` binds in 1 KB, 8 words each.
- **`/bin/wmconf`**: warnings for numbers held to a range and settings not used, `-e` for the errors and warnings
  alone; the `showconfig` dispatcher (Alt+E) shows them in a window.
- **Time zones**: `/etc/TZ` in POSIX's form (`lib/tz.inc`), for `date`, the bar and `/bin/clock`.
- **The bar**: a compact bar when the title has no room, dots for a cut title, formats for the date and the clock
  (`bar:date_format`, `bar:clock_format`); each terminal keeps its program's name for its title bar.
- **Rules** `class:` and `title:` for terminal windows; **libwin's `win_theme`** (ordinal 6; `WIN_THEME_SET` and
  `WIN_THEME_GET` on /dev/win); `tests/boot_test.py --config` reads the wallpaper and the theme of the configuration a
  test names.

## 0.50.1 (2026-12-10)
The window server ended with a general protection fault (#GP at 0007:1E65) on the PS/2 when a terminal scrolled
(`cat readme.txt` in a window): `vt_scroll` moved the rows' spans with ES still on the terminal's grid segment, not
the server's data. Since 0.50.0 the grids' segment has the size asked for, so the PS/2's 286 stopped the write at its
limit; before, it went unseen into the grids' segment. QEMU does not check data segment limits (TD-390).

## 0.50.0 (2026-12-10)
### Memory given by size
Memory is given in blocks of just the size asked for, in units of 256 bytes, from a memory map with an owner for
every block (docs/PROCESSES.md, "Memory"); TD-080 paid in part, TD-017, TD-085, TD-130, TD-131 and TD-180 paid.
The kernel's segment: 17 217 bytes free before (main at 0.48.0), 15 963 after (1 254 used).
- **The map** (`kernel/proc/mem.inc`): records of first unit, size and owner covering all of memory from 0; the fixed
  regions (vectors and tty1's grid, the kernel, the process area, the kernel's tables, video memory and the ROMs)
  made from the constants kernel.layout checks; first fit, free neighbours merged, blocks resized in place.
  /dev/memmap gives it and `/bin/memmap` prints it; /dev/procs gives each process's KB (`procinfo_t.mem`), sysinfo
  the libraries' memory (`sharedram`); free has a "Shared" line; btop's MEM column and Libs meter use them.
- **Processes**: a process is a block of its image's size (/bin/true 3.25 KB, not 64); fork copies the block,
  execve resizes it (or takes a new one), exit gives it back. **brk** (45; `kernel/syscall/sys_brk.inc`) grows or
  shrinks a program's segment, moving the block when it must; `brk` in the C library. The executable's header is
  unchanged: every program built before loads as it is.
- **Libraries** (docs/LIBRARIES.md): each in a block of its own; the table has eight entries; **instance data** as
  OS/2's: a library's .data and .bss are copied into each importing process (LDT entry 10 + n, the selector in the
  library's header); the shared libc has stdout's error indicator (`ferror_stdout` 53, `clearerr_stdout` 54).
  /lib/libtest.so (instance data, the fifth library loaded at once) and /lib/libbad.so (an import that fails), with
  /bin/libtest and /bin/libbad, for the tests.
- **The window server**: FBIOMEM gives the size asked (the grids' 33 664 bytes); on 1 MB the server, seven terminal
  windows and their shells fit with 194 KB to spare (docs/GUI.md). LDT selectors moved: the framebuffer's are 97h and
  9Fh (were 37h, 3Fh); GDT: SEL_COPY 60h, the LDTs from 68h.
- **Tests**: every test on 2 MB unless it says `--memory 1`; boot_test's `--same` (the same text as before) and
  `--kernel-map` (tty1's grid and the server's grids found from the kernel's symbols); new: `shell.free_2mb`,
  `mem.brk`, `mem.map`, `lib.instance`, `wm.memory_1mb` (/bin/memtest, /bin/memmap, /bin/libtest).

## 0.49.0 (2026-12-10)
Programs and libraries in user/ (TD-123, TD-152, TD-172, TD-193, TD-195, TD-200 to TD-203): no kernel and no window
server code.
- **libgfx and libwin** import libc (and libwin libgfx) instead of their own int 80h wrappers (TD-172); libgfx has
  one new entry point, `gfx_send` (ordinal 10).
- **The launcher** matches the filter against names, comments and categories, and ends a cut name or comment with
  "..." (TD-123); an app_t has a category.
- **YMODEM** (TD-152): `rx DIR` takes every file of a batch, `tx a b c` sends several, `tx` sends a block of 1024
  that failed three tries as eight of 128; tools/perdia_link.py has `put_many` and `get_many`.
- **libsnd** (TD-193, TD-195): 16-bit and stereo .wav files are converted to 8-bit mono for a card that does not play
  them; `beep`'s system sounds are sampled sounds on the card (/usr/share/sounds/system) with the speaker as the
  fallback, and /etc/sound.conf can ask for the tones.
- **libui** (TD-200, TD-201): UI_HIDDEN, `ui_message` (ordinal 11), UI_EV_EDGE, and the dragging of a list's scroll bar.
- **Files** (TD-203): 160 entries, names of 63 characters, a text wrapped and read a window of 8 KB at a time (lseek), an
  Arguments field (F2), copy into /tmp (F5), delete and rename (F6).
- **Settings** (TD-202): opens with the values of the configuration file in use; Apply writes a copy of it with its
  five settings replaced, so the binds and rules are kept.
- Tests: launch.match, link.batch, link.split, sound.convert16, sound.convert_stereo, sound.system_card,
  sound.system_tones, sound.system_no_card, ui.drag, ui.message, ui.hidden, files.many, files.args, settings.read;
  boot_test's `--mouse` values with a leading dash are passed as `--mouse=-20,-94` (Python 3.14's argparse refused them).
## 0.48.2 (2026-12-10)
Step 11's plan widened (PLAN.md): the installed system writes its disk. The drivers, the block cache and pfs (read and
written) go in a code segment of the kernel's own, the storage segment; fsck runs on the machine.

## 0.48.1 (2026-12-10)
`.clangd` and `compile_flags.txt`: clangd, the C language server some editors run, reads the C programs with
perdiaOS's own headers, Watcom's `__far` and `#pragma aux` set aside, so an editor shows no false errors (docs/C.md).

## 0.48.0 (2026-12-10)
### Open files counted, pipes and redirections
- **One table of open files for the system** (`kernel/fs/files.inc`; TD-081 paid): OFILE_MAX (44) entries of a node,
  a position, open's flags and a reference count; each process's descriptors point into it. fork, `dup` (41) and
  `dup2` (63) share an open file (and its position), close counts down, and the LAST close runs the device's close
  hook (`dev_close`). ENFILE (23) when the table is full. A process's view of the files shrank from 564 to 312 bytes.
- **What an open file holds belongs to it**, not to the pid that opened it: /dev/ttyS0 (TD-150's part), a
  pseudo-terminal's master (TD-178's part), a window (TD-176's part: `win_close`, WIN_CLOSED), a socket and the
  network server's descriptor (TD-220's part), /dev/eth0, /dev/mouse, /dev/dsp; /dev/fb0's last close frees the
  owner's mapping even when a forked copy closes last.
- **Pipes** (`kernel/fs/pipe.inc`): `pipe` (42), 8 rings of 512 bytes in the kernel's tables; the end of the file
  once the writers are gone, SIGPIPE (13) and EPIPE once the readers are; poll sees a read end; fstat says S_IFIFO.
- **lseek** (19; TD-028 paid): SEEK_SET, SEEK_CUR, SEEK_END on FAT, pfs and /tmp files, /dev/nvram, /dev/rtc,
  /dev/procs, the block devices and directories; the offset in DX:CX and whence in SI, the position back in DX:AX;
  ESPIPE (29) on terminals, pipes and sockets.
- **/dev/fd0 and /dev/fd1 read the disk** (`dev_blk_read`; TD-101 paid), a sector at a time from the position.
- **/tmp** (TD-151 in part): `unlink` (10), `rename` (38; EXDEV, 18, outside /tmp), O_APPEND, writes past the
  end leave zeros, times from the clock; a file unlinked while open lives until its last close. `cd /tmp` works.
- **/dev/mounts** (TD-102 paid): the mounts as Linux's /proc/mounts; "mount" alone shows it.
- **fchdir** (133) and the current directory spelled as the directories' entries spell it (TD-030 paid): "cd ETC"
  gives "/etc"; through a symbolic link the text stays as given.
- **execve runs one process at a time** (`exec_busy`): a pipeline's children start together and execve's state is
  global; a process ending meanwhile no longer forgets the libraries an execve has loaded (`exec_collect`).
- **The shell**: "<", ">", ">>" anywhere among a command's words, and "|" between up to four commands, all in one
  process group; built-in commands run in a child in a pipeline, and in the shell with their redirections around
  them; `cat` with no file copies its standard input. New programs: `wc`, `grep` (a fixed string), `head`, `rm`,
  `mv`, and `filetest` for the short check. Files closes its own descriptors in a started program's child; the
  window server's terminals open their terminal once and dup it.
- **Tests**: `fs.open_files`, `shell.pipes`, `shell.redirect`, `pfs.mounts`; `exec.badcalls` checks ENAMETOOLONG
  (TD-011 paid), `shell.cd` the spelling and /tmp. New debts TD-300 to TD-303. The kernel's segment: 20 078 bytes
  free before, 17 217 after (2 861 used; the kernel's tables 4 096 bytes more, the pipes' rings); the window server: 51 115 bytes of its segment before, 51 127 after.
## 0.47.0 (2026-12-10)
### Programs in C
User programs may be written in C, compiled with Open Watcom v2 for the 286 (PLAN.md, "The language"; docs/C.md);
the kernel, the boot code, the drivers and the window server stay in NASM. No kernel code changed: execve loads a C
program as any other.
- **The build** (`cmake/c.cmake`, included by CMakeLists.txt): each `user/bin/<name>.c` is compiled by wcc (`-2 -ms
  -s -zl -zls -os -w4 -we`), linked by wlink into a raw image of one 64 KB segment (`_TEXT` first in DGROUP, so
  code and data share offsets) and made a PEX file by `tools/mkpex.py`, which writes the header from the linker's
  map and the import table from the objects' `import_<routine>` symbols. Open Watcom is found in `$WATCOM` or
  /opt/watcom; without it cmake stops and says so.
- **The runtime** (`user/crt/`): the start-up (argc, argv and envp into main, its result the exit status), the
  32-bit multiply and divide helpers wcc calls (`__U4M`, `__I4M`, `__U4D`, `__I4D`), strings and printf, in a
  static library; Watcom's own library is never linked.
- **The headers** (`user/include/`): the system calls as `#pragma aux` INT 80h sequences (`sys.h`), routines of
  /lib/libc.so called through their import pointers with CF as -1 (`libc_so.h`), `string.h`, `stdio.h`, and the
  kernel's constants made from calls.inc and errno.inc by `tools/inc2h.py`.
- **/bin/chello**, the pilot: its arguments, puts and put_udec32 from libc.so, 32-bit arithmetic, exit status 40 +
  argc. 1,952 bytes; the same program as /bin/hello in C with libc.so's routines is 216 bytes against 200.
- **Tests:** `exec.c_hello` (QEMU), `repo.c_pex` (a C program's header and import table against the linker's map);
  `repo.asm_conventions` checks that C files open with their job, `repo.sizes` counts C and CMake files.
- **Debts:** TD-360 to TD-363.
## 0.46.1 (2026-12-10)
The plan for speed, memory and the hard disk (PLAN.md, "Speed, memory and the hard disk"): measure on the PS/2 first;
track reads and a block cache in extended memory; the window server's response; drawing through the latches and the
VGA's spare memory; moving graphics for programs (Mode X, page flipping, blit, shared buffers); step 11's plan (XTA
and ATA drivers, the loaders, an installer in C). The PS/2 in 86Box has 4 MB (`mem_size = 4096`; docs/HARDWARE.md).

## 0.46.0 (2026-12-10)
Host tools and tests only: no kernel or window-server code changed, and the normal kernel has no new bytes.
- **fsck_pfs.py repairs three more problems** (TD-070 paid; docs/PFS.md, "Checking: fsck"): a block held by two files
  stays with the first and the other gets a copy (an indirect block is copied with what it holds); a hole in a
  directory is filled with a new block of no entries (the first block gets "." and ".."); a directory that does not
  start with "." and ".." gets them written over its first 16 bytes, and the entries overwritten go to /lost+found.
  Each has a test image damaged on purpose (`pfs.fsck`: duplicate, duplicate-tables, hole, hole-first, dots,
  dots-lost).
- **A copy of the pfs superblock** (TD-072, the tool side; docs/PFS.md, "The superblock's copy"): `mkpfs` keeps the
  partition's last block for it (new superblock field `backup_block` at byte 96, which was zero; the version stays 1 and
  no features bit is set, so the kernel's driver mounts old and new images alike; `--no-backup` makes none),
  `fsck_pfs.py` compares it with block 1, writes it again in a repair, and `--superblock` reads the file system
  through it when block 1 is damaged. Test: `pfs.backup`. The kernel (read-only) does not write the copy: TD-072 stays
  for that.
- **The clock's binary and 12-hour modes are tested** (TD-025 paid): a kernel built with PERDIA_TEST_RTC_BINARY sets
  register B to binary and 12 hours in `cmos_init` (`kernel/drivers/cmos.inc`; no bytes in the normal kernel) and
  `rtc.binary12` sets and reads the time in both halves of the day, at noon and at midnight, and across both.
- **tools/ps2_check.py**: every check of a booted machine that needs no hands, over the serial link (paced for the PS/2
  in 86Box), printed as a table: uname, fetch, segv limit and lib, fptest and fcalc, mixer, play -n, mousetest, netd
  and ping, a timed put and get, and the window server's mandel, btop and demo timed (docs/LINK.md). It pays no debt by
  itself: the "Paying it" of TD-061, 132, 153, 190, 222, 231, 241, 251 and 262 now name it. Test: `link.ps2_check`
  (against QEMU).
## 0.45.0 (2026-12-10)
The floating-point library, mandel and fcalc (TD-245 paid; TD-243 and TD-244 part paid). No kernel code.
- **libm** (`user/libm/math.inc`): `fp_atan` from FPATAN, kept within the 8087's range (0 <= y < x) by taking 1/t
  past 1; `fp_asin` and `fp_acos` built on it; `fp_pow` gives 0^0 = 1 and 0 to a negative power infinity. Decided:
  the decimal text stays not correctly rounded (TD-243 rewritten to that).
- **fcalc**: `asin`, `acos`, `atan`; `ans`; variables (`x = 2 * pi`, 16 of them, names of up to 8 characters);
  hexadecimal read (`0x1F`) and written (`hex 255` gives `0xFF`); `-f FILE`; input read in reads of 128
  characters and cut into lines (a line too long is reported); "fcalc: unknown name: y"; the manifest
  `/usr/share/apps/fcalc.app` ("FPU calc", terminal = true), so the launcher lists 17 applications.
- **mandel**: fixed point counts an escape as the FPU does (an overflow is the next step's escape), so both draw the
  same bands; `poll` and `times` come from libc.
- **libc**: `poll` (ordinal 51) and `times` (ordinal 52, written `$times` in NASM, whose TIMES is a keyword).
- **tests/boot_test.py**: `--pixel-text` looks first where a text was last found on its line, gives up on an x at
  the first pixel that shows no text, and works each colour out once: `fpu.mandel` takes about 6 s (14 s before).
  New test `fpu.fcalc_names`; `mandel.draw` and `fpu.mandel_none` expect the FPU's band in fixed point;
  `launch.console` and `launch.window` look for "FPU calc".

## 0.44.1 (2026-12-08)
README.md brought up to the system as it is: floating windows, the pointer, the bar and the wallpaper, themes, libui
and its applications, the 287, sound and the network, in its text, its keys, its tables and its pictures. Every
picture made by tools/capture_media.py is made again, and docs/media/shots.cfg has three new ones (`apps`,
`settings`, `theme`); it types into the focused window with the keyboard where it sent to COM1. The two pictures
taken on the PS/2 are 0.32.1's and say so.

## 0.44.0 (2026-12-07)
### The pointer in the window server
The pointer in the window server (docs/GUI.md, "The pointer"; TD-252 paid), on main's 0.43.1 (the mouse's kernel
side). The server is 51 KB of its 64 KB segment; the kernel gained 20 bytes more (20 078 free).
- **The arrow** (`user/wm/cursor.inc`): 12 x 16 pixels, drawn with save-under in the 256 bytes a plane kept for it
  off the screen; every driver routine that writes or copies video memory takes it off first when it is in the
  way, and the loop puts it back before it sleeps. No arrow until the mouse is first used, none without a mouse.
- **What the mouse does** (`user/wm/pointer.inc`): /dev/mouse in the server's poll; a click focuses (and raises a
  floating window); a floating window is dragged by its title bar, resized by its bottom-right corner, closed by
  its close mark, a drag shown as an XOR outline and applied at the release; Hyprland's `bindm` (TD-051), the
  buttons' names `mouse:272` to `274` (TD-052) and the dispatchers `movewindow` and `resizewindow` (the
  defaults: Alt with the left and the right button); a click on a workspace's number in the bar, the wheel over
  the bar; `input:accel_profile` (adaptive: a fast movement goes two or three times as far; flat) and
  `input:follow_mouse`.
- **Programs**: WIN_EV_POINTER to the graphical window under the pointer, with a grab from a press to the last
  release, so libui's buttons, toggles and lists work with the mouse (calc, settings, files); the wheel as the
  keys Down and Up. A terminal's program that asks (`ESC [ ? 1000 h`) is told a left click's cell: a click on a
  line of the launcher runs that application.
- **The kernel**: `ioctl(fb, FBIOGMODS)` gives the screen's owner the modifiers held now; the console's ANSI
  reader reads `ESC [ ?` sequences to their end instead of printing them.
- Measured at a 286's pace: a movement of the pointer costs the server 1.7 ms; `cat` of a 256-line file under a
  moving pointer 1.82 s against 1.63 s. Tests: `wm.pointer`, `wm.pointer_follow`, `wm.pointer_float`,
  `wm.pointer_events`, `calc.pointer`, `settings.pointer`, `files.pointer`. Debt TD-266.

### Floating windows, the launcher, shadows, title bars, animations
The window server's new look, part 2 (docs/GUI.md, "Floating windows", "Animation within a 286's budget"):
floating windows with shadows and title bars, Alt+R as a floating launcher that starts applications in windows
of their own, animations as XOR outlines played by the clock, and the bar's network and volume modules. The
server is 49 KB of its 64 KB segment (40 KB before); the kernel gained 32 bytes (21 392 free). Measured with
`tools/wm_bench.py` at a 286's pace, before and after: the fast tour 65.5 s and 65.9 s, `cat` of a 256-line file
1.63 s both, a typed key to its character 3.9 ms both.
- **Floating windows** (`user/wm/float.inc`, `float_keys.inc`): a window may float over the tiles, in no tree,
  in the middle unless moved, in an order of its own (the focused one on top). Dispatchers `togglefloating`
  (Alt+V), `centerwindow` (Alt+C), `moveactive` and `resizeactive` (Alt+Ctrl and Alt+Ctrl+Shift with the
  arrows), `cyclenext` (Alt+N); exec rules and window rules `float`, `size W H`, `center` and `notitle`
  (`lib/conf_wm_rules.inc`; every window rule that names a class counts; TD-175 partly paid). Each workspace
  remembers its tile focused last: a new tile splits that one.
- **Drawing under them** (`user/wm/occlude.inc`): whatever draws a window leaves out the floating windows above
  it: fills are cut into the pieces round them, cells and bitmaps drawn a run at a time, a terminal under one no
  longer scrolls by copying pixels, its cursor is not drawn under one.
- **What they uncover** is repaired piece by piece (`wm_repair`), or put back from a **save-under** copy in
  video memory off the screen (`user/wm/saveunder.inc`: C600h-FEFFh; the launcher fits it), with no expose sent
  to the programs underneath.
- **Shadows and title bars** (`user/wm/shadow.inc`, `decor.inc`): a dithered shadow right of and under a
  floating window, laid again over whatever is drawn through it; a title bar with the window's title and a close
  mark (glyph 87h), in the accent on the focused window. Settings `decoration:drop_shadow`, `shadow_offset`,
  `titlebar`. `wm_hit` names the window and its part at a pixel, for the pointer.
- **The launcher** (`user/bin/launch.asm`, `user/launch/screen.inc`): a floating window with a search field, a
  dot in each application's category's colour and the chosen line a pill (glyphs 88h-8Ah). It asks the window
  server to start the application (`ioctl VT_WMSPAWN`, WIN_MSG_SPAWN: `user/wm/spawn.inc`) and ends: its window
  closes and the application opens as a window of its own. Manifests may say `float = true` and `size = WxH`
  (calc and settings do).
- **Animations** (`user/wm/anim.inc`): outlines XORed into the picture (drawn twice, they are gone), for a
  duration by the clock, as many frames as the machine draws; a key ends one at once. Windows grow open and
  shrink closed, tiles glide to their new places, the launcher pops in; a workspace switch pushes the picture
  out sideways when the machine's video memory was measured fast enough, else outlines slide in. Hyprland's
  `animation = NAME, ONOFF, SPEED` lines.
- **The bar** (`user/wm/modules_dev.inc`): modules `network` (` .15` or ` off`, from /dev/net's state line) and
  `volume` (from /dev/mixer; left out without the card), for `bar:modules`.
- Tests: `wm.float`, `wm.float_toggle`, `wm.float_rule`, `wm.float_plain`, `launch.float`, `wm.animations`,
  `wm.bar_devices`, `wm.bar_devices_none`; `tests/boot_test.py --qemu-arg`. Debts TD-260 to TD-265.

## 0.43.1 (2026-12-07)
/bin/mandel draws with all the CPU the machine gives it (docs/PROGRAMS.md, "mandel"; user/mandel/pace.inc, new).
It did one slice of work for each timer event, one a jiffy: a machine faster than a 286 slept between its slices
(QEMU at full speed was idle 96 to 100 % of the time while drawing), and the FPU's budget of steps, doubled past
its largest value, wrapped to 0 and left one row a slice: nine seconds a picture, 102 s for the test `fpu.mandel`.
Now the slices follow each other, the program looking between two of them whether an event waits (`poll` with no
wait), with no timer; an FPU slice is timed with `times` and its budget kept between 128 and 32 768 steps; a
slice may end inside a row, so a long row no longer holds the keys (that part of TD-244 is paid). The pictures
are the same to the pixel. Measured (`tools/mandel_bench.py`, new): at QEMU's full speed the whole set on the FPU
0.13 to 1.73 pictures a second, in fixed point 1.09 to 2.36, the FPU's deep zooms 0.12 to 3.04; at a 286's pace
(`--slow`) the same times as before within 3 %, q answered in about 0.1 s (0.18 s the longest seen). The test
`fpu.mandel` waits for 10 status texts instead of 19 (the same proofs: both arithmetics agree, the hand-over at
x64 and x128, x2^17, the way back) and takes 14 s; `mandel.draw` 6 s (from 11).

## 0.43.0 (2026-12-07)
The mouse, the kernel's side (step 13; docs/MOUSE.md). The kernel's segment: 846 bytes.
- **The driver** (kernel/drivers/mouse.inc): the 8042's second port switched on, the mouse reset and set up (60
  packets a second, 8 counts a millimetre), the IntelliMouse's wheel when the mouse answers the knock, IRQ 12,
  packets put together a byte at a time with resynchronisation (the first byte's bit 3, a pause of 30 ms). With no
  mouse the port is switched off again and nothing else changes. One handler, `kbc_irq` (kernel/drivers/kbd.inc),
  now serves IRQ 1 and IRQ 12 and gives each byte to the driver the controller's status names.
- **/dev/mouse** (kernel/fs/mouse.inc): Linux's /dev/input/mice packets (4 bytes: buttons, dx, dy, wheel) and
  device number. Movement adds up between reads; changes of buttons are kept apart in a ring of 8, with their
  movement; poll says when a packet waits; the mouse's interrupt wakes the reader and hands it the CPU at once.
  One reader; ENODEV without a mouse.
- **Pointer events**: `WIN_EV_POINTER` (8: x, y, the buttons held) in kernel/syscall/win_format.inc; in a window's
  queue a movement replaces the unread movement before it, a change of buttons never. libui's constants are now
  /dev/win's; /bin/wintest and /bin/uitest report the event.
- **/bin/mousetest** (the packets as text; -b, -k, -q) and **/bin/ptrtest** (the relay's test, itself the server).
  A program whose name is longer than 8 characters keeps its case on the floppy (a long name).
- **Tests**: `boot_test.py --mouse DX,DY[,BUTTONS[,WHEEL]][*N]` (QMP's input-send-event); mouse.device, mouse.sums,
  mouse.none and mouse.no_wheel (kernels built with -DPERDIA_TEST_NO_MOUSE and -DPERDIA_TEST_NO_WHEEL),
  mouse.text_console, mouse.relay, mouse.slow_cpu.
- The 86Box machine's mouse has a wheel (`[PS/2 Mouse] buttons = 4`); docs/HARDWARE.md, "Mouse". TD-201 narrowed;
  TD-250 to TD-252 are the gaps (no hot-plug; 86Box not yet run; the window server has no pointer yet).

## 0.42.0 (2026-12-07)
The floating-point unit (docs/PROCESSES.md, "The FPU"; docs/HARDWARE.md, "The floating-point unit"). **The kernel**
(kernel/proc/fpu.inc, new) finds the 80287 at start (FNINIT, FNSTSW, FNSTCW; "fpu: present" or "fpu: none" after the
banner; sysinfo's new `fpu` byte for programs), sets the machine status word (MP with an FPU; EM without, so an FPU
instruction ends the program with SIGILL instead of computing rubbish) and switches the FPU's state **lazily**: a
task switch only sets TS, and the first FPU instruction of a process that is not the FPU's owner traps (#NM): the
owner's 94 bytes are saved (FNSAVE) into its area in the process area, outside the kernel's 64 KB, and the running
process's loaded (FRSTOR; FNINIT the first time). fork copies the state, exit and execve drop it. An FPU error
that is not masked arrives through IRQ 13 on an AT (port F0h's latch; #MF where a CPU has it) and ends the FPU's
owner with SIGFPE. TD-063 is paid. **user/libm** (new, a static library): is there an FPU, exp, ln, powers, sine
and cosine through FPTAN and FPREM (the 8087's instructions only: the assembler holds each file to its cpu line),
numbers as text through FBSTP (decimals or significant digits, scientific form) and read back. **/bin/fcalc**
(new): a line calculator with real numbers (+ - * / ^, parentheses, sqrt sin cos tan ln exp abs, pi, e), a
recursive descent parser that keeps waiting values on the CPU's stack. **/bin/mandel** draws on the FPU where fixed
point's 13 bits end (to x2^40; f: at every zoom), fixed point staying the faster default and the only way without
an FPU; its status text says "fixed" or "FPU"; FPU slices are paced by the measured time of the last one.
**/bin/fptest** (new) checks all of it. /bin/fetch shows ", FPU" after the CPU; /bin/cmos asks the kernel instead
of probing. Tests: 7 new (`fpu.*`), one of them under tests/boot_test.py's `--slow` (QEMU at about a 286's speed), and a
fourth image, build/perdia_nofpu.img, whose kernel (-DPERDIA_NO_FPU) behaves as on a machine with no FPU. The
kernel's segment: 448 bytes used (20 976 free beyond the stack, from 21 424); the process area holds 1 504 bytes
more. New debts: TD-240 to TD-245 (no emulator; not yet run on the PS/2's 287XL in 86Box).
## 0.41.0 (2026-12-07)
The window server made fluid (docs/GUI.md, "Speed"): it waits for nothing when there is work, draws nothing that is
on the screen already, and programs the VGA as seldom as the picture allows. Measured in QEMU at a 286's pace
(`tools/wm_bench.py`, `-icount shift=8,align=on`), 0.36.1 against this (with 0.37.0's wallpaper and bar): `cat` of a
256-line file in a window 5.39 s to 1.62 s (the server's CPU time 4.76 s to 0.59 s); the workspace drawn whole
140 ms to 34 ms; a typed key to its character in the window 13.4 ms to 4.0 ms (median), and 62.9 ms to 4.5 ms while
another program keeps the CPU busy; the fast tour's server time 7.8 s to 4.7 s.
- **Waiting (TD-173, paid).** The kernel has `poll` (168, Linux's: kernel/syscall/sys_poll.inc) over /dev/fb0,
  /dev/win, pseudo-terminals' masters, terminals and /dev/procs (readable once after each change of the processes,
  `proc_changed`), and timed sleeps (`proc_sleep_timed`): the server sleeps in poll and is woken by whoever has
  something for it; a /dev/win reader sleeps on its window's channel, not at every tick; the writers waiting for
  room in the windows' ring have a channel of their own. `sched_hand_to` now also follows a key (to the screen's
  owner), a master's write (to the terminal's reader) and a terminal's first output byte (to its master's owner,
  once a jiffy). `ioctl WIN_WAIT` is gone. The pseudo-terminals' rings are 1 KB (512 bytes).
- **Scrolling (TD-043, paid).** Terminals note what changed (a span of columns a row, the rows scrolled) and are
  flushed once per batch of output: one move of the pixels for all the rows scrolled, the changed spans drawn a
  row at a time, the whole terminal drawn instead when half its rows are new; plain text is written a run at a
  time. Flushes are paced by what they cost (jump scroll).
- **The VGA.** Fills in write mode 3 (no bit mask writes), opaque text in one pass with runs of blanks filled,
  rows of cells in one call, the write mode and set/reset registers cached (user/wm/vga.inc). No glyph cache in
  off-screen video memory (reasoned there); docs/GUI.md has the map of off-screen video memory, all of it free.
- **Flicker (TD-174, part paid).** Windows that stay where they are keep their pixels; the background is painted
  only in the gaps (user/wm/region.inc: the wallpaper, a rectangle at a time); a terminal is never cleared; `wm_repair`
  draws a damaged rectangle again. WIN_EV_EXPOSE names the damaged part (a = x, b = y, c = its size in units of 8
  pixels; c = 0: everything); the inside's size comes with WIN_EV_RESIZE alone. libwin: `win_t.ex`, `.ey`, `.ew`,
  `.eh`, and `win_invalidate` (ordinal 5). Programs that draw everything at each expose work unchanged.
- **New requests**: WIN_REQ_INVALIDATE (7: clear a rectangle and expose it) and WIN_REQ_BITMAP (8: a picture of one
  bit a pixel, two colours, opaque).
- New: /bin/polltest; `tools/wm_bench.py`; tests/boot_test.py's `--slow`, `--tty-pixels`, `--no-expect`. Tests:
  `sys.poll`, `wm.jump_scroll`, `wm.partial_expose`, `wm.no_flicker` (it fails on 0.36.1's server). /bin/wintest
  reports its exposes, draws a bitmap and invalidates a part on "i".
- **With the look, libui and the network** (0.37.0 to 0.40.0): the wallpaper's painting goes through the driver's
  cached registers and leaves the bit mask and the map mask as the driver keeps them (it assumed write mode 0 and
  put every register back after each piece); the gaps and `wm_repair` paint it by `wallpaper_paint`, and a
  damaged bar is drawn whole (`wm_bar_stale`). The bar's modules are looked at when the poll's timeout says a
  second has passed, with one reading of /dev/procs for them and for the windows. libui marks only the widgets in
  an expose's part (`ui_mark_part`) and takes the window's size from libwin as before. poll calls the sound
  devices and the network's always ready, as Linux does for a driver with no poll (TD-230). The scheduler's round
  goes on from the process it chose last, not from one handed the CPU (`sched_round`), so a program and the
  window server handing the CPU to each other cannot keep /bin/netd from its turn. The tests' colours follow
  the palette's ANSI order.
- The kernel's segment: 600 bytes used (22 024 free before, 21 424 after); its tables 3 584 bytes more (the rings).
- Left (TECH_DEBT.md): TD-230 (poll's limits), TD-231 (not measured on a real VGA; the grid's scroll; the kernel's
  console, TD-031), TD-174's rest (requests copied twice, no blit).

## 0.40.0 (2026-12-07)
Networking (docs/NETWORK.md). **The kernel** drives an NE2000 ISA card at 300h, IRQ 9
(`kernel/drivers/ne2000.inc`: probe and reset, the station address from the PROM, the receive ring with its
interrupt, transmit, the DP8390's overflow procedure) and gives its raw Ethernet frames to one program through
`/dev/eth0` (`kernel/fs/eth.inc`: read sleeps until the card's interrupt; frames go between the card's memory and
the caller's buffer directly); with no card everything gives ENODEV. `/dev/net` (`kernel/fs/net.inc`) is a relay
between programs' sockets and the stack, a rendezvous with one record per socket; read before any request it gives
the stack's state line (`up 10.0.2.15`, `down`). **The TCP/IP stack is a program, `/bin/netd`** (`user/netd/`): ARP,
IPv4 (no fragments), ICMP, UDP, a DHCP client, TCP (active and passive open, retransmission, a 2 KB window), and
the sockets; `/etc/net.conf` chooses DHCP or a fixed address. **For programs**: `user/libnet/` (BSD's socket calls
over /dev/net, the DNS resolver, addresses as text; a static library) and eleven errno values of Linux's; the tools
`ifconfig`, `ping`, `host`, `wget` (HTTP/1.0 GET into /tmp) and `nc`. The kernel's part takes 2 278 bytes of
its segment (23 922 free beyond the stack) and 8 KB of its tables. Eleven tests (`net.*`, tests/net_test.py: QEMU's
user-mode network and servers on the host's loopback, no real network; one at a 286's speed). The NE2000 is added
to the PS/2's 86Box machine and to `tools/run-qemu.sh --net`; not yet run in 86Box (TD-222). Also: fstat on
/dev/ptmx and /dev/fb0 now reports a device (every node kind from /dev/win's on is one).

## 0.39.0 (2026-12-07)
The widget library and the first applications written with it (docs/APPLICATIONS.md, "Writing a libui program").
- **/lib/libui.so** (user/libui/, 3 213 bytes): a window described by a static widget table in the program: label,
  button, toggle, field (line editing), list (selection, scrolling, a scroll bar), meter, rule and space, in
  columns and rows that fill a tile of any size; Tab, Shift+Tab and the arrows move the focus, drawn in the accent
  colour; only the widget that changed is drawn, as whole text cells, so nothing flickers; an event loop
  (ui_next_event, or ui_run with a handler per widget) with a timer tick; a flat, dark look with rounded shapes.
  The pointer is designed and tested ahead of the mouse: press, release and hit-testing by rectangles, fed for now
  by ui_pointer.
- **Libraries may import libraries** (TD-131's imports, paid): libui calls libgfx, libwin and libc. The kernel
  links a library's own import table when it loads the library, and a process gets the libraries its libraries
  need. The libraries' slot is filled again from the end of the last library still loaded. Kernel: 184 bytes
  (26 200 free before, 26 016 after).
- **/bin/calc** (Calculator: 32-bit whole numbers, buttons and keys), **/bin/settings** (Settings: the machine's
  figures, live; the window manager's gaps, corners, animations and border colour, written to /tmp/wm.conf and read
  by the server at once), **/bin/files** (Files: directories, sizes and dates, a text viewer, programs started),
  each with a manifest; /bin/uitest for the tests.
- Tests: lib.imports, lib.reuse, ui.widgets, ui.pointer, ui.tables, calc.keys, calc.buttons, calc.launcher,
  settings.about, settings.apply, files.browse, files.kinds, files.run; launch.console, launch.window and fetch.run
  know the new entries.

## 0.38.0 (2026-12-07)
Sound (docs/SOUND.md, new). **The PC speaker**: tones through ioctl on a terminal with Linux's console requests
(KIOCSOUND, KDMKTONE), ended by the timer's tick, never by a wait (kernel/drivers/speaker.inc); the terminal's bell
(BEL) on every terminal; /bin/beep (a tone, or the system sounds beep, error, notify). **A Sound Blaster 16** (220h,
IRQ 5, DMA 1 and 5), detected at start and absent cleanly (every path gives ENODEV): /dev/dsp plays 8-bit mono PCM as a
Sound Blaster 2.0 does (auto-initialised DMA over a 4 KB ring in the kernel's tables; the interrupt only counts
blocks and wakes the writers, which sleep while the ring is full) and, with the 16's own commands, 16-bit samples,
stereo and rates up to 44100 Hz; /dev/mixer is the card's six volumes as a file of bytes (cheap to read for a status
bar); /dev/dmfm0 writes the FM chip's registers (OPL2 at 388h, found by its timers), keys released on close
(kernel/drivers/sb16.inc, kernel/fs/snd.inc, kernel/syscall/snd_format.inc). **libsnd** (user/libsnd/, a static
library): tones and notes, the system sounds, FM instruments (piano, organ, flute, bell, lead) and notes, tunes
written as text and played on the FM chip or, without one, on the speaker, .wav files, the mixer in percent.
**/bin/play** plays tunes and .wav files (-s: on the speaker; -n: only check), **/bin/mixer** shows and sets the
volumes; /usr/share/sounds holds two original tunes (startup.tune, perdia.tune) and ding.wav, which
tools/mksound.py works out from a formula when the image is built. **/etc/rc** (new): commands the first shell runs
at start (user/sh/rc.inc); the start-up chime is a line of it, commented out, so the system starts silent.
Machines: the PS/2's 86Box configuration gets the Sound Blaster 16 (keys from 86Box's source, not yet run: TD-190);
tools/run-qemu.sh gives QEMU a speaker, a Sound Blaster 16 and an AdLib card on the host's sound driver. Tests:
tests/sound_test.py records what QEMU's devices play into a .wav file (never the host's loudspeakers) and checks
the tones' frequencies, an FM tune's notes, a .wav's samples one for one, both stereo channels, the seconds of
sound; 20 new tests (`sound.*`), with the test program /bin/dsptest for the driver's harder paths. The kernel's
segment: 1 770 bytes used (24 526 free beyond the stack, from 26 296); the tables grow by 4 096 (35 824 free).
New debts: TD-190 to TD-196.

## 0.37.0 (2026-12-07)
The window server's new look, part 1 (step 15a): a dark theme, a wallpaper, and the bar as pills.

- **The palette is "perdia night"** (lib/palette.inc, one table for the kernel and the window server): a near-black
  background, cool grey text and neon accents in place of the IBM PC's 16 colours, **numbered in ANSI's order** (red
  is 1, blue 4; cyan, the accent, 14), so a terminal's colour n is DAC entry n and each number keeps a role (0
  background, 7 text, 8 lines, 14 the accent, 10/11/9 good/warning/error). The console is dark too. Programs that
  draw with colour numbers (btop, clock, snake, mandel, fbtest) and every test's colours follow the new order; the
  text-mode kernel keeps the VGA's. ESC [ 9x m and ESC [ 10x m (a bright foreground, a bright background) are
  understood by the console and the windows' terminals; /etc/colours shows them.
- **Themes** (user/wm/theme.inc): `palette { color0 = rgb(...) ... }` in a configuration; `source = FILE` reads a
  second file after the first; /etc/themes has night, classic and paper; `wm /etc/themes/paper.conf` shows one. The
  window server writes the DAC itself; the kernel loads its own colours again with the console. A configuration's
  rgb() is matched with the theme's palette once the whole file is read.
- **The wallpaper** (user/wm/wallpaper.inc): a dithered gradient of two colours behind the windows and the bar
  (Bayer's 8 x 8 ordered dither, the level by scan line): one byte a scan line, painted with set/reset and REP
  STOSW, which costs less than the old fill in one colour (6.5 ms against 11.5 ms for the area under the bar at
  -icount shift=8; a latch copy from video memory off the screen would take 11 ms). Settings `wallpaper:kind`
  (solid, gradient, pattern), `color`, `top`, `bottom`. `draw_fill` paints it for the colour DRAW_WALLPAPER, so
  rounded corners and every "background" fill show it.
- **The bar** (user/wm/bar.inc, modules.inc): pills floating on the wallpaper: the workspaces (the shown one on a
  cyan pill), the focused window's title, and modules with icons: the CPU's use, the memory used, the date, the time
  (`bar:modules`; icons are glyphs 80h-86h of the font), and a notice that counts the configuration's mistakes
  (part of TD-092). Only what changed is drawn: a module's text over itself once a second, never the bar.
- The focused border, the launcher's chosen line and the terminals' cursor are the accent (`col.active_border`).
- Tests: `wm.theme`, `wm.theme_missing`, `wm.wallpaper`, `wm.bar`, `wm.bar_modules`, `wmconf.theme`,
  `wmconf.words`; tests/boot_test.py reads `--pixel X,Y=W` (the wallpaper's colour at a pixel, worked out by the
  same rule) and `--pixel-rgb` (a theme's colour). Kernel: 44 bytes (the two new escape ranges).

## 0.36.1 (2026-12-07)
Fixed: graphical programs stopped for good when several drew at once on a slow CPU (the tour's multitasking scene on
the PS/2). A program whose message to the window server waited for room in the kernel's ring had its half-made
message (in win_msg and win_buffer, shared by every sender) overwritten by another program's; the ring lost the
messages' order and the server could read none again. Every sender now waits for room first (win_room) and fills
the shared buffers after, with nothing that sleeps in between. Also: the server no longer reports "wm: : No such
file or directory" when started with no configuration file. New test program /bin/winflood and test `win.flood`
(three programs filling the ring at once), checked by putting the old code back: it hangs.

## 0.36.0 (2026-12-07)
Step 14 is done (milestone 3, the graphical system with a terminal): the window server ran on the PS/2 in 86Box,
with terminals tiling, the launcher, the whole tour, Alt+F1 / Alt+F7 and Alt+Q.

The kernel without its window manager, the last part of step 14's code (14d): what /bin/wm replaced in 0.35.0 is
gone from the kernel: the window manager (kernel/wm/: windows, layout, painting, the bar, the configuration, the
rules), the drawing library (kernel/gfx/), the configuration reader (lib/conf.inc and lib/conf_wm.inc stay for
/bin/wm, /bin/wmconf and /bin/launch), the kernel's file reader (kernel/fs/vfs_kernel.inc), the window terminals'
grids at 90000h (SEL_GRIDS) and the window shells' spawning and holding (kernel/syscall/tty_session.inc), with the
rectangles the console's drawing kept for windows (gfx_fill_box, gfx_copy_box): about 4 300 lines. The screens'
switching moved into kernel/fs/fb.inc; the kernel starts the window server with proc_spawn (proc_spawn_shell
before), and keys go to tty1 or to /dev/fb0's owner. The kernel's tables moved down to 90000h, the selectors after
them by 8 (SEL_KTAB 50h, SEL_RAMFS 58h, the LDTs from 60h), and /dev/ttyS0's 1 KB buffer moved into them, so no
table of 1 KB is left in the kernel's segment. The kernel's segment has **26 296 bytes free** beyond the stack
(7 692 before: 25.7 KB, from 7.7 KB); `kernel.layout` now wants 8 KB (KERNEL_FREE_MIN 8192) and allows no large
table (BIG_TABLES_ALLOWED empty: TD-141 paid, with TD-112 and TD-181). The tables take 24 592 bytes at
90000h-9600Fh (39 920 free below 9FC00h; 23 568 at 98400h and 7 152 free before). KERNEL.BIN is 29 912 bytes. A
hung-up pseudo-terminal is now freed in the text-mode kernel too. The window server keeps its grids in FBIOMEM's
segment: measured, they would fit beside its image with only 2.1 KB to spare (TD-180).

## 0.35.0 (2026-12-07)
/bin/wm, the window server, the third part of step 14: the tiling window manager is a program (user/bin/wm.asm,
user/wm/). It owns screen 7 through /dev/fb0, draws everything itself with the kernel's drawing code lifted into it,
reads its keys as FB_EV_KEY, and keeps everything the kernel's window manager did: dwindle tiling, gaps, borders,
rounded corners, the bar, workspaces 1-9, animations, /etc/wm.conf in Hyprland's syntax, exec rules and window
rules, the launcher, fullscreen, swap, movefocus, killactive. Each terminal window is a terminal emulator in the
server on a pseudo-terminal: the server forks a shell (or the bind's command) on /dev/ttyN, draws its output through
the ANSI reader lifted from the kernel, sets its size (TIOCSWINSZ), names the program in its foreground in the bar
("tty2 - sh": TIOCGPGRP, new on a master), closes the window when its first process ends (or holds it, when that
ended as another program), and hangs the terminal up on Alt+Q. The console, tty1, is no longer a window: the server's
first window is a shell on tty2. The kernel starts /bin/wm (on tty1, the kernel its parent) the first time screen 7
is asked for, giving it "wm FILE"'s configuration as its argument; "wm FILE" while it runs is passed on to it. /dev/win
keeps its requests and events (libgfx, libwin and every graphical program unchanged); the kernel relays them
(kernel/fs/win.inc, win_queue.inc): a window's record and event queue stay in the kernel, its drawing records go to
the server as messages through a 1 KB ring in the kernel's tables, and the server's events come back through the same
descriptor (ioctl WIN_SERVE; WIN_WAIT is the server's rest), and each message hands the server the CPU at once
(sched_hand_to). Graphical programs need the server (ENODEV without it). New in the kernel: FBIOMEM (a second 64 KB
segment for /dev/fb0's owner, where the server keeps its terminals' grids), times() (the jiffies), 16 descriptors a
process (8 before). The kernel's own window manager is no longer reached (removed in 14d); its graphical windows were
taken out for the relay, so the kernel's segment keeps 7.7 KB free (34 bytes fewer than before; the ring takes 1 KB
of the kernel's tables). The tests read a window terminal's grid in the server's memory (--tty N), count terminal
windows from tty2 and pids after the server's, and run on 2 MB where they open more than two windows. New tests:
`wm.windows_kept`, `wm.config_running`, `wm.no_server`.

## 0.34.0 (2026-12-07)
/dev/fb0, the screen given to a program, the second part of step 14 (kernel/fs/fb.inc). Its one owner asks for the
VGA with FBIOMAP: a descriptor for the planes in its LDT (selector 37h) and IOPL 3, so it draws and programs the
VGA's registers itself, as an X server did with iopl(). While it is open, screen 7 is the owner's: showing it sends
FB_EV_ACQUIRE, the keyboard's keys come as FB_EV_KEY events, and asking for the console sends FB_EV_RELEASE, which the
owner answers with FBIORELEASED (or loses the screen a second later), as Linux's VT_PROCESS mode does; its end gives
the console back. /bin/fbtest owns the screen. Plain Alt+Fn now switches screens too (Alt+F1 the console, Alt+F7 the
desktop), beside Ctrl+Alt+Fn and Alt+Shift+Fn. The font moved out of the kernel's 64 KB into its tables (the file
still carries it, after .data, and the kernel copies it out at start): the kernel's segment has 7.7 KB free (4.5 KB
before). New test: `fb.owner`.

## 0.33.0 (2026-12-07)
Pseudo-terminals, the first part of step 14 (the window server's terminal windows): opening /dev/ptmx makes one of
the window terminals' units, tty2-tty8, a pseudo-terminal whose master is the opener's descriptor
(kernel/fs/pty.inc). What the terminal's programs write, the master reads (a ring of 512 bytes a terminal in the
kernel's tables; a writer waits for room); what the master writes is typed at the terminal: 03h is Ctrl+C, 7Fh
Backspace, and a terminal's escape sequences become the cursor and editing keys, so the line editor, echo, SIGINT and
the foreground group work as on every terminal. New ioctls, Linux's numbers: TIOCGPTN, FIONREAD, TIOCSWINSZ and
TIOCGWINSZ (any terminal answers with its size), TIOCSCTTY. Closing the master (by its owner) hangs the terminal up.
/bin/ptytest runs a shell on one and talks to it. 1 072 bytes of the kernel's segment (4.5 KB stay free). New test:
`pty.shell`.

## 0.32.1 (2026-12-07)
README.md in the layout of the PerDia projects (PerDia Engine's docs/README_STANDARD.md, in a variant for a system:
Boot it, Keys, The system, The programs, The tour), with pictures and a clip of the tour. They are made by the new
tools/capture_media.py from docs/media/shots.cfg: it boots the image in QEMU, types as the short check does, and saves
QEMU's screendumps as PNG (scaled by a whole factor, nearest-neighbour) and clips as lossless animated WebP. perdiaOS
is under the MIT licence (LICENSE). New test: `repo.shots` (the shots file reads without a mistake).

## 0.32.0 (2026-12-07)
/bin/demo, the tour: a terminal program that shows perdiaOS by running its applications a scene at a time, each on a workspace of its own (fetch; life; mandel; snake playing by itself; btop, life and mandel together), and closing each when its scene is over. It moves its own window with VT_WMWORKSPACE, narrates each scene in colour, starts the programs by fork and execve beside it, waits for them with a time limit (SIGTERM, then SIGKILL), and shows the free memory before, during and after each scene and at the start and the end, so every program is seen to give its 64 KB back. Ctrl+C ends the tour and the programs of its scene; `demo -f` plays it in seconds. Alt+R, Tour starts it (/usr/share/apps/tour.app). New tests: `demo.tour`, `demo.interrupt`, `demo.usage`.

## 0.31.0 (2026-12-07)
/bin/btop: a system monitor in the look of btop, in a graphical window: rounded boxes with their titles in the border; a scrolling history of the CPU's use (green, yellow, red), the time and the uptime; meters for the memory used, free and the libraries' slot; the processes sorted by CPU, with pid, name, state, terminal, CPU % and memory. Up and Down select a process, k or Delete send it SIGTERM, q, Esc or Alt+Q end btop; "btop N" ends after N seconds; it fits a tile of any size and draws only what changed each second. In the launcher as "Sys monitor". The kernel counts CPU time: each tick goes to the running process (`proc_t.ticks`) or to the idle loop, and /dev/procs gives each process's ticks and a first idle record (pid 0), which ps leaves out (256 bytes of the kernel's segment; docs/PROCESSES.md, "CPU time"). New tests: `btop.monitor`, `btop.tile`, `btop.launcher`.

## 0.30.0 (2026-12-07)
/bin/snake: the game of the snake in a graphical window (docs/PROGRAMS.md). A field of square cells sized to the window (a twentieth of its smaller side, 5 to 16 pixels) in a frame of the theme's accent colour; the snake grows by a cell for each food, placed on a free cell by a linear congruential generator seeded from the time of day; the game ends on the wall or the snake itself; the score and the run's best score are on a text line, and the steps come faster as the score rises. Arrows or W, A, S, D steer, P pauses, Space or Enter plays again, q, Esc or Alt+Q leave. A step draws only the cells that changed, in one write. An attract mode plays by itself after ten idle seconds on the start screen, or with `snake -d`; `snake -d N` ends after N seconds. SIGTERM ends it and its window closes. Its manifest is /usr/share/apps/snake.app. New tests: `snake.wall`, `snake.turn`, `snake.demo`, `snake.idle`.

## 0.29.0 (2026-12-07)
/bin/fetch prints the system at a glance, as neofetch does: perdiaOS's logo in colour (codepage 437 blocks, ANSI escapes) and beside it the user and host, the system and its version, the kernel, the CPU as the kernel detected it, the memory used and in all, the uptime, the shell, the window manager, the display, the processes and the shared libraries in /lib, then the sixteen colours as swatches; every value comes from uname, sysinfo and getdents. /bin/life [N] is Conway's Game of Life in a graphical window of any size: cells of 6 pixels, edges that wrap, Gosper's glider gun, a pulsar and the R-pentomino to start, four generations a second, only the changed cells drawn, the generation's number in the corner; space pauses, n steps, r makes a random soup, c puts the patterns back, q, Esc or Alt+Q end it, and `life N` ends by itself after N generations. Both have manifests in /usr/share/apps and a section in docs/PROGRAMS.md. New tests: `fetch.run`, `life.keys`, `life.resize`, `life.end`.

## 0.28.0 (2026-12-07)
/bin/mandel draws the Mandelbrot set in a graphical window with integer arithmetic only: fixed-point numbers of format 3.13 multiplied by the 286's IMUL, an overflow taken as an escape. It draws progressively (blocks of 8, 4, 2 and 1 pixels, each pass computing only new points, runs of one colour sent as one rectangle) and does one slice of work per timer event, so it answers keys, Alt+Q and exposes while it draws. Arrows pan, + and - zoom, i adds steps, r resets, q or Esc ends it; a status line gives the zoom and the steps. "mandel SECONDS" ends it that many seconds after the drawing finishes. Manifest /usr/share/apps/mandel.app; docs/PROGRAMS.md. New tests: `mandel.draw`, `mandel.auto`, `mandel.close`.

## 0.27.1 (2026-12-07)
execve runs a regular file of any file system: the boot floppy (FAT), a mounted pfs volume, or /tmp, where the serial
link puts programs; before, only FAT files could be run ("Permission denied" for /tmp/clock). New test: `link.exec`.

## 0.27.0 (2026-12-07)
Graphical windows (docs/WINDOWS.md): /dev/win gives a program a window it draws in with requests (rectangles, lines,
circles and ellipses, text, clipping; colours by theme role) and an event queue (expose, resize, focus, keys, close,
timer). The shared libraries /lib/libgfx.so and /lib/libwin.so wrap it, and /bin/clock, the first graphical
application, shows an analogue face with a moving second hand and the date and time. A graphical application started
by the launcher takes the launcher's window. Alt+Q asks a graphical program to close and kills it two seconds later if
it has not. Exec rules (`[workspace 3]`, `silent`), `windowrule = workspace N, class:NAME` and a manifest's
`workspace` open windows on another workspace, as in Hyprland. A program may import several libraries. New tests:
`clock.bind`, `clock.silent`, `clock.launcher`, `clock.manifest`, `clock.windowrule`, `clock.kill`,
`clock.shared`, `wmconf.rules`.

## 0.26.1 (2026-12-07)
The serial link works on the PS/2 in 86Box: tools/perdia-link.py paces what it writes to a terminal device (2 ms a
byte for typed text and for file blocks; `--type-pace`, `--data-pace`), since 86Box's passthrough hands the 16450
each byte at once with no flow control. Measured: put about 470 bytes/s, get about 8.9 KB/s, an 8 KB file of every
byte value round-tripped intact. `run` takes the rest of the line (`run uname -a`).

## 0.26.0 (2026-12-07)
The serial link: the development host drives a running machine over COM1 with tools/perdia-link.py (run, put, get,
shell; tools/run-qemu.sh --link, tools/run-86box.sh --link). /dev/ttyS0 gives a program COM1 as raw bytes while the
console steps aside; /bin/rx and /bin/tx move files by YMODEM (1 KB blocks, CRC-16, the true length in block 0); /tmp
is a file system in memory, the first place files can be written (open with O_CREAT and O_TRUNC). COM1 runs at 115200
bits per second, with a 2 KB receive ring. docs/LINK.md describes it. New tests: `link.run`, `link.files`,
`link.retry`, `link.cancel`, `link.interrupt`, `link.errors`.

## 0.25.1 (2026-12-07)
`cmos` and /dev/nvram follow the IBM PS/2 Model 30-286's own CMOS layout: it checks its configuration with a
CRC-16/CCITT-FALSE of bytes 10h-31h, kept at 32h-33h, and reads its hard disk's type from 11h. On that machine the
kernel writes the CRC after the AT's checksum after every write to /dev/nvram; on AT-type machines 32h stays the
century. `cmos fix` writes 11h = 09h, and `cmos` shows 11h and whether 32h-33h are valid on a PS/2. The CRC is in
lib/crc.inc. New tests: `repo.cmos_crc`, `cmos.ps2_crc` (on a PERDIA_PS2_CMOS kernel), `cmos.at_layout`.

## 0.25.0 (2026-12-07)
Shared libraries, as OS/2 1.x had them on the 286: PEX version 2 adds an import table (libraries in /lib, entry
points by ordinal) and a library kind with an export table. execve loads each library once into a shared slot, gives
every importer a ring-3 code descriptor of it in its LDT (selector 17h on), and fills the program's far pointers;
use counts follow exec, fork and exit, and the slot is freed when the last user ends. The C library is now
/lib/libc.so; fifteen programs import it, and /bin shrinks from 41.6 KB to 21.9 KB; /bin/sh and /bin/true stay
static. New errors ELIBACC, ELIBBAD and ELIBMAX; the shell names a missing library ("sh: nolib: /lib/libnone.so: No
such file or directory", status 127). New tests `lib.shared` and `lib.errors`, and `segv lib`; docs/LIBRARIES.md.

## 0.24.0 (2026-12-07)
The application launcher. Applications are described by manifests in /usr/share/apps (name, exec, comment, category,
terminal, icon; the syntax of /etc/wm.conf), read by user/libapp/apps.inc. /bin/launch lists them by name, filters as
one types, and runs the chosen one with execve in its own process; Alt+R opens it in a window (`bind = $mod, R,
exec, launch`), and any `exec, X` bind now opens a window running /bin/X. A window whose program became another holds
its output until a key. Terminals gain a non-canonical mode through ioctl TCGETS/TCSETS (tcgetattr/tcsetattr), and
the shell restores canonical mode before each prompt. New tests: `launch.console`, `launch.manifests`,
`launch.window`, `launch.window_leave`, `launch.terminal_reset`.

## 0.23.0 (2026-12-07)
The kernel's tables leave its segment. The IDT, the boot floppy's FAT, the pfs block cache and the terminals' lines
and histories are now in a segment of their own (SEL_KTAB, physical 98400h, section .ktab), zeroed at start. This
gives the kernel's 64 KB 12.4 KB more room (TD-110 paid). The IDT is filled in after the switch to protected mode;
the floppy driver reads into ES:DI; and the kernel needs 640 KB of conventional memory. `kernel.layout` checks the
physical memory map, and new tests cover the block cache (`pfs.cache`) and each window's line history
(`wm.history`).

## 0.22.1 (2026-12-07)
Alt+Shift+F1 and Alt+Shift+F7 switch screens as Ctrl+Alt+F1 and Ctrl+Alt+F7 do: on an emulator the host's desktop
takes Ctrl+Alt+Fn for its own consoles. New: /bin/chvt (`chvt 7`, `chvt 1`). New test: `wm.switch_other_keys`.

## 0.22.0 (2026-12-07)
A shell in every window. The terminals are devices: /dev/tty1 (the console) and /dev/tty2-tty8 (the window
manager's windows), each with its own input queue, line and history, Ctrl+C and foreground process group; /dev/tty
is a process's controlling terminal, which ps now shows. Alt+Enter starts /bin/sh in the new window, "exit" closes
it, and Alt+Q closes it and sends SIGHUP to its processes. The keyboard's keys are routed by the kernel's step (on
every return to ring 3, in the idle loop, while a reader waits), so the window manager's keys work while programs run
(TD-040, TD-041 paid). The bar names the focused terminal's program ("tty3 - spin"). New tests: `wm.shells`,
`wm.window_jobs`, `wm.window_close`, `wm.keys_while_running`; boot_test.py reads a window's grid with --tty N.

## 0.21.0 (2026-12-07)
The kernel reads the perdia file system: `mount /dev/fd1 /mnt pfs` mounts a 1.44 MB pfs floppy in drive B: read-only
on /mnt, through a mount table in the VFS and the system calls mount, umount, readlink and lstat. Files are read
through direct, indirect and double indirect blocks with holes, and directories hold names of up to 255 bytes.
Symbolic links are followed in paths (at most 8), and hard links show in /bin/stat's link count. `ls -l` shows links
and block devices (/dev/fd0, /dev/fd1); /bin/tail -c is new. The floppy driver reads a second drive and probes a disk
with no BPB. `mkpfs --no-mbr` makes whole-device volumes. With processes, umount's busy check looks at every
process's open files and current directory (TD-102 paid); mount and umount are built into /bin/sh. New tests:
`pfs.ls_long`, `pfs.cat`, `pfs.links`, `pfs.stat`, `pfs.errors`, `pfs.not_pfs`, `pfs.bad_superblock`,
`pfs.bad_magic`, `pfs.no_disk`, `pfs.floppy_image`.

## 0.20.0 (2026-12-07)
Step 10: processes. Several programs run at once, preemptively. Each process has a 64 KB memory slot (conventional
memory below 80000h, then extended memory), its own LDT and a kernel stack in a process area of its own (SEL_PROC,
80000h); a round-robin scheduler on the timer switches between them, and system calls sleep and wake up as in UNIX.
The shell is /bin/sh, started by the kernel as pid 1 at ring 3; it runs programs with fork, execve and wait4, or in
the background with "&". New calls: fork, getppid, kill, signal, setpgid, sched_yield; ioctl gains TIOCGPGRP and
TIOCSPGRP beside the window manager's VT_ACTIVATE and VT_WMCONFIG (one dispatcher, kernel/syscall/sys_ioctl.inc);
vfork, exit and wait4 now work on real processes. Signals are acted on at every return to ring 3, so Ctrl+C, sent to
the terminal's foreground group, stops even a loop with no system calls (TD-020 paid). The window manager's key and
idle hooks run inside the shell's terminal read, which now sleeps. New: /dev/procs, /bin/ps, /bin/kill, /bin/spin,
/bin/forktest; docs/PROCESSES.md. New tests: `proc.background`, `proc.intr_spin`, `proc.fork`, `proc.fork_bomb`,
`proc.memory`.

## 0.19.0 (2026-12-07)
The window manager reads `/etc/wm.conf` the first time its screen is shown, or another file with `wm FILE`, through
`lib/conf.inc`: gaps, borders, colours (the nearest of the 16), rounding, animations and binds. Each mistake is
printed once on the console. A file's binds replace the defaults. `lib/conf_wm.inc` is now the one list of settings
and dispatchers that the window manager and `/bin/wmconf` share (TD-053 paid); wmconf also checks each bind's
argument. The bar's clock shows the real-time clock's time of day (UTC). Small terminal windows keep their name on
their first row. New tests: `wm.config`, `wm.no_animations`, `wm.config_missing`, `wm.focus_four`,
`wm.keys_during_animation`.

## 0.18.0 (2026-12-07)
The perdia file system (pfs), perdiaOS's own file system for the hard disk, is designed (docs/PFS.md): an MBR
partition of type 7Fh, 1 KB blocks, a superblock with a clean flag and times, block and inode bitmaps, 64-byte inodes
with UNIX modes, owners and three times, direct, indirect and double indirect blocks, directories of entries with
names up to 255 bytes, hard and symbolic links, and an order of writes that fsck can repair after a crash. Host tools
make and read it before the kernel does: `tools/mkpfs.py` makes the PS/2's 112 MB disk (sparse) and copies a folder
into it, `tools/fsck_pfs.py` checks and repairs, `tools/pfs_ls.py` lists and reads. New tests: `pfs.mkfs`,
`pfs.roundtrip`, `pfs.fsck`.

## 0.17.0 (2026-12-07)
The graphical screen: a Hyprland-style tiling window manager behind Ctrl+Alt+F7 (or `wm`; Ctrl+Alt+F1 returns to
the console). Windows tile by dwindle with gaps, a light-cyan border on the focused window and rounded corners;
Alt+Enter opens a terminal window, Alt+Q closes one, Alt+arrows move the focus, Alt+Shift+arrows swap, Alt+F goes
fullscreen, Alt+1..9 and Alt+Shift+1..9 switch and move between nine workspaces; a top bar shows the workspaces, the
focused title and a clock; new windows grow and workspaces slide. Terminals became objects that draw full screen or
in a window (`kernel/vt.inc`, `kernel/vt_draw.inc`), over a new drawing library for mode 12h (`kernel/gfx/draw.inc`).
The window terminals' grids are in a protected segment of their own at 90000h (`SEL_GRIDS`). `ioctl` (54,
VT_ACTIVATE) switches screens, as Linux's `chvt` does. Until processes exist only the first window runs the shell.
docs/GUI.md describes it. New tests: `wm.switch`, `wm.one_window`, `wm.tiling`, `wm.focus`, `wm.workspaces`,
`wm.shell_window`, `wm.close`, `wm.fullscreen_swap`.

## 0.16.0 (2026-12-07)
A reader for configuration files in Hyprland's style, `lib/conf.inc`, for the window manager: comments, sections
(nested, on one line, or written as `general:gaps_in`), `$variables`, integers in decimal and hex, booleans, colours
as `rgb()`, `rgba()` or `0xAARRGGBB` (the alpha dropped), and `bind = MODS, KEY, dispatcher, argument` lines with
the modifiers and key turned into the keyboard driver's bits and key codes (SUPER is Alt on the PS/2). A bad line is
reported with its number and reading goes on. `/etc/wm.conf` is the default configuration (gaps, borders, dwindle,
Alt+Enter, Alt+arrows, Alt+1..9), and `/bin/wmconf` prints what a file says and its errors. `docs/CONFIG.md` describes
the syntax and the interface. New tests: `wmconf.default`, `wmconf.forms`, `wmconf.errors`, `repo.conf_keys`.

## 0.15.0 (2026-12-07)
Step 8, milestone 2: the kernel runs in the 286's 16-bit protected mode (docs/PROTECTED_MODE.md). Right after start,
while the BIOS can still be asked, the kernel finds the CPU (an 8086 is told it needs a 286), the memory sizes and
the clock's century byte; then it opens the A20 line through the 8042, moves the 8259s to vectors 20h-2Fh, loads a
GDT (`kernel/pm/gdt.inc`: the kernel, the BIOS data area, the terminal grid, the VGA, text memory, the program's code
and data, a TSS) and an IDT (`kernel/pm/idt.inc`), sets PE, and goes on with selectors. The BIOS is retired: the
timer no longer chains to it, the floppy no longer keeps its motor count, `bios_disk.inc` is gone (a hard disk read
is EIO until step 11), and reboot falls back to a triple fault. Programs run at ring 3 with IOPL 0 in a segment
exactly their size, entered through the TSS's ring-0 stack; a CPU fault in a program ends it as Linux ends one on
SIGSEGV, SIGILL or SIGFPE (the kernel logs "[pid 2] killed: general protection fault (#GP) at 0043:0071" and the
shell, like bash, says "Segmentation fault"; `$?` is 139), a fault in the kernel panics with its name. Pointers given
to system calls are checked with VERR/VERW and LSL: a bad one gives -EFAULT. The banner says "protected mode: 286, A20
on". New: `/bin/segv`; tests `pm.boot`, `pm.segv`.

## 0.14.0 (2026-12-07)
The real-time clock and CMOS memory: the kernel reads and sets the MC146818 clock itself (BCD or binary, 12 or 24
hours, the century byte at 32h or, on the PS/2 Model 30-286, 37h) and keeps it in UTC. New system calls `time`,
`stime`, `gettimeofday` and `settimeofday`. `/dev` now holds `rtc` (the time as a line of text) and `nvram`
(CMOS bytes 0Eh-7Fh, with the checksum kept right on write). New programs `/bin/date` (with `-s` and `+%s`) and
`/bin/cmos`, which shows the BIOS configuration and with `fix` writes a valid one for the machine (meant to end the
PS/2's 162/163 stop). `ls -l` shows the year for files older than six months or in the future (TD-010 paid). The
PS/2's 86Box clock is no longer synced to the host, so a date set inside survives. New tests: `rtc.date`,
`rtc.ls_year`, `cmos.fix`.

## 0.13.0 (2026-12-07)
Ctrl+C is the terminal's INTR character, as on a UNIX terminal with ISIG: typed on the keyboard or on COM1 it is seen
at once, even while a command prints, and the input before it is thrown away. A write to the terminal stops
(returning the bytes written, or -EINTR), `sleep` ends and a line being typed is abandoned. A program from /bin is
ended as SIGINT ends one, and `$?` is 130. The shell's built-ins (`cat`, `ls`, `help`) stop and a fresh prompt
follows "^C". COM1's input is now interrupt driven, into a ring. New: `/bin/yes`. New tests: `intr.cat_keyboard`,
`intr.cat_serial`, `intr.sleep`, `intr.program`.

## 0.12.0 (2026-12-07)
The terminal's cursor blinks, twice a second, from a table of timer tick hooks (`pit_add_tick_hook`), and scrolling
writes the CRTC's start address and line compare around the vertical retrace, so no frame shows half a scroll. A
current directory: `chdir` and `getcwd`, relative paths with "." and "..", `cd` and `pwd` in the shell, and a
prompt that names the directory ("/etc$ "). Num Lock gives the keypad's digits, Scroll Lock and Num Lock have their
lights, and all three locks start as the BIOS left them. Every errno lives in `errno.inc`, so programs get
`strerror` and `complain`; `/bin/badcalls` prints each error's message. TD-007, TD-012, TD-014, TD-015 and TD-016
paid. New tests: `vt.blink`, `kbd.num_lock`, `shell.cd`.

## 0.11.0 (2026-12-07)
The floppy controller driver of our own, ahead of step 8: `kernel/drivers/fdc.inc` drives the NEC 765 / 82077
controller (reset, SPECIFY, RECALIBRATE, SEEK, READ DATA, three tries with a reset and recalibrate between them, IRQ 6
waited for with HLT) and `kernel/drivers/dma.inc` the 8237's channel 2, so the kernel reads its floppy without the
BIOS. The data rate comes from the disk's geometry, and the kernel names it at start (`fdc: 720 KB, 250 kbit/s`).
The motor is switched off by the timer after three seconds idle (`pit_set_tick_hook`); the BIOS's motor count is
kept full so its timer handler never touches the controller, and int 13h is closed to floppies (a call is a panic).
Hard disks still go through the BIOS (`kernel/drivers/disk.inc` picks the driver). New tests: `fdc.media`,
`fdc.read_error` (a cluster past the disk's end gives EIO), `fdc.motor_off`.

## 0.10.0 (2026-12-07)
Step 6: the drawn terminal. The kernel switches the VGA to mode 12h (640 x 480, 16 colours) as it starts, from
register tables of its own rather than the BIOS, and draws an 80 x 30 terminal itself in perdiaOS's own 8 x 16 font,
drawn as text in `fonts/perdia8x16.txt` and built by `tools/mkfont.py`. The terminal (`kernel/vt.inc`) is a grid of
cells at 0800:0000 in the text screen's layout, drawn glyph by glyph by `kernel/drivers/vga_gfx.inc`; it scrolls by
moving the CRT controller's start address over a ring of 51 rows, with line compare at the wrap, and its cursor is an
XORed underline. Text mode stays as a fallback (`PERDIA_TEXT_CONSOLE`; both kernels are built). The tests read the
grid, and `--pixels` compares QEMU's screen picture pixel for pixel with the grid drawn in the font and palette.
`/etc/colours` shows the ANSI colours. New tests: `repo.font`, `vt.picture`, `vt.scroll`, `vt.text_console`.

## 0.9.0 (2026-12-07)
Step 7: programs. perdiaOS has an executable format of its own (docs/EXECUTABLE.md): a 32-byte header (magic 7Fh
"PEX", version, flags, entry, text, data, bss and stack sizes), then text and data, loaded at 2000:0000 for a 16-bit
program in one 64 KB segment. Programs are `user/bin/*.asm`, built with `user/libc/crt0.inc` and `libc.inc` and
placed in `/bin`. New system calls: `vfork`, `execve`, `exit`, `wait4` and `getpid`, one program at a time:
vfork keeps the parent's state and the parent continues when the child exits; execve builds argc/argv/envp on the
stack as Linux does. System calls run on a kernel stack of their own. The shell runs any name that is not built in
from `/bin` (or by path), reports "command not found" (127) and "Exec format error" (126), and expands `$?`. New
programs: `/bin/hello`, `true`, `false` and `badcalls`, which shows the kernel's errors from outside (TD-005).
The `kernel.layout` test checks the kernel's .bss against its stack (TD-003). New tests: `kernel.layout`,
`exec.hello`, `exec.status`, `exec.badcalls`.

## 0.8.0 (2026-12-07)
Interrupt drivers of perdiaOS's own, ahead of protected mode. `kernel/drivers/pic.inc` drives the two 8259s (mask,
unmask, EOI, installing a handler while keeping the BIOS's vectors until step 8 remaps them); COM1's IRQ 4 uses it.
`kernel/drivers/pit.inc` runs the 8254 at HZ = 100 and counts jiffies, handing the BIOS its own 18.2 Hz tick by
adding up divisors, so int 13h's floppy timeout still works; sysinfo's uptime comes from jiffies, and `nanosleep`
(162) waits with HLT. `kernel/drivers/kbd.inc` replaces int 16h with an IRQ 1 handler reading scan code set 1 from
the 8042: E0 keys, Shift, Ctrl, Alt, Caps Lock with its light, US characters, key codes for arrows,
Home/End/PgUp/PgDn/Insert/Delete and F1-F12, Ctrl+letter control characters, Ctrl+Alt+F1..F12 as terminal-switch
keys, and Ctrl+Alt+Delete reboots. The line editor gains Left, Right, Home, End, Delete, Ctrl+U and Ctrl+C, and a
serial terminal's escape sequences (ESC [ A, ESC O D, ESC [ 3 ~) work as keys (TD-001, TD-002 paid). The shell gains
`uptime` and `sleep`; `boot_test.py --keys` takes chords (`{ctrl+alt+delete}`). New tests: `kbd.modifiers`,
`kbd.ctrl_alt_delete`, `console.editing`, `console.serial_keys`, `shell.uptime`.

## 0.7.0 (2026-12-07)
Long file names on the floppy (VFAT), as Windows 95 and Linux's vfat store them: mkimage writes long-name entries,
in their case, before a made-up 8.3 name (`A-LONG~1.TXT`), and marks lower-case 8.3 names in byte 12 as Windows NT
does. The kernel gathers the pieces as it reads a directory and trusts them only when their sequence and checksum
match the 8.3 entry (`kernel/fs/fat_names.inc`). getdents gives the long name, and paths match long or 8.3 names in
any case. NAME_MAX is 255 and PATH_MAX 256. stat now gives file times as UNIX time (new `lib/time.inc`), and
`ls -l` shows them ("Dec  7 00:00"). Reading a file walks its cluster chain on from where the last read stopped,
not from the start. The disk gains `/etc/a-long-file-name.txt` and `/Documents/Counting-Clusters.txt`; new tests
`fs.long_names` and `fs.clusters`. TD-006 and TD-008 are paid.

## 0.6.0 (2026-12-07)
Step 5: files. A VFS (`kernel/fs/vfs.inc`) walks paths ("/etc/../readme.txt") a name at a time through the file
system each directory belongs to: FAT12 (`kernel/fs/fat.inc`, read-only: the BPB, the FAT kept in memory, cluster
chains, subdirectories, 8.3 names shown in lower case) mounted at "/", and the device directory mounted over the
disk's empty `/dev`, holding `tty`. New system calls with Linux's numbers and structures: `open`, `close`,
`getdents` (struct linux_dirent), `stat` and `fstat` (struct stat); `read` and `write` now go through the file
table (descriptors 0-2 the terminal). Errors: ENOENT, ENOTDIR, EISDIR, EROFS, EMFILE, ENAMETOOLONG. Sectors are read
through the BIOS (`kernel/drivers/bios_disk.inc`). The terminal turns LF into CR LF (onlcr) and the screen expands
tabs. A received byte on COM1 raises IRQ 4, which wakes the CPU from HLT, so serial typing is no longer read at the
timer's 18 ticks a second (the first interrupt handler of perdiaOS's own). The shell shows `/etc/motd` and gains
`ls [-l] [path]` (directories bold blue, devices bold yellow) and `cat`; libc gains the new calls, `strerror` and
`complain` ("cat: x: No such file or directory"). The floppy mirrors `disk/` (`mkimage.py --tree`, with
subdirectories). New tests: `fs.ls`, `fs.ls_long`, `fs.cat`, `fs.screen`.

## 0.5.0 (2026-12-07)
Step 4: system calls. Programs reach the kernel through `int 80h` with Linux's call numbers and errno values (the
result in AX, `-errno` on failure); `syscall_entry` looks the number up in a table built by the `SYSCALL` macro, and
`copy_from_user`/`copy_to_user` are the only way the kernel touches a caller's memory. Calls: `read` and `write` on
descriptors 0-2 (the terminal; `read` returns a whole edited line), `uname` (struct new_utsname; the CPU from the
FLAGS register: i8086, i286 or i386), `sysinfo` (uptime from the BIOS ticks, conventional and extended memory),
`reboot` (restart or halt). The screen understands ANSI escape sequences (colours, clear, cursor moves), so the same
bytes work on the VGA screen and a serial terminal. The shell moved to `user/sh/` and uses only system calls,
through a small libc (`user/libc/`); `lib/` holds what kernel and programs share. Commands have UNIX names:
`help`, `clear`, `echo`, `uname [-a|-r|-m]`, `free`, `reboot`; the prompt is `$ `. The test harness checks screen
colours (`--screen-attr`). Every source file belongs to the `image` target, so CLion knows each file's target.

## 0.4.0 (2026-12-07)
Step 3, milestone 1: the command line. Commands start with a slash and ignore case: `/help` (all commands, or one:
`/help mem`), `/ver`, `/cls` (the screen and, with ANSI, a serial terminal), `/mem` (conventional and extended
memory), `/reboot` (warm: 1234h at 0040:0072, then the 8042's reset line, or a jump to FFFF:0000 without one).
Mistakes get a message that says what to do. Line editing gains Esc (clear) and Up (the last line again).
The kernel is reorganised by today's habits (docs/CONVENTIONS.md): `drivers/` (serial, VGA text, keyboard,
machine), `lib/` (strings), `console.inc`, `shell/`; every routine documents its registers and keeps the others;
errors come back in the carry flag; commands are a table built by a `COMMAND` macro; sections `.text`,
`.rodata`, `.cmdtab`, `.data` and a `.bss` the kernel zeroes; `kernel_panic`. New tests: `repo.asm_conventions`
(every routine documented) and `shell.*` (help, errors, ver and mem, cls, keyboard editing, reboot). TECH_DEBT.md.

## 0.3.0 (2026-12-07)
Step 2: the console. The kernel writes the screen itself (`kernel/screen.inc`): characters and colours straight into
VGA text memory at B800h, the hardware cursor through the CRT controller's ports, wrapping at column 80, scrolling at
row 25, carrying on below what the BIOS printed. Keys come from the keyboard (int 16h) or from COM1, which works as a
second terminal (`kernel/keyboard.inc`); `read_line` edits a line (Backspace, also back across a wrapped line) and
the kernel shows each line back at a `> ` prompt. The test harness (`tests/boot_test.py`) now drives QEMU through
QMP: it types on COM1 (`--send`) and on the keyboard (`--keys`), and reads the screen out of VGA memory
(`--screen`). New tests: `console.serial`, `console.keyboard`, `console.screen` (wrapping, Backspace, 30 lines
of scrolling).

## 0.2.0 (2026-12-07)
Step 1: the kernel is a file. The boot sector finds `KERNEL.BIN` in the FAT12 root directory, follows its cluster
chain through the FAT and loads it to 1000:0000, reading each sector with int 13h at the cylinder, head and sector
worked out from the BPB (three tries, with a reset between). The kernel (`kernel/kernel.asm`, with its console code
in `kernel/console.inc`) sets up its segments, stack and COM1 and reports its version, boot drive and memory.
`tools/mkimage.py` writes files onto the disk (`--file NAME=PATH`): FAT chains, directory entries, a fixed date so
the image is the same byte for byte. New tests: `image.fat12` reads every file back with mtools; `boot.chain` boots
a kernel whose three clusters are stored backwards. `docs/DISK.md` maps the disk. The plan: FAT12 from now on, the
kernel's file system as step 4. The PS/2 Model 30-286 has 2 MB (no memory card): its
cold-boot memory test of 15 MB took over a minute.

## 0.1.1 (2026-12-07)
The 86Box machines fitted out: the PC2086 at 10 MHz with an 8087, 2 MB of EMS (BocaRAM/XT) and a 40 MB XTA hard
disk; the PS/2 Model 30-286 at 16 MHz with a 287XL, 15 MB and a 112 MB hard disk. `docs/HARDWARE.md` lists every
part the system is to drive. `tools/run-86box.sh` makes each machine's hard disk once and keeps it, and closes a
machine's earlier window before starting it. The ladder gains the hard disk, `/hw`, EMS and the mouse.

## 0.1.0 (2026-12-07)
Step 0: the boot sector. It sets up its segments and stack, sets COM1 to 9600 8N1 by programming the 8250 directly,
and prints "perdiaOS" and its boot drive on screen and on COM1. `tools/mkimage.py` builds a 720 KB FAT12 floppy from the
boot sector's own BPB. The short check: the image is valid FAT12 (`mdir`), it boots in QEMU, no file is over 800 lines.
`tools/run-qemu.sh` and `tools/run-86box.sh` start the image in a window; the 86Box machines are the Amstrad PC2086
and the IBM PS/2 Model 30-286.
