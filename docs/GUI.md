# The graphical system

Decided 2026-12-07: perdiaOS's graphical screen is a keyboard-driven **dynamic tiling window manager modelled on
Hyprland** (PLAN.md, "The graphical system"): the dwindle layout, gaps, a coloured border on the focused window,
rounded corners, workspaces 1-9, a top bar in the manner of Waybar, Hyprland's names for its settings and
dispatchers, and small animations. **The mod key is Alt** (the PS/2's keyboard has no Windows key).

## The window server

Decided 2026-12-07 (PLAN.md, "Step 14's shape"; built in 0.35.0): the window manager is a program, **`/bin/wm`, the
window server**, as an X server or a Wayland compositor is: it owns the screen through `/dev/fb0` (the VGA's planes
and ports, the keys, taking turns with the console: kernel/fs/fb.inc), draws everything itself, runs a terminal
emulator for each terminal window on a pseudo-terminal (kernel/fs/pty.inc), and draws the graphical windows of other
programs, whose requests and events the kernel relays through `/dev/win` (kernel/fs/win.inc; docs/WINDOWS.md).

| What | Where |
|---|---|
| The program: its start, its loop, the screen's and the messages' events | `user/bin/wm.asm` |
| The window manager: windows, workspaces, focus, dispatchers, keys; the dwindle layout; painting; the bar; the configuration; the rules | `user/wm/wm.inc`, `layout.inc`, `paint.inc`, `bar.inc`, `config.inc`, `rules.inc` (lifted from the kernel in 0.35.0) |
| Floating windows: their order and places, the keys that move them; drawing under them; their shadows, title bars and save-under; the animations; the spawn request | `user/wm/float.inc`, `float_keys.inc`, `occlude.inc`, `shadow.inc`, `decor.inc`, `saveunder.inc`, `anim.inc`, `spawn.inc` (step 20) |
| The pointer: the mouse's packets, clicks, drags and pointer events; the arrow on the screen | `user/wm/pointer.inc`, `cursor.inc` (step 20) |
| The desktop session: the desk's kinds of window, minimise and maximise, the title bars' dots, the desk's requests and icons, the list of windows | `user/wm/desk.inc`, `desk_look.inc`, `desk_req.inc`, `desk_list.inc` ("The desktop session") |
| The terminals: grids, cursor, ANSI; the sessions on pseudo-terminals | `user/wm/vt.inc`, `vt_draw.inc`, `ansi.inc` (lifted from the kernel's console); `user/wm/term.inc` |
| The graphical windows: records, exposes, keys, closing; drawing their requests | `user/wm/window.inc`, `user/wm/request.inc` |
| Drawing: rectangles, frames, corners, text, lines, ellipses; regions (a rectangle less others); the VGA | `user/wm/draw.inc`, `shapes.inc` (lifted from the kernel in 0.35.0), `user/wm/region.inc`, `user/wm/vga.inc` |
| The look: the theme's 16 colours and the DAC; the wallpaper; the bar's pills and its modules | `user/wm/theme.inc` (with `lib/palette.inc`), `wallpaper.inc`, `bar.inc`, `modules.inc`, `modules_dev.inc` (step 15a) |
| The configuration's reader, shared with `/bin/wmconf` | `lib/conf.inc`, `lib/conf_wm.inc`, `lib/conf_wm_rules.inc` (not in the kernel) |
| **The kernel's side**: the screens and their keys, `/dev/fb0` and starting the server; `/dev/win`'s relay; pseudo-terminals; poll | `kernel/fs/fb.inc`; `kernel/fs/win.inc`, `win_queue.inc`; `kernel/fs/pty.inc`; `kernel/syscall/sys_poll.inc` |

Decided 2026-12-07 (step 14d, 0.36.0): the kernel keeps no window manager, drawing library or configuration reader;
its graphics are the console's alone (tty1's cells, drawn with the font in the kernel's tables: kernel/vt_draw.inc,
kernel/drivers/vga_gfx.inc), and its part of the graphical system is the four devices above, each a small interface
(docs/CONVENTIONS.md, "The kernel's 64 KB").

**How it starts.** The kernel starts `/bin/wm` the first time screen 7 is asked for (Alt+F7, Ctrl+Alt+F7,
Alt+Shift+F7, `chvt 7`, the shell's `wm`, which makes `ioctl(0, VT_ACTIVATE, 7)`): as a process of its own on tty1
(its messages go to the console), the kernel its parent (kernel/fs/fb.inc, `fb_start_server`). The server opens
`/dev/fb0` and asks for the VGA (FBIOMAP) and a second segment (FBIOMEM, below), becomes the window server
(`ioctl WIN_SERVE` on `/dev/win`), reads its configuration, opens its **first window, a terminal with a shell
(tty2)** (or, when the configuration has `exec-once` lines, a window for each of their commands in its place), and
shows screen 7 itself. Later switches are /dev/fb0's handshake: FB_EV_ACQUIRE (draw it all),
FB_EV_RELEASE (stop, and answer FBIORELEASED). Decided 2026-12-07: the console, tty1, is not a window any more: its
shell (init) stays on the console (Alt+F1), and the windows are the server's. When the server ends (killed), the kernel
takes the screen back, the windows' terminals hang up and the graphical windows are gone; the next Alt+F7 starts it
again.

**Its loop.** Decided 2026-12-07: the server **sleeps in `poll`** (Linux's call, 168:
kernel/syscall/sys_poll.inc) on all its sources at once and is woken the moment one has something: /dev/fb0's events
(the screen given or wanted back, a key), /dev/win's messages, the mouse's packets (/dev/mouse, "The pointer"), every terminal's master (its output), and /dev/procs,
which poll reports once whenever a process has ended, become another program or a terminal's foreground has changed
(a window's first process that has ended; the bar's title). The poll's timeout is the nearest thing due by the
clock: the cursor's next blink, a terminal's next flush, a window asked to close, the bar's look at the time (a
second at most). So nothing waits for a tick of the kernel's timer, and an idle server wakes about five times a
second (before, it looked at every descriptor a hundred times a second, and a key or a line of output could wait
a tick at each step of its way). A program's drawing message and a key also hand the server the CPU at once
(`sched_hand_to`, kernel/proc/sched.inc), and a typed key hands it on to the shell and the shell's echo back to
the server, so neither drawing nor typing is held back by programs that keep the CPU busy ("Speed", below).

**Its memory.** Decided 2026-12-10 (0.65.0): the server is a **program of two segments** (docs/EXECUTABLE.md, "Two segments"): its code in one 64 KB segment (30 032 bytes, the header and import table included: about 34 KB free), its constants, variables and stack in another (8 992 bytes of constants and data, a bss of 20 326 and a stack of 3 072: 32 390 bytes, about 32 KB free), room for the login screen and the desktop session (PLAN.md). Until then all of it, about 50 KB, shared one segment. The measuring server (-DPERDIA_PROFILE) is larger by its counters. Step/desk-wm (0.72.0) doubled WIN_MAX and WM_MAX_WINDOWS (graphical windows 4 to 8, the server's windows 8 to 16), which with the desktop session is most of the growth. A second segment from the loader was chosen over moving the variables into the FBIOMEM block: every variable would then be reached through a segment override or a second segment register loaded and put back, in code the size of the server, where the split costs the 286 nothing at run time. The seven terminals'
grids (80 x 30 cells of two bytes, 4800 bytes each) are in a **second segment**, which /dev/fb0's owner may ask for
(`ioctl FBIOMEM`, 46F2h, with the size wanted: a zeroed memory block of the server's at LDT entry 19, selector 9Fh,
freed when it closes /dev/fb0 or ends; decided 2026-12-10, it is just the grids' 33 664 bytes, no longer a 64 KB
slot). The segment starts with a header the tests read (tests/boot_test.py, `--tty N`, which finds the block through
the kernel's `fb_mem_unit`): "perdiaOS wm vt", then a word per ttyN, the offset of its grid. The font is the
kernel's, carried in the program.

**On 1 MB** (measured 2026-12-10, TECH_DEBT.md TD-180 paid by memory given in blocks: docs/PROCESSES.md, "Memory"):
the console's shell (13 KB), the server (50 KB), its grids (33 KB), libc (2.5 KB) and a shell in each of the seven
terminal windows (13 KB each) leave 194 KB of the 384 KB free: room for, say, mandel (42 KB), files (27 KB), life
(19 KB) and btop (8 KB) at once. With 64 KB slots the same machine held the server and two terminal windows. The
`wm.memory_1mb` test opens the seven windows on 1 MB and runs programs beside them.

The layering kept the move a lift, not a rewrite: the drawing library only needs a framebuffer (now a selector the
kernel gives); the layout knows only rectangles and trees; the window manager talks to terminals only through
`vt_place`, `vt_show`, `vt_repaint` and `vt_set_focus`. Step 14d then took the kernel's copy out (0.36.0).


## The desktop session

Decided 2026-12-10 (PLAN.md: "a login screen, and a second session", "the desktop session is two programs", "the
desktop's look is dark and modern"; built in step/desk-wm): the login screen starts `wm -s desktop [FILE]`
(`-s tiling` and the console's `wm` start the tiling session, unchanged). The window server's half is
`user/wm/desk.inc` (the session, the desk's kinds of window, the work area, minimising and maximising, the actions),
`desk_look.inc` (the title bars, the dots, the pointer), `desk_req.inc` (the desk's requests, icons) and
`desk_list.inc` (the list of windows); the protocol is docs/WINDOWS.md's "The desktop's protocol". The other half,
the taskbar, the launcher menu and the desktop's icons, is /bin/desk, a C program.

- **Starting.** The server starts /bin/desk as a process of its own (on tty1, none of the server's descriptors), and
  the configuration's `exec-once` lines; with no /bin/desk and no `exec-once`, a terminal window, so the session is
  usable alone. No bar is drawn; the wallpaper fills the screen.
- **Every window floats** (the floating windows' machinery: order, occlusion, shadows, save-under), in the middle of
  the work area, 320 x 240 unless a rule or a manifest says another size; `togglefloating` does nothing.
- **The look**: one piece in perdia night. A flat dark surface (colour 0); a one-line border, the line colour
  (`col.inactive_border`) or the accent for the focused window (`col.active_border`); rounded corners showing the
  wallpaper (`decoration:rounding`); the soft shadow; a title bar of the window's own surface, 18 scan lines, with
  the title at its left (bright text when focused, grey when not) and three dots of radius 5 at its right, 16 pixels
  apart: minimise (amber, 11), maximise (green, 10), close (rose, 9). The pointer over a dot shows its glyph in it: a
  bar, a square, a cross. A window with the rule `notitle` (the launcher) has no title bar and no dots.
- **The pointer**: a click focuses and raises a window (the dock is never focused); the left button on a title bar
  drags it, twice within 0.4 s maximises or restores it; on a dot minimises, maximises or restores, closes (as
  `killactive`); within 4 pixels of an edge drags that edge, within 12 of a corner along an edge drags the corner (a
  floating window's least size kept). Alt and the left or right button move and resize as in the tiling session. A
  press outside an open popup dismisses it and does nothing else. The arrow keeps its shape at the edges (decided: a
  second shape would need a second save-under of the arrow's box for a hint only).
- **Maximised** is the WORK AREA: the screen less the docks' strip (from 4 pixels above a dock's top to the bottom).
  A maximised window is fitted again when a dock comes, moves or goes; moving or resizing it ends the maximising.
- **Minimised**: hidden, out of the order of windows, kept in the list; the keyboard goes to the topmost window left.
  It comes back by the desk's restore or focus request, or Alt+Tab.
- **Keys**: the configuration's binds, and two of the session's own added when their keys are free: Alt+Tab
  (`cyclenext`, which in this session passes by the desk's windows and shows a minimised window again) and Alt+Space
  (`menu`: WIN_EV_MENU to the desk). Esc to a popup is its WIN_EV_DISMISS. Workspaces still work: the desk's windows
  are on every one.
- **The tests** (CMakeLists.txt, `desk.session`, `desk.pointer`, `desk.requests`) log in to the desktop session from
  the login screen and drive it with /bin/desktest, the tests' stand-in for /bin/desk (user/bin/desktest.c): the test floppies have no /bin/desk, which is on the system
  floppy only. The desk's own tests are `desk.bar`, `desk.no_apps`, `desk.launch`, `desk.shutdown`, `desk.zone_CET`
  and `desk.zone_AEST`.

### The desk

/bin/desk (user/bin/desk.c, with bar.c, menu.c, icons.c, apps.c, clock.c and out.c in user/desk/) is the session's
other half. It has three windows (kinds DESKTOP, DOCK and POPUP), started by the server on tty1 as its child, and it
ends when its windows go.

- **The bar** is a floating rounded bar of 624 x 32 at 8, 444, in the dock window. Of its inside, the launcher button
  is 0-39 (with the perdia logo), the middle 48-455 holds a button for each window (its application's 16 x 16 icon and
  its title), and the tray 464-607 the date and the time of /etc/TZ. A focused window's button is a pill in the line
  colour with an accent mark; a minimised window's title is dimmed. The buttons share the middle, at most 152 wide;
  under 64 a button shows its icon alone. A click focuses the window (and shows it again when it was minimised); a
  click on the focused window's button minimises it.
- **The menu** (Alt+Space or the launcher button) is a popup of 256 x 320 at 8, 120: the server's first place for a
  popup, so the server never moves it (see "Open questions" in HANDOVER.md, TD-519). It has 12 rows: a field that
  filters by name, the applications of /usr/share/apps and /apps/share/apps, then Log off and Shut down. Keys: Up,
  Down, PgUp, PgDn, Home, End, Tab, Enter, Backspace, Ctrl+U (clears the field) and Esc; the pointer chooses a row.
- **The icons** are in the desktop window, in cells of 80 x 64 from 8, 16, six to a column, each with a label on a
  pill (text cannot be drawn on the wallpaper). A click chooses an icon; a double click (within 500 ms) or Enter opens
  it. /etc/desktop (desktop(5)) lists them: an icon whose program is missing is left out, and a label is taken once.
- **Speed.** Each redraw is one write (out.c), the icons inside it as pictures (a 16 x 16 icon is 174 bytes). The
  small icons are read once and kept; the manifests are read once, after the first drawing (IDLE_MS). A change
  draws again only what it changed.
- **Shut down** is VT_ACTIVATE 1, then `reboot(REBOOT_CMD_HALT)`: the kernel writes the pfs volumes, marks them clean
  and prints "System halted." Decided 2026-12-10: perdiaOS has reboot(2), so Shut down halts the machine instead of only
  logging off.
- **The kernel's part:** VT_WMSPAWN is taken from tty1 when the caller is the window server's child
  (kernel/fs/fb.inc); the server clears a dock's inside to the wallpaper, as the desktop window's (user/wm/desk.inc).

## Screen ownership

Two screens take turns, numbered as Ctrl+Alt+Fn reaches them, as Linux's virtual terminals are: **1, the console**
(tty1 full screen, 80 x 30, scrolled by the CRTC's start address in a ring of 51 rows) and **7, the window server's**.
The screen shown owns all of video memory: switching takes the other screen off it, shows video memory from its first
byte, and **repaints everything**: the kernel the console from tty1's grid, the server its windows from its grids
(an expose for each graphical window), so nothing has to be saved. Alt+F7, Ctrl+Alt+F7, or the shell's `wm`
(`ioctl(0, VT_ACTIVATE, 7)`, Linux's `chvt 7`), shows the window server's screen (starting the server the first time);

Alt+Shift+F1 and Alt+Shift+F7 switch the screens too, and so does `chvt 1` / `chvt 7`: on an emulator the host's
desktop takes Ctrl+Alt+Fn for its own consoles (on Linux it can leave the desktop for a text console) and never passes
it on. Decided 2026-12-07: Alt+Shift+Fn, which common desktops leave unbound, is the second key for every Ctrl+Alt+Fn.
Ctrl+Alt+F1 the console. Decided 2026-12-07: plain Alt+F1 and Alt+F7 switch too, as
on Linux's text console: neither the host's desktop nor an emulator takes them.

Screen 7 is the program's that owns /dev/fb0 (kernel/fs/fb.inc: the window server, or /bin/fbtest): showing it sends
the program FB_EV_ACQUIRE, the keys go to it as events (all but the screen-switching ones), and asking for the console
sends FB_EV_RELEASE and waits for its FBIORELEASED (a second at most), as Linux's VT_PROCESS mode does. When a program
that owns /dev/fb0 opens it a second time, as /bin/login's `execve` of /bin/wm does ("The login screen"), the kernel
sends FB_EV_ACQUIRE to the owner if screen 7 is the one shown, so a program that takes the device over from another
starts with the screen to draw on.

tty1's grid is at 0800:0000 (where the tests read it); the window terminals' are in the server's second segment.

## The login screen

Decided 2026-12-10: screen 7 shows a login screen first, /bin/login (user/login/), and the window server comes after it.
- **Who starts it.** The kernel: `fb_start_server` (kernel/fs/fb.inc) starts /bin/login, not /bin/wm, the first time
  screen 7 is asked for (Alt+F7, `chvt 7`). The shell's `wm` is the exception: `ioctl(0, VT_WMSTART)` starts /bin/wm
  at once, with no login screen (`fb_direct`).
- **What it does.** login opens /dev/fb0 (the first open, so it owns the screen), reads /etc/passwd (passwd(5)), draws
  the screen and takes the keys and the mouse as events. When the password is right it does not close /dev/fb0: it
  `execve`s /bin/wm with `-s SESSION`, and the descriptor stays open across the exec, so the screen never goes back to
  the console between the two. The new server's own open of /dev/fb0 is the owner's second open: it sends
  FB_EV_ACQUIRE, and the server draws.
- **Log off.** Alt+Shift+E (the `exit` dispatcher) ends the server with status 0. The kernel reads that end as a log
  off and starts /bin/login again on screen 7; any other end (killed, a crash) leaves the console as before.
- **The sessions.** `tiling` is the window server of this chapter. `desktop` is the second session (below, "The desktop session"): the window server
  of 0.72.0 with /bin/desk, the taskbar, the menu and the icons ("The desk", below).
- **The look.** A dark screen with a dot grid, a card in the middle (the user's name and comment, the password field,
  the session choice, the Log in and Console buttons), the accent colour of the default theme, and a ring around the
  focused part. The layout constants are in user/login/screen.inc, the drawing in draw.inc; the tests (`login.*`:
  screen, session, logoff, password, hash, mouse) read the pixels and need a writable disk for /etc/passwd.

## The layout: dwindle

Each workspace's windows are the leaves of a binary tree; every inner node splits its rectangle in two halves, side by
side or one above the other. **A new window splits the focused one along its longer side** and takes the second half
(right or lower). Closing a window gives its half to its sibling: the sibling's subtree takes the parent's place. So:
one window fills the workspace; a second halves it side by side; a third halves the second top and bottom; a fourth
halves the third side by side, and so on: a dwindling spiral.

**Gaps**, as Hyprland's: `gaps_out` between the windows and the screen's edges (and the bar), `gaps_in` round every
window, so two windows are `2 x gaps_in` apart. The tree is laid out on the area under the bar made smaller by
`gaps_out - gaps_in`, and each leaf is made smaller by `gaps_in` on every side. A window's tile includes its
border (`border_size`); its terminal gets the cells that fit inside the border, the first column on a byte boundary.
**Fullscreen** (Alt+F) makes the window cover the whole screen, bar included, with no border: its terminal is
80 x 30.

With the defaults (640 x 480, bar 20 lines, gaps 4 / 8, border 2): one window is x 8-631, y 28-471; two are x 8-315 and
324-631; three halve the second at y 28-245 and 254-471. The tests check those pixels. Each terminal window's size in
cells is given to its pseudo-terminal (TIOCSWINSZ), which its programs read with TIOCGWINSZ.

## Key bindings (the defaults)

| Keys | Dispatcher | Does |
|---|---|---|
| Alt+Enter | `exec, terminal` | open a terminal window with a shell (splits the focused one; it grows from the split) |
| Alt+R | `exec, [float; size 336 324; notitle] launch` | the application launcher, /bin/launch, as a floating window in the middle of the screen (docs/APPLICATIONS.md) |
| Alt+E | `showconfig` | a floating window running `wmconf -e` on the configuration read last: its mistakes and warnings, with their lines |
| Alt+Q | `killactive` | close the focused window: its master is closed, so its terminal hangs up and its shell and the other processes of its terminal get SIGHUP; a graphical window's program is asked to close, and killed two seconds later if it has not (docs/WINDOWS.md) |
| Alt+Left/Right/Up/Down | `movefocus, l/r/u/d` | focus the nearest window wholly on that side |
| Alt+Shift+arrows | `swapwindow, l/r/u/d` | swap the focused window with that neighbour |
| Alt+F | `fullscreen` | the focused window covers the screen, or stops doing so |
| Alt+V | `togglefloating` | the focused window floats over the tiles, or is tiled again ("Floating windows") |
| Alt+C | `centerwindow` | a floating window to the middle of the screen |
| Alt+Ctrl+arrows | `moveactive, DX DY` | move a floating window (16 pixels a key) |
| Alt+Ctrl+Shift+arrows | `resizeactive, DX DY` | make it wider and taller, or narrower and shorter (16 pixels a key) |
| Alt+N | `cyclenext` | focus the next window of the workspace, floating ones too |
| Alt+Shift+E | `exit` | log off: the server ends with status 0 and the login screen comes back ("The login screen") |
| Alt+1..9 | `workspace, n` | show workspace n (sliding) |
| Alt+Shift+1..9 | `movetoworkspace, n` | move the focused window to workspace n and show it, as Hyprland does |
| Alt+F1 / F7 (or Ctrl+Alt+, Alt+Shift+) | (the screens) | the console / the window manager |

Any other key goes to the focused window: a graphical window's program (WIN_EV_KEY), or a terminal's master, as a
terminal sends it (its character; Enter is CR, Ctrl+C 03h, which the kernel makes the INTR and its SIGINT; a key with
no character as its escape sequence, ESC [ A for Up; PgUp and PgDn are ESC [ 5 ~ and 6 ~, F1 to F4 ESC [ P to S), and so to the program reading the terminal. A configuration
file's binds replace this table (below).

Directional focus picks, of the windows lying wholly on that side, the one whose centre is nearest. With four windows
(tty2 on the left half; tty3 above, tty4 and tty5 side by side below on the right) the newest, tty5, is focused at the
bottom right: Alt+Left goes to tty4, its neighbour, and a second Alt+Left to tty2, as in Hyprland.

## Floating windows

Decided 2026-12-07 (step 20; `user/wm/float.inc`): a window may **float**, as in Hyprland: it is not a leaf of
its workspace's tree, the layout does not place it, and it lies over the tiles, in the middle of the screen unless
it was moved, 320 x 240 pixels unless a rule or a manifest names a size. The launcher is one (Alt+R), and so are
the calculator and Settings (their manifests ask: docs/APPLICATIONS.md).

- **How a window comes to float**: `togglefloating` (Alt+V) on the focused window, which tiles it again too; an
  exec rule (`exec, [float; size 320 200] terminal`); a window rule for its class (`windowrule = float,
  class:calc`, `windowrule = size 256 320, class:calc`); a manifest's `float = true` and `size = WxH`
  (docs/CONFIG.md, "Rules").
- **The order.** The floating windows are kept in one order, from the lowest to the topmost (`wm_z`); the one
  that gets the focus is raised to the top. Tiles are under all of them.
- **The focus.** `cyclenext` (Alt+N) goes through every window of the workspace. Each workspace remembers its
  tile focused last: a new tile splits that one (not a floating launcher that happens to have the focus), and the
  focus goes back to it when a floating window closes.
- **Moving and resizing**: `centerwindow`, `moveactive DX DY`, `resizeactive DX DY`. A floating window's left
  edge and width are multiples of 8 pixels, it is at least 96 x 64, and it stays wholly on the screen under the
  bar (`float_fit`). `fullscreen` works on it as on a tile; while a tile is fullscreen the floating windows
  are not shown.
- **Decoration.** A **title bar**, 18 scan lines inside the border along the top: the window's title (a
  terminal's name and, for the focused one, its program, as the bar shows it; a graphical window's own title)
  and a close mark at the right (glyph 87h); the focused window's in the accent with dark text, the others' in
  the line colour. Tiles have none, as in Hyprland. A **drop shadow**: every other pixel of two strips 4 pixels
  right of the window and under it is painted in the background's colour, so what is under shows through at half
  its light (`user/wm/shadow.inc`, `decor.inc`). `decoration:drop_shadow`, `decoration:shadow_offset` (0-8)
  and `decoration:titlebar` switch and size them; a rule's `notitle` leaves one window's title bar out (the
  launcher's). A floating window's rounded corners are painted in the windows' background colour, not the
  wallpaper: nothing under a floating window is drawn through it.

### Drawing under a floating window
Decided 2026-12-07 (`user/wm/occlude.inc`). The server keeps no window's pixels, so a window under a floating
one must never draw over it. Whoever draws a window's part of the screen says which window (`occ_begin`,
`occ_end`), and between the two the drawing library leaves out the rectangles of the floating windows above it:
a filled rectangle (so every line, ellipse, frame and piece of wallpaper) is cut into the pieces round each of
them; a run of character cells is drawn whole where none touches it, a cell wholly under one is left out, and a
cell cut by a floating window's top or bottom edge is drawn a scan line at a time (the sides are on whole bytes,
so no cell is cut from the side); a bitmap is drawn row by row. With no floating window on the screen all of this
is one comparison. So a terminal scrolling under the calculator updates the part of itself in sight, and its
cursor is not drawn while a floating window covers its cell. **A terminal with a floating window (or its shadow)
over its cells does not scroll by copying pixels** (the floating window's would move too): it draws its cells
again, which jump scroll paces as it does any slow flush.

A **shadow** is kept right the same way: everything drawn between `occ_begin` and `occ_end` is noted as one
rectangle, and `occ_end` lays the shadow of every floating window above again over it (laying the checkerboard
twice changes nothing).

### What a floating window uncovers
When a floating window closes, moves or is resized, what it covered is **repaired** (`wm_repair`: the
wallpaper, the borders, the terminals' cells, and for a graphical window an expose that names the part), each
piece once: a move repairs only the old rectangle less the new one. Or it is **put back from save-under**
(`user/wm/saveunder.inc`): when the topmost floating window opens over a workspace that stays as it is, the
pixels it is about to cover (its rectangle and its shadow's, in whole bytes) are copied to video memory off the
screen, and copied back when it goes, a read and a write a byte through the latches, with no expose sent to
anyone. The copy is dropped the moment a lower window draws anything inside its rectangle (in sight or not),
when another floating window is raised or opened above its owner, and when the workspace or the screen changes;
the window is then repaired like any other. It holds 14 592 bytes a plane: a window of 336 x 324 with its shadow
(the launcher's size is chosen to fit); larger windows are always repaired.

Decided 2026-12-07, measured with QEMU at a 286's pace (`-icount shift=8`; the launcher opened over two
terminal windows full of text and closed with Esc, eight times; the kernel's jiffies counted against the server):
the eight open-and-close rounds cost the server **61 jiffies with save-under and 68 with repair** (most of either is
the launcher's own text and the animations; the difference, a little under a jiffy a round, is the two terminals'
cells and borders drawn again against one copy out and one back). So save-under is used whenever the window fits
it; what it saves beyond the count is that no program under the window is asked to draw (a clock, a picture half
drawn), and on a real VGA, where an access to video memory costs far more than an instruction, a copy's two
accesses a byte against a repair's glyphs (TECH_DEBT.md TD-231: measured in instructions only).

## The pointer

Decided 2026-12-07 (step 20, its second part; `user/wm/pointer.inc`, `cursor.inc`; docs/MOUSE.md has the
kernel's side): the window server reads `/dev/mouse`, one more source of its poll, and keeps a pointer. A machine
without a mouse has no pointer and nothing else changes; with one, the arrow appears in the middle of the screen
at the mouse's first movement or click.

| The mouse | Does |
|---|---|
| a click on a window | gives it the focus; a floating window is raised |
| a drag of a floating window's title bar | moves it |
| a click on its close mark | closes it, as `killactive` does |
| a drag of its border within 16 pixels of the bottom-right corner | resizes it |
| Alt and the left button, Alt and the right button, anywhere on a floating window | `bindm = $mod, mouse:272, movewindow` and `bindm = $mod, mouse:273, resizewindow`, Hyprland's two mouse binds: move it, resize it |
| a click on a workspace's number in the bar; the wheel over the bar | shows that workspace; the next one (towards the user) or the one before |
| the pointer, its buttons and its wheel over a graphical window's inside | are the program's: `WIN_EV_POINTER` (below); the wheel comes as the keys Down and Up |
| a left click in a terminal whose program asked for it (the launcher) | is written to the program: a click on a line of the launcher runs that application |

- **The arrow** is 12 x 16 pixels, an outline in the theme's background colour round a fill in its brightest,
  drawn with **save-under**: the bytes it is about to cover (3 on each of 16 scan lines) are copied through the
  latches to FF00h of each plane, the arrow is drawn in write mode 3 (two passes, two colour changes), and the
  bytes are copied back to take it off: about 290 accesses to video memory a move.
- **Nothing draws over it.** Every routine of the driver that writes video memory, or copies from it (a
  terminal's scroll, a floating window's save-under, a pushed workspace), first says where (`cur_guard_box`,
  `cur_guard_draw`); when that touches the arrow, the arrow is taken off first, and the server's loop puts it
  back before it sleeps. With the arrow elsewhere a guard is a few comparisons. So the arrow is never copied
  along by a scroll and never left with a hole under it (test `wm.pointer`: a long file scrolls under it).
- **A drag is an outline.** While a button holds a floating window, the window's outline is XORed into the
  picture and follows the pointer (`anim_outline`; taken off at the start of each pass of the loop and put back
  at its end, so nothing is drawn under it); the window itself moves once, when the button is released
  (`wm_float_move`, `wm_float_resize`: on whole bytes, on the screen). A window drawn again at every step of
  the mouse would cost a 286 the drag.
- **Movement.** `input:accel_profile = adaptive` (the default): 6 counts or more in a packet are doubled, 16 or
  more tripled; `flat`: a count is a pixel (the tests use it). `input:follow_mouse = 1` gives the focus to the
  window the pointer comes over (Hyprland's setting; off unless a configuration says so).
- **Pointer events** (docs/MOUSE.md, docs/WINDOWS.md): a graphical window's program is sent `WIN_EV_POINTER`
  (the pointer's place in the window's inside, the buttons held) while the pointer moves over its inside, when a
  button is pressed there, and from a press there until every button is released, wherever the pointer goes (a
  grab). libui's buttons, toggles, fields and lists so work with the mouse (tests `calc.pointer`,
  `settings.pointer`, `files.pointer`).
- **A click for a terminal's program.** A program asks with xterm's `ESC [ ? 1000 h` (`user/wm/ansi.inc`); a
  left click on one of its cells is then written to it as three characters: GS (1Dh), 33 + the column, 33 + the
  row. Decided 2026-12-07: not xterm's own report (`ESC [ M` and three bytes), because a terminal's input here
  is keys, which the kernel makes of what a master writes (kernel/fs/pty.inc), and an ESC that starts no key's
  sequence is the Esc key. The launcher asks and reads it, and so do libtui programs (edit's menus); a shell does not ask and is sent nothing.
  libtui programs also send `ESC [ ? 1006 h` (SGR reports), which the server ignores until it reports in that form.
- **The mouse in a terminal** (0.76.0, as xterm's). Three DEC private modes, set with `ESC [ ? n h` and reset with
  `ESC [ ? n l`: 1000 reports presses and releases, 1002 also the moves while a button is held, 1006 writes the reports
  in the SGR form: `ESC [ < b ; x ; y M` for a press (and a drag, and a turn of the wheel) and `m` for a release, x and
  y the cell counted from 1, b the button (0 left, 1 middle, 2 right, 32 added in a drag, 64 the wheel up, 65 down).
  With 1000 and no 1006 only the left press is reported, as the GS click above. A press on the terminal's cells starts a
  **grab** that lasts until every button is released: releases and drags go to the terminal wherever the pointer is,
  their cell held to its edges, as a graphical window's program has the pointer. The wheel is reported only in the SGR
  form. The modes are **reset** at ESC c, when a held window's program has ended, and when the terminal's foreground
  group is no longer the one that set them, so a program killed before it could turn them off leaves the shell no
  reports. Each report is one write, which the kernel takes whole or drops whole (kernel/fs/pty.inc). The console does
  not report the mouse (TD-507). user/wm/term_mouse.inc's header is the source.
- **The modifiers held** at a click come from the kernel: `ioctl(fb, FBIOGMODS)` (46F3h; no key's event comes
  with a click).

**Measured** 2026-12-07 with QEMU at a 286's pace (`-icount shift=8`; the kernel's jiffies counted against the
server): 300 movements of the pointer over an idle screen cost the server 52 jiffies, **1.7 ms a movement**, of
which the arrow's drawing is the smaller part (the rest is a pass of the server's loop: the packet read, the
poll's table, the clock: TECH_DEBT.md TD-266); `cat` of the 256-line file with the pointer on the terminal
and the mouse moving all the while takes 1.82 s against 1.63 s with the mouse still, the server's share 78
jiffies against 58: the arrow is lifted for every flush that scrolls and drawn again.

## A shell in every window

Decided 2026-12-07: every terminal window is a terminal emulator on a pseudo-terminal, as a Wayland terminal's window
is (user/wm/term.inc): for each window the server opens `/dev/ptmx`, whose terminal is one of `/dev/tty2` to
`/dev/tty8` (TIOCGPTN gives n; the window is named "ttyn"), and forks a child that closes the server's descriptors,
starts a session of its own (setsid), opens the terminal as descriptors 0-2, makes it its controlling terminal
(TIOCSCTTY: its process group in the terminal's foreground) and runs `/bin/sh` as "sh" (not a login shell: it shows
only its prompt). The terminal is a terminal device like any other (kernel/tty.inc): its own input queue, line,
modes, signal characters and foreground group (the shell keeps its own history: user/sh/edit.inc), so
Ctrl+C reaches the foreground job of the terminal whose window has the focus, and nothing else. What its programs
write, the server reads from the master and writes to the window's grid through its ANSI reader: drawn when the
window is on the screen, kept in the grid when not (another workspace, the console shown).
- **Alt+Enter** opens such a window with a shell; the server is the shell's parent.
- **The shell's end closes its window** ("exit", or a signal), as a terminal window closes with its shell: the server
  sees the ended child in /dev/procs, collects it (wait4) and closes the window.
- **`exec, X`** (Alt+R: `exec, [float; ...] launch`) opens a window the same way but starts `/bin/X` (or the path
  X, with the words after it as arguments) in place of the shell. The window closes when that process ends as the
  program it started as (the launcher left with Esc, or after it asked for an application). A window opened by a
  **spawn request** (the launcher's: "The launcher asks", below), or one whose process ended as another program
  (a launcher typed in a shell, which becomes the application by execve), **holds**: it shows "[press a key to
  close]" and closes at the next key, so the program's output can be read.
- **Alt+Q** closes the focused window; the server closes its master, so the terminal **hangs up**: every process whose
  controlling terminal it is gets SIGHUP (whose default action ends it) and SIGCONT, and loses the terminal; its open
  files of it give the end of file to read and -EIO to write, and another window may use the unit at once
  (docs/PROCESSES.md, "Signals"). A window's shell ends at the end of its input (Ctrl+D on an empty line), and its
  window closes.
- **The keys** come to the server from /dev/fb0 in order, so Alt+Enter, Alt+arrows and the keys typed after them are
  taken in turn while programs run in any window.
- **The bar's title** names the focused window's terminal and the program in its foreground: "tty2 - sh",
  "tty3 - spin" (the leader of the terminal's foreground group, TIOCGPGRP on the master, found in /dev/procs). Each
  terminal keeps the name of its own program (`vt_t.program`, found for every window whenever /dev/procs changes), so a
  floating window's title bar names it too while another window has the focus (TD-264).

## The bar

Decided 2026-12-07 (step 15a): the bar is **pills floating on the wallpaper**, in the manner of Waybar's islands,
not a strip: 20 scan lines of wallpaper across the top with rounded pills in the theme's background colour, each 16
scan lines tall (a line of text) and 2 from the top (`user/wm/bar.inc`). The bar keeps its 20 scan lines, so the
tiles are where they were.
- **Left, the workspaces**: one pill (x 8-223), the nine numbers 24 pixels apart; the one shown on a pill of its own
  in `col.active_border` (the accent, its number in the background's colour), the others bright with windows and dim
  when empty.
- **Middle, the title** of the focused window (`tty2 - sh`, `tty3 - spin`: the program in that terminal's
  foreground; a graphical window's own title) in a pill as wide as its text: centred on the screen when it fits
  there between the workspaces and the modules, as near to that as it fits when not, cut when too long.
- **Right, the modules** (`user/wm/modules.inc`), each a pill with an icon in its accent colour and a value, set
  against the right end, 8 pixels apart:

| Module | Shows | From | Icon (font), colour |
|---|---|---|---|
| `cpu` | the CPU's use in the last second, ` 37%` | 100 % less the idle share of the ticks: `/dev/procs`' record of pid 0, which the server reads anyway (as /bin/btop works it out) | 80h, pink 13 |
| `memory` | the memory in use, ` 448K` | `sysinfo`: total less free, conventional and extended | 81h, violet 12 |
| `date` | the date as `bar:date_format` says (`%d %b`: ` 07 Dec`) | `time()`: the real-time clock, which keeps UTC, as the zone in /etc/TZ makes it (lib/tz.inc, "Time zones") | 82h, yellow 11 |
| `clock` | the time as `bar:clock_format` says (`%H:%M`: ` 10:15`) | the same | 83h, cyan 14 |
| `network` | ` .15` when the interface is up (the last part of its address), ` off` when not | the state line of `/dev/net`, read before any request: "up 10.0.2.15" or "down" (docs/NETWORK.md) | 85h, lime 10 |
| `volume` | the sound card's master volume, ` 50%` | the first byte of `/dev/mixer` (docs/SOUND.md); **left out** on a machine with no Sound Blaster 16 (the open fails, ENODEV) | 86h, rose 9 |
| (the notice) | how many mistakes the configuration read last had | `conf_parse`'s count | 84h, black on yellow 11 |

  `bar:modules = cpu, memory, date, clock` (the default) says which are shown, from left to right. The notice is
  not a module to list: it appears by itself, left of the others, while the configuration has mistakes (their text
  is on the console, and in a window: the `showconfig` dispatcher, Alt+E, opens one running `wmconf -e` on the file read last,
which prints the mistakes and warnings with their lines; decided 2026-12-10). Decided 2026-12-07: **a module is one record of
  a table** (`bar_mods`: its text's routine, the characters that text always has, its icon, its colours) and a name
  in `lib/conf_wm.inc`. Decided 2026-12-07 (step 20): the network's and the volume's modules
  (`user/wm/modules_dev.inc`) read their devices at the once-a-second look (an open, a read and a close each;
  neither ever waits) and are **not in the default list**: on 640 pixels the four default modules leave the
  title just room enough; `bar:modules = network, volume, clock` shows them. A module that would reach into the
  workspaces is left out. Decided 2026-12-10 (TD-210, TD-265): when what is left of the bar beside all nine workspaces
  is too little for a title (9 characters, a shell's "tty2 - sh"), the bar is **compact**: it shows only the workspaces
  that hold a window and the one shown (a pill of 24 pixels each, from the left; the pointer's click on a number
  finds them: `bar_ws_at`), the modules are placed again with the room that frees, and the bar is drawn whole when
  that set changes. A title that is still too long ends in three dots. The date's and the clock's texts are made
  from formats, strftime's letters (`%a` the weekday's name, `%b` the month's, `%d` and `%e` the day, `%H` `%M` `%S`
  `%m` `%y`, `%Y`, `%%`; 14 characters of output at most), so the pill is as wide as the text: `bar:date_format = %a %e %b`
  (` Mon  7 Dec`). The network's and the volume's modules still read their devices once a second (TD-265's last
  part, the kernel telling the server when the state changes, is left).

**A pill** is a rectangle of whole cells whose two ends are half circles of radius 8: one cell each, where each of
the 16 rows loses 5, 3, 2, 1, 1, then no pixels. Text is drawn opaque on the pill's colour in the cells between the
ends; a module's icon is drawn in the left end's cell and that cell's corner pixels are then given back to the
wallpaper.

**Only what changed is drawn.** The bar remembers what it shows (each workspace's state, the title and its pill,
each module's text). `wm_bar_paint`, called after every change of windows, focus or workspace, draws the
workspaces whose state changed and the title if it changed, nothing else. The modules are looked at once a second
(`wm_idle`): each text has a fixed length, so its pill never changes, and only a text that differs from the one
shown is drawn, over itself: a few glyphs, with nothing rubbed out first and so no flicker. The whole bar is drawn
only when the screen comes back from the console, a fullscreen window uncovers it, or a configuration is read.

## The wallpaper

Decided 2026-12-07 (step 15a): behind the windows and the bar there is a **dithered gradient**, not a flat colour
(`user/wm/wallpaper.inc`). The screen has 16 colours, so a shade between two of them is made by mixing their
pixels with Bayer's ordered dither: a pixel at (x, y) takes the second colour when an 8 x 8 matrix's number at
(x mod 8, y mod 8) is below the level wanted on its scan line (0-64).

| `wallpaper:kind` | What |
|---|---|
| `gradient` (the default) | from `wallpaper:top` per cent of the second colour (`wallpaper:color`) on the first scan line to `wallpaper:bottom` per cent on the last, over the first colour (`misc:background_color`) |
| `pattern` | `wallpaper:top` per cent everywhere |
| `solid` | the first colour alone |

The default is the theme's background (0) with its line colour (8), 32 % at the top (so the bar's dark pills stand
out) falling to 8 % at the bottom: dark, and quiet behind text.

**It costs what one colour costs.** The matrix is 8 pixels wide and a byte of a plane is 8 pixels, so a scan line
of wallpaper is one byte repeated (480 bytes, worked out when the settings change); and colours 0 and 8 differ in
plane 3 alone. Set/reset fills the planes where the two colours agree and the byte written goes to the others, so
`REP STOSW` paints 16 pixels of all four planes with each write. (A pair of colours where the first has a 1 and the
second a 0 in some plane takes a second pass for those planes, as a glyph does.) A rectangle's first and last
bytes go through the bit mask, a column each. Decided 2026-12-07, measured in QEMU with `-icount shift=8` (twenty
paints of the area under the bar, 640 x 460 pixels, 36 800 bytes a plane): **the wallpaper 6.5 ms**, the same area
copied through the latches (write mode 1, as a pattern kept in video memory off the screen would be) 11 ms, and a
fill in one colour by `gfx_fill_box` (`REP STOSB`) 11.5 ms. So the pattern is painted with set/reset and nothing
is kept off the screen: a latch copy reads and writes every byte, a set/reset fill only writes it.

**The hook.** `draw_fill` (`user/wm/draw.inc`) paints the wallpaper, clipped, when its colour is `DRAW_WALLPAPER`,
and `wm_background` holds that unless the wallpaper is solid: every "fill with the background" and every rounded
corner (`draw_corners`) so paints the wallpaper with no code of its own; `wallpaper_paint` (SI = a rectangle) is
the same by name. The pattern is anchored to the screen, so any rectangle painted again fits what is round it.

## Themes

Decided 2026-12-07 (step 15a): perdiaOS's 16 colours are **"perdia night"** (`lib/palette.inc`, shared by the
kernel and the window server): near-black, cool grey text, neon accents, **numbered in ANSI's order** so that a
terminal's colour n is palette entry n. Each number keeps a role in every theme:

| | | | |
|---|---|---|---|
| 0 background `#05060a` | 1 red `#be123c` | 2 green `#65a30d` | 3 amber `#d97706` |
| 4 indigo `#4f46e5` | 5 magenta `#c026d3` | 6 teal `#0ea5c6` | 7 text `#c3ccd8` |
| 8 lines, borders, dimmed `#343e5c` | 9 rose, an error `#fb7185` | 10 lime, good `#a3e635` | 11 yellow, a warning `#fbbf24` |
| 12 violet `#a78bfa` | 13 pink `#e879f9` | 14 cyan, **the accent** `#22d3ee` | 15 bright text `#e6edf3` |

Surfaces are 0; borders and separators 8; text 7, headings 15; focus and selection 14, with text in 0 on it;
12 and 13 the second accents.

A **theme** changes the shades, not the roles: a `palette { color0 = rgb(...) ... color15 = rgb(...) }` section in
a configuration file (`user/wm/theme.inc`). `/etc/themes` holds `night.conf` (the default, written out),
`classic.conf` (the IBM PC's sixteen colours) and `paper.conf` (a light theme). `/etc/wm.conf` chooses one with
`source = /etc/themes/NAME.conf`; `wm /etc/themes/NAME.conf` shows one at once. The window server writes the DAC
itself (it has the VGA's ports while it has the screen) when the screen comes to it and when a configuration is
read; the kernel loads its own colours again when the console takes the screen back, so the console is always in
perdia night. A configuration's `rgb()` becomes the nearest of the theme's 16 once the whole file, and the file it
sources, has been read. A graphical program that draws with a colour's number gets that number's shade in the theme
and may ask what it is: libwin's `win_theme` (decided 2026-12-10, TD-211: the server tells the kernel the 48 bytes with
`ioctl WIN_THEME_SET` whenever it has a theme, and a program's `/dev/win` descriptor asks with `WIN_THEME_GET`;
kernel/fs/win_theme.inc keeps them; **not a file in /tmp**, which would take a 64 KB memory slot on a 1 MB machine).
The console (tty1) stays in the kernel's colours.

## Speed

Decided 2026-12-07: the window server is written to be **fluid on a 286 with a slow VGA**: it never
waits for the clock when there is work, never draws what is on the screen already, never draws the same pixel
twice, and programs the VGA as seldom as the picture allows. What that means, part by part:

- **No waiting.** The loop sleeps in poll and the kernel wakes it for each event ("Its loop", above); the kernel
  hands the CPU along the chain key, server, shell, server (docs/PROCESSES.md, "Sleep and wakeup").
- **Terminals note, then draw** (user/wm/vt.inc, vt_draw.inc). Writing to a terminal changes its grid and notes what
  changed: for each row the span of changed columns, and how many rows the text has scrolled. Plain text is written
  a run at a time, not a character at a time. `vt_flush` then makes the screen match in one go: the pixels move
  up **once** by all the rows scrolled (write mode 1, REP MOVSB through the latches), and each row's changed span is
  drawn in one call. When half the rows or more are new, nothing is moved and the terminal is drawn whole.
- **Jump scroll** (user/wm/term.inc). A terminal is flushed at once when it has been quiet (a typed character is
  on the screen at once), then not again until 2 jiffies and the time its last flush took have passed, while the
  server goes on reading. So under a flood (`cat` of a long file) each flush shows all the lines that came since
  the last, and however slow the machine the server spends less than half its time drawing: a slower VGA shows
  fewer, larger jumps, not a slower `cat`.
- **The VGA** (user/wm/vga.inc). Fills use write mode 3: the set/reset colour goes where the written byte has a 1,
  so ragged edges need no bit mask writes and a line or an ellipse of hundreds of runs programs the VGA once. Text
  is drawn opaque in one pass of 16 writes a cell for every attribute whose paper has no bit its ink lacks (set/reset
  on the planes where the two colours agree; two passes otherwise); a run of blanks is a REP STOSB a scan line; a
  whole row of cells is one call that programs the VGA only when the attribute changes. The write mode, the
  set/reset colour and its enable are cached, so a register is written only when it changes.
- **Painting without flicker** (next section).
- **The relay.** A window's reader sleeps on its window's channel (no wake at every tick); the kernel copies
  messages into its ring in blocks; a graphical window's drawing does not take the terminal's cursor off and on.

On the PS/2 itself the server is measured by its measuring build (user/wm/prof.inc: each kind of work's time on
the fine clock and the video memory bytes it moves), through `tools/ps2_check.py --speed`: docs/SPEED.md.

**Measured** with `tools/wm_bench.py` (QEMU `-icount shift=8,align=on`: 256 ns an instruction, about a 286's pace,
in real time; "jiffies" are the 10 ms ticks the kernel counted against the server). It measures instructions, not
a real VGA's bus, where the gains in video memory accesses count for more (TECH_DEBT.md TD-231).

| Workload | Before (0.36.1) | After |
|---|---|---|
| `cat` of a 256-line file (16 KB) in a full-width window | 5.39 s; server 476 jiffies | 1.62 s; server 59 jiffies (the floppy's reading is most of the rest) |
| The workspace drawn whole, two terminals (Alt+F, eight times) | 112 jiffies: 140 ms each | 27 jiffies: 34 ms each, with the wallpaper's gradient and the bar's pills, which 0.36.1 had not (21 jiffies, 26 ms, over a flat background and the old bar) |
| A typed key to its character in the window, machine idle | median 13.4 ms, worst 22.3 | median 4.0 ms, worst 6.1 |
| The same while /bin/spin keeps the CPU busy | median 62.9 ms, worst 72.2 | median 4.5 ms, worst 12.9 |
| /bin/btop drawing itself for 5 s | 17 jiffies | 4 jiffies |
| /bin/mandel drawing the set (the server's part) | 235 jiffies of 20.9 s | 153 jiffies of 19.6 s |
| The fast tour, `demo -f` (all the programs) | 68.1 s; server 783 jiffies; machine busy 50.6 s | 65.6 s; server 468 jiffies; busy 47.1 s |
| Idle | a hundred passes a second | about five wakes a second |

### Painting without flicker
Decided 2026-12-07 (user/wm/paint.inc). Until then every change of layout filled the whole area under the bar
with the background, cleared every window and drew it again: everything flashed. Now:
- The server remembers each window's tile **as it is on the screen**. After a change of layout a window is drawn
  whole only when its tile is not the one on the screen (new, moved, resized, or it was hidden); a window where it
  was keeps its pixels and only its border is drawn again (the focus may have moved). A third window opening
  beside the first leaves the first untouched.
- The wallpaper is painted only in the **gaps**: the area under the bar less the windows' tiles (a region, a list
  of rectangles: user/wm/region.inc), a rectangle at a time (`wallpaper_paint`). It is anchored to the screen,
  so each piece fits the pattern round it, and its painting goes through the driver's cached registers, so the
  pieces program the VGA once.
- A terminal's inside is never cleared: its cells are drawn opaque, and only the **slack** round them (the inside
  less the cells: a few pixels at the left, right and bottom) is filled.
- A graphical window's inside is cleared once when the window is drawn whole, and its program gets an expose; when
  only a part is damaged, that part is cleared and the expose names it (docs/WINDOWS.md, "Events"). `wm_repair`
  draws one damaged rectangle of the screen again: the background's part, the borders, the terminals' cells and the
  graphical windows' parts in it (the bar is drawn whole when the rectangle touches it: its text is drawn in whole
  cells). A program asks it for its own window with WIN_REQ_INVALIDATE; whatever covers
  windows for a while later (a floating window, a pointer) calls it when it goes.
- `wm_paint_forget` says that no window on the screen is known to be right: when the console gives the screen back,
  after a workspace's sliding frames, when a configuration is read. The bar keeps its own memory of what it shows
  (`wm_bar_stale`: "The bar").

### Off-screen video memory
Mode 12h shows 640 x 480: 38 400 bytes of each plane's 64 KB (0000h-95FFh). The other 27 136 bytes a plane
(9600h-FFFFh) are not shown and can hold pixels to copy from with write mode 1, four planes at a time. Decided
2026-12-07: the server's own drawing uses **none** of it (a glyph cache there was weighed and left out: copying a
cached glyph through the latches costs 16 reads and 16 writes of video memory a cell, drawing it from the font in
the server's memory 16 writes; user/wm/vga.inc). The map, for the branches that want it:

| Bytes of each plane | Use |
|---|---|
| 0000h-95FFh (38 400) | the screen: 480 scan lines of 80 bytes |
| 9600h-C5FFh (12 288) | free (the wallpaper keeps nothing here: painting it with set/reset was measured faster than a latch copy, "The wallpaper") |
| C600h-FEFFh (14 592) | **save-under**: what the topmost floating window covers, rows of whole bytes one after the other (`user/wm/saveunder.inc`, "What a floating window uncovers"). The first 8 KB are also what `anim_measure` copies about, once, before any window floats |
| FF00h-FFFFh (256) | what the **pointer's arrow** covers (`user/wm/cursor.inc`: 3 bytes on each of 16 lines, 48 of the 256) |

Whoever takes a range writes it here. The console (the kernel's screen 1) scrolls through all 64 KB as a ring, so
nothing off-screen survives a switch to the console: `wm_paint_forget`'s callers fill their ranges again when
the screen comes back (FB_EV_ACQUIRE).

## Animation within a 286's budget

A 16 MHz 286 on an 8- or 16-bit VGA writes roughly a megabyte a second to video memory, and a glyph costs 16
writes: drawing a full terminal takes tens of milliseconds. So a frame of an animation is never a window's
contents. Decided 2026-12-07 (step 20; `user/wm/anim.inc`):

- **A frame is an outline XORed into the picture** that is on the screen: a frame 2 pixels thick, in the accent
  colour (the VGA's logical-function register set to XOR; each byte read, then written). XORing it again takes
  it away exactly, so a frame costs about a thousand bytes for a large window, needs no repaint, and leaves every
  pixel as it was (the save-under copy stays true). When the last frame is gone the screen is painted as it will
  stay, each window once.
- **By the clock, not by frames.** An animation has a duration (100 ms unless a configuration says otherwise).
  Each frame is drawn where the clock says its rectangle is by now, stays for a tick of the timer (10 ms), and is
  taken away; the animation ends when its time is up. A fast machine shows ten frames, a slow one two or three,
  and neither takes longer.
- **A key ends it at once**: the wait between frames is a poll on /dev/fb0, so typing is never held up.
- **What moves** (`wm_paint_all` gathers the tracks before it paints): a window that opens **grows** from the
  middle of the edge where its split is (a floating window from its centre) into its place; one that closes
  **shrinks** into its centre; the windows that stay but get another place (the tiles closing up, a window made
  fullscreen) **glide** there, all in the same frames; the launcher **pops in** as a window opening does.
- **A workspace switch slides.** On a machine fast enough, the picture under the bar is **pushed out sideways** a
  few columns of bytes at a time (a copy through the latches; the wallpaper painted in what it leaves; to a
  higher number everything goes left), then the new workspace is painted. Else, or when a fullscreen window is in
  the way, only the outlines of the new workspace's windows come in from the side.
- **The speed is measured**, once, when the server first has the screen (`anim_measure`): copies of 4 KB through
  the latches in video memory off the screen, counted for two jiffies. The pushed picture, the one costly
  animation (up to four copies of 36 KB), runs only on a machine that copies 16 KB a jiffy or more; the outlines
  run on any machine.

| `animation = NAME, ONOFF, SPEED` | What |
|---|---|
| `windows` | windows open and close |
| `windowsMove` | windows glide to their new places |
| `workspaces` | the workspace switch |
| `layers` | the launcher's pop (a floating window with no title bar; Hyprland's name for what rofi is) |
| `global` | all four |

Measured 2026-12-07 with `tools/wm_bench.py` (QEMU at a 286's pace), before and after step 20: the fast tour
(`demo -f`) 65.5 s and 65.9 s, the server's share 443 and 528 jiffies; `cat` of the 256-line file 1.63 s both
times (57 and 60 jiffies); a typed key to its character 3.9 ms both times; eight fullscreen switches of two
terminals 25 and 60 jiffies of the server's time in the same 4.8 s (the glide's frames: an animation fills its
100 ms with as many frames as the CPU draws, which on a slow machine is the server's whole time for that tenth of
a second; `animations:enabled = false` gives it back).

The lines go in the `animations { }` section, as Hyprland's do; ONOFF is 1 or 0; SPEED is the duration in
tenths of a second, `1` or `1.5` (held to 20-500 ms); what a Hyprland file has after the speed (a curve, a
style) is read and not used. `animations:enabled = false` switches all of them off.

## Configuration: /etc/wm.conf

The window server reads a configuration file in Hyprland's syntax (docs/CONFIG.md) **when it starts**:
`/etc/wm.conf`, or the file its argument names. The shell's `wm FILE` names another file through
`ioctl(0, VT_WMCONFIG, path)` (56F0h, perdiaOS's own request on the terminal; TD-091): decided 2026-12-07, the kernel
keeps the name as the server's argument when it is still to be started, or passes it on to the running server as a
message on /dev/win, which reads it at once and lays the windows out and draws them again with the new settings. A
file that cannot be opened changes nothing (the shell's `wm` says why: `wm: /etc/nope.conf: No such file or
directory`); a missing `/etc/wm.conf` leaves the defaults, silently.

Reading a file **starts from the defaults**: what it does not set keeps its default, and its first `bind` clears
the default binds, so a file's binds replace them, as in Hyprland. Each mistake is printed once on the server's
standard output, the console: `wm: /etc/wm.conf:12: unknown key: NOPE`; the line is skipped and the rest is read.

How it is read (`user/wm/config.inc`, `config_read.inc`): a line at a time (decided 2026-12-10, TD-090: 128 bytes of the file are read at once into a record, cut into lines of 255 characters at most, and each goes to `conf_feed`, `lib/conf.inc`, which calls `wm_config_event` for each setting, bind and mistake; a file of any length, its last line with no line feed); a line `source = FILE` is read in its place, three files deep. A setting is
stored by `conf_wm_set` (`conf_table_set` and a check of the settings that are a choice of words) through `lib/conf_wm.inc`'s key table, the **one list of the window manager's settings
and dispatchers**, which `/bin/wmconf` includes too; `wm_config_apply` then gives the window manager its byte. A
bind's dispatcher and argument are checked by `conf_wm_bind_check` (also shared) and added with `wm_bind_add`.

| Setting | Default | Window manager's value | Meaning |
|---|---|---|---|
| `general:gaps_in` | 4 | 0-32 | pixels round every window |
| `general:gaps_out` | 8 | 0-64 | pixels to the screen's edges |
| `general:border_size` | 2 | 0-8 | the border's thickness |
| `general:col.active_border` | `rgb(22d3ee)` | palette 14 | the focused border's colour, and the accent of the bar, the launcher and the cursor (cyan) |
| `general:col.inactive_border` | `rgb(343e5c)` | palette 8 | the others' (the line colour) |
| `decoration:rounding` | 3 | 0-4 | the corners' radius |
| `animations:enabled` | true | 0 or 1 | the animations, all of them |
| `animations:animation` | every kind on, 100 ms | NAME, ONOFF, SPEED | one kind's switch and duration ("Animation within a 286's budget") |
| `decoration:drop_shadow` | true | 0 or 1 | a shadow under floating windows |
| `decoration:shadow_offset` | 4 | 0-8 | how far right and down it lies, in pixels |
| `decoration:titlebar` | true | 0 or 1 | title bars on floating windows |
| `input:accel_profile` | `adaptive` | adaptive, flat | whether a fast movement of the mouse goes further ("The pointer") |
| `input:follow_mouse` | 0 | 0 or 1 | the window under the pointer gets the focus |
| `misc:background_color` | `rgb(05060a)` | palette 0 | the wallpaper's first colour |
| `wallpaper:kind` | `gradient` | solid, gradient, pattern | what is behind the windows ("The wallpaper") |
| `wallpaper:color` | `rgb(343e5c)` | palette 8 | the wallpaper's second colour |
| `wallpaper:top`, `wallpaper:bottom` | 32, 8 | 0-100 | the second colour's share, in per cent, on the first and the last scan line |
| `bar:modules` | `cpu, memory, date, clock` | up to 8 names | the bar's modules, from left to right ("The bar") |
| `bar:date_format`, `bar:clock_format` | `%d %b`, `%H:%M` | strftime's letters | what the date and the clock show ("The bar") |
| `palette:color0` ... `palette:color15` | perdia night | 6 bits a channel | the theme ("Themes") |
| `source` | none | a path | a second file read after this one: a theme |

Decided 2026-12-07: a number outside the window manager's range is held to it, not refused (a `rounding = 10`
written for Hyprland on a large screen draws the largest corner here, 4); a colour, written as Hyprland writes one,
becomes the nearest of the theme's 16 (`draw_nearest_colour`: the smallest sum of squared differences at the DAC's 6
bits; the palette's own colours come back as themselves), worked out when the whole file has been read, so with the
palette the file itself sets. A wallpaper's kind or a module's name that is not one of the words above is a mistake. `general:layout`, `decoration:dim_inactive` and the
other `input:` settings are read (so a Hyprland file has no errors) and not used; `/bin/wmconf` says so, and says a number held to its range, with a warning (TD-093; a colour that becomes the nearest of 16 is the part left).

Binds: modifiers `ALT`, `SHIFT`, `CTRL`/`CONTROL`, `SUPER` read as ALT; key names as docs/CONFIG.md lists them;
`bindm` lines bind a mouse button (`mouse:272` left, `273` right, `274` middle) to `movewindow` or
`resizewindow`.
Dispatchers: `exec` (`terminal`, or nothing: a shell's window; any other command: a window running it, the
commands and their rules kept in 1 KB (up to 8 words of a command are passed on as its arguments); a rule in brackets before the command, `[workspace N silent; float;
size W H; notitle]`, says where and how its window opens, and a `windowrule` setting does so for a graphical
window's class: docs/CONFIG.md, "Rules"), `killactive`, `movefocus` and `swapwindow` (`l r u d`),
`workspace` and `movetoworkspace` (1-9), `fullscreen`, `togglefloating`, `centerwindow`, `moveactive` and
`resizeactive` (two numbers of pixels, `16 0` or `-16 0`; 16 different moves at most), `cyclenext`, `exit` (ends the
server with status 0: log off). The binds
table holds 56.

## How the tests check it

`tests/boot_test.py` drives QEMU like a person: `--keys "{ctrl+alt+f7}"`, `{alt+ret}`, `{alt+shift+2}`; then reads
the picture QEMU shows (a screendump) at known pixels (`--pixel X,Y=colour`: borders, gaps, corners, the bar's pills;
`=W` is the colour the default wallpaper has at that pixel, worked out in Python by the same rule, and `=W8` that
colour where it is the wallpaper's second one, which a window's inside never is; `--pixel-rgb X,Y=rrggbb` a colour
as the DAC shows it, for themes),
finds text drawn in the font on a scan line (`--pixel-text Y=TEXT`: the bar's title and clock, a window's lines),
reads tty1's grid (`--screen`) or a window terminal's in the server's second segment (`--tty N`), and checks the
console's picture exactly after switching back (`--pixels`). `--save-screen FILE` writes the picture to a file to look
at when something fails. `--qemu-arg=ARG` gives QEMU one more argument (a network or a sound card). The server is pid 2 and its first window's shell pid 3, so the console's next command is pid
4; every test runs on the PS/2's 2 MB unless it says `--memory 1` (decided 2026-12-10, TD-085). The tests are `wm.switch` (the server started by Ctrl+Alt+F7, its first window on tty2, `ps` shows
it), `wm.switch_other_keys`, `wm.windows_kept` (Alt+F1 and back: the windows and their shells as they were),
`wm.one_window`, `wm.tiling`, `wm.focus`, `wm.workspaces`, `wm.shell_window` (a shell on a pseudo-terminal, its
output in the window), `wm.close`, `wm.fullscreen_swap`, `wm.focus_four`, `wm.keys_during_animation`, `wm.shells`
(each window's output in its own grid), `wm.history`, `wm.window_jobs` (Ctrl+C reaches only the focused window's
foreground job; `ps` lists a shell per window, the server their parent), `wm.window_close` ("exit" and Alt+Q close
windows and end their processes; the unit is used again), `wm.keys_while_running`, `wm.config` (a file with other
gaps, colours and binds: `disk-tests/etc/wm-tests/alt.conf`, given to the server as its argument by `wm FILE`),
`wm.config_running` (`wm FILE` while the server runs: a message on /dev/win), `wm.no_animations`
(`--never-pixel`: no outline is ever drawn), `wm.config_missing`, `wm.no_server` (no window without a server), `wm.wallpaper` (the gradient's pixels from top
to bottom; two colours that need both passes, round corners that cross a byte), `wm.bar` (the pills, the icons, the
modules' texts, the CPU at 100 % with a busy program), `wm.bar_modules` (`bar:modules`, the notice), `wm.theme`
and `wm.theme_missing` (a theme's colours on the screen, the console's own again after Alt+F1, `source`)
(CMakeLists.txt); `wm.switch` reads the clock (the tests start QEMU's real-time clock at 10:15 UTC). For "Speed":
`sys.poll` (/bin/polltest: a timeout, a table with a skipped and a bad descriptor, /dev/procs, a key),
`wm.jump_scroll` (a long file scrolls by, then short commands: the window's picture is exactly its grid's cells each
time, `--tty-pixels X,Y,COLSxROWS`), `wm.partial_expose` (docs/WINDOWS.md) and `wm.no_flicker` (`--slow`: QEMU at a
286's speed in real time; a pixel inside the first window never shows the wallpaper while two more windows open:
`--never-pixel`; it fails on 0.36.1's server).
Step 20's: `wm.float` (a floating terminal over a tile: its border, its title bar in both colours; a long
file scrolls under it and its picture stays exactly its grid's cells; moved, centred, closed: the tile's picture
exact again), `wm.float_toggle` (togglefloating both ways), `wm.float_rule` (window rules `float` and
`size`: /bin/wintest floats), `wm.float_plain` (no shadow, no title bar), `launch.float` (the launcher over
a shell and wintest: its shadow's pixels; Esc puts everything back from the save-under copy with no expose: the
test fails when `su_take` is switched off), `calc.launcher` (a manifest's `float` and `size`),
`wm.animations` (a glide's outline over a border, XORed, then gone), `wm.bar_devices_none` and
`wm.bar_devices` (the network's and the volume's modules without and with the cards). The pointer's
(`--mouse`, with `disk-tests/etc/wm-tests/mouse.conf`): `wm.pointer` (the arrow drawn and put back, click to focus, a
scroll under the arrow, the bar's click and wheel), `wm.pointer_follow`, `wm.pointer_float` (a floating
window dragged by its title bar, resized by its corner, dragged by a `bindm` button, closed by its mark),
`wm.pointer_events` (WIN_EV_POINTER and the grab), `calc.pointer` (the launcher clicked, then the
calculator's buttons), `settings.pointer`, `files.pointer`.
