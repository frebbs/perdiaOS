# Graphical windows: a window a program draws

Decided 2026-12-07 (docs/APPLICATIONS.md, step 4 of "The order"): a program gets a **graphical window** through the
window device, `/dev/win`. It sends **drawing requests** and reads **events**; the window manager places the window
(it is a tile like any other), clips what the program draws to it, and tells the program when to draw it again. This
is X11's way on machines of this size, and Wayland's in its words: requests, not a framebuffer per window (a window
of 640 x 480 in 16 colours is 150 KB). The first program written so is the clock, `/bin/clock`.

## The device
`/dev/win` is a character device (a misc device of perdiaOS's own: major 10, minor 241; `kernel/fs/win.inc`). The
requests, records and events are in `kernel/syscall/win_format.inc`, shared by the kernel and programs.

Decided 2026-12-07 (0.35.0, step 14): the windows are drawn by the **window server**, /bin/wm (docs/GUI.md), and the
kernel is a **relay**, as a pipe is: it keeps for each window only a small record (its owner, its size as the server
last said, its timer, a queue of 8 events) and passes everything else on. The server makes `ioctl(fd, WIN_SERVE)`
(5705h) on a descriptor of its own, and from then on reads MESSAGES from it (a `win_msg_t` header and its bytes:
WIN_MSG_CREATE with the owner, title and class; WIN_MSG_DRAW with a write's records, whole and checked; WIN_MSG_DESTROY
when the window is closed or its owner has ended; WIN_MSG_CONFIG for `wm FILE`; WIN_MSG_WORKSPACE for the tour's
VT_WMWORKSPACE; WIN_MSG_SPAWN for the launcher's VT_WMSPAWN, a command to start in a window of its own) and writes EVENTS to it (`win_post_t`: a window's number and an event, put in that window's queue;
WIN_EV_GONE closes a window the server has no room for). The messages wait in a ring of 1 KB in the kernel's tables; a
program that finds it full sleeps until the server has read (on a channel of the ring's own, which the server's read
wakes), and each message hands the server the CPU at once (`sched_hand_to`), so a program's drawing is done promptly
however busy the others are. The server rests in `poll` (kernel/syscall/sys_poll.inc) on this descriptor and its
others: it is readable while a message waits.

| Call | Does |
|---|---|
| `open("/dev/win", O_RDWR)` | a descriptor, with no window yet |
| `ioctl(fd, WIN_CREATE, &win_create_t)` (5701h) | opens the window: its title (23 characters, shown in the bar) and its class (15, what a windowrule matches). One per descriptor |
| `write(fd, records, n)` | drawing requests (below), many in one write; returns n, or -EINVAL at a record of no known operation or too short for its operation |
| `read(fd, event, 8)` | waits for the next event; -EINTR when a signal comes first; 0 once the window is gone |
| `poll` on the descriptor | readable (POLLIN) when an event waits; POLLHUP once the window is gone: a program with other things to watch waits for all of them at once |
| `ioctl(fd, WIN_TIMER, n)` (5703h) | a timer event every n jiffies (HZ = 100 a second); 0: none |
| `ioctl(fd, WIN_SIZE, &win_size_t)` (5704h) | the inside's width and height now |
| `ioctl(fd, WIN_THEME_GET, buffer)` (5708h) | the theme's 16 colours, 48 bytes: red, green and blue of each, 6 bits each, as the window server loaded them into the DAC (a window need not exist; the server tells them with `WIN_THEME_SET`, 5707h, on its own descriptor) |
| `ioctl(fd, WIN_DESTROY)` (5702h) | closes the window |

Decided 2026-12-10 (it was 2026-12-07: the process that opened it): **a window belongs to its open file**
(kernel/fs/files.inc): it closes, at the kernel's next step (`win_close`, `win_step`), when the last descriptor
naming that open file is closed, by a close or by the end of the last process holding one, however it ends. A child
given the descriptor by fork may draw, and keeps the window open while it holds it: a program that starts others
closes its window's descriptor in the child first (as Files does).
Every call but open and close gives ENODEV in the text-mode kernel, which has no window manager; WIN_CREATE gives
ENODEV while no window server runs (`clock: /dev/win: No such device`): graphical programs need the server, as X11
clients need an X server.

## Drawing requests
A record starts with an 8-byte header and has 12 bytes in all (a text's: 8 and its characters):

| Offset | Field | |
|---|---|---|
| 0 | op | WIN_REQ_FILL (1), _LINE (2), _ELLIPSE (3), _FILL_ELLIPSE (4), _PRINT (5), _CLIP (6), _INVALIDATE (7), _BITMAP (8) |
| 1 | size | the record's bytes |
| 2 | colour | 0-15, or a role: 16 background, 17 text, 18 accent, 19 border |
| 3 | colour2 | text: the cells' background; bitmap: the colour of its 0s |
| 4, 6 | x, y | fill, clip, invalidate and bitmap: the rectangle's corner; line: the first end; ellipse: the centre; text: its first cell |
| 8, 10 | w, h | fill, clip, invalidate and bitmap: the size; line: the other end (both ends drawn); ellipse: the radii (the vertical one at most 255) |

Decided 2026-12-07: two requests beyond drawing shapes.
- **WIN_REQ_INVALIDATE** draws nothing: it says that a rectangle of the window is to be drawn again, as Windows'
  `InvalidateRect` or X11's `XClearArea` do. The server clears it (to the background role) and sends an expose that
  names it, so a program has one place where it draws, its expose handler, and a change of its state is "invalidate
  what shows it" (`win_invalidate` in libwin).
- **WIN_REQ_BITMAP** draws a picture of one bit a pixel (an icon, a pattern, a larger letter): the record's bytes
  after its 12-byte header are h rows of (w + 7) / 8 bytes, the leftmost pixel in bit 7; the 1s are drawn in the
  colour and the 0s in colour2, opaque, in one pass over video memory for most pairs of colours (as text is). Like
  a text's cells it starts at an x rounded down to a multiple of 8 and is drawn only when all of it is inside the
  window and the clip rectangle. A record holds at most 243 bytes of picture (32 x 32 is 128; 40 x 48 is 240).

Coordinates are signed pixels from the top-left corner of the window's **inside** (inside the border; its left edge
is put on a whole byte, so text lands on whole cells as a terminal's does: a text's x is rounded down to a multiple of
8). The kernel checks each record (a known operation, a size that fits it: else the write gives -EINVAL) and passes
whole records on; the window server moves each record to the window's place, cuts it to the inside (and to the last
CLIP's rectangle, until the write ends), and draws it with its drawing library: rectangles (`user/wm/draw.inc`),
lines by Bresenham's algorithm and ellipses a row at a time, outlined or filled (`user/wm/shapes.inc`), text in the
8 x 16 font. A window that is not on the screen (another workspace shown, a fullscreen window over it, the console shown) has
its records checked and dropped. The ROLES follow the theme (`user/wm/request.inc`): background is the inside of
every window (black), text the terminals' grey, accent `general:col.active_border`, border
`general:col.inactive_border`.

## Events
An event is 8 bytes: `type`, `mods`, then three words `a`, `b`, `c`.

| Type | When | Fields |
|---|---|---|
| WIN_EV_EXPOSE (1) | the window, or a part of it, was cleared by the window manager: draw it again | c = 0: everything. Else the part: a, b = its x and y in the inside, c = its width (low byte) and height (high byte) in units of 8 pixels, rounded up |
| WIN_EV_RESIZE (2) | the inside's size: before a window's first expose, and whenever it changes (an expose follows) | a, b = the size |
| WIN_EV_FOCUS_IN (3), _OUT (4) | the keyboard's focus came or went (movefocus, Alt+arrows) | |
| WIN_EV_KEY (5) | a key not taken by a bind | a = the character (low byte) and the key code; mods = Shift 1, Ctrl 2, Alt 4 |
| WIN_EV_CLOSE (6) | the user asks the window to close (Alt+Q) | |
| WIN_EV_TIMER (7) | the timer | a = its periods gone by since the last timer event |
| WIN_EV_POINTER (8) | the pointer moved over the window, or its buttons changed (docs/MOUSE.md, "Pointer events") | a, b = its x and y in the inside (signed); c = the buttons held (1 left, 2 right, 4 middle) |

The window manager **never keeps a graphical window's pixels**, and **clears only what is lost** (decided 2026-12-07;
docs/GUI.md, "Painting without flicker"):
- When a window is drawn whole (it is new, moved, resized, or shown again: another workspace, the console's
  screen), the server clears the inside, draws the border and sends a resize (when the size is new) and an expose
  for everything, as an X11 server sends Expose.
- A window that **stays where it is** when the layout changes round it (a third window splitting another tile, the
  focus moving) keeps its pixels and gets no event: nothing flashes.
- When only **a part** is damaged (the program's own WIN_REQ_INVALIDATE; later, whatever covered it for a while: a
  floating window, a pointer), that part alone is cleared and the expose names it. Its size is in units of 8 pixels,
  rounded up, so that an event stays 8 bytes; drawing more than the part is always right, and **a program that
  draws everything at every expose (every program written before exposes named a part) is still right**: it only draws more than it
  must. libwin decodes the part into `win_t.ex`, `.ey`, `.ew`, `.eh` (the whole inside for c = 0).
Before that an expose carried the inside's size in a and b; the size now comes only with WIN_EV_RESIZE (and
`ioctl WIN_SIZE`), and libwin's `win_next_event` still returns it in CX and DX for both events.

An expose, a resize or a timer event replaces an unread one of its kind, so a program that falls behind finds the
latest state, not a backlog (two unread exposes become one for everything); keys queue in order (8 events a
window), and are dropped when the queue is full. A pointer event that only moves the pointer replaces the movement
queued just before it; one that changes the buttons is always queued, and the first movement after it. A reader with nothing to read sleeps **on its window's channel**
(kernel/fs/win.inc), which the server's event wakes at once; with a timer, the sleep ends by itself at the timer's
next tick (a timed sleep, kernel/proc/sched.inc). Between its events a program costs nothing (before, every
reader woke at each tick of the kernel's timer to look).

## Closing
- **Alt+Q** (`killactive`) on a graphical window sends WIN_EV_CLOSE, as Wayland's `xdg_toplevel.close` or X11's
  `WM_DELETE_WINDOW` do. A program that has not ended WIN_CLOSE_GRACE jiffies later (two seconds) is sent SIGKILL by
  the window server, and its window goes once it has ended. Terminal windows are as before: their terminal hangs up
  (SIGHUP).
- A program that exits or crashes loses its window at the kernel's next step (`win_step`, kernel/fs/win_queue.inc,
  which tells the server).

## A terminal window's place
Decided 2026-12-07: a graphical program started in a window opened for a command (an `exec` bind, or the window
the server opened for the launcher's spawn request) **takes that window over** when it opens its own: the same tile, workspace and focus, now
graphical (`win_takeover`, `user/wm/window.inc`: the server knows that window by its first process, the program's pid). The terminal stays open but unseen until the program ends (what
the program prints is kept in its grid), and the window does not "hold". So Alt+R, Clock, Enter, and
`bind = $mod, C, exec, clock` give the clock's window and nothing beside it. A window that floats (its exec rule,
its manifest, or a window rule for the program's class: docs/GUI.md, "Floating windows") stays floating when it is
taken over, its title bar showing the program's title; a window rule that says `float` makes a tiled one float
at that moment. A graphical program typed in a shell
opens a new window beside the shell's (splitting the focused one), as an X11 program started from a terminal does.

## Where it opens
On the workspace shown, unless a rule says otherwise (docs/CONFIG.md, "Rules"): an exec rule
(`exec, [workspace 3] clock`), a window rule for its class (`windowrule = workspace 3, class:clock`, applied last),
or a manifest's `workspace = 3` (the launcher puts it in its spawn request as an exec rule: docs/APPLICATIONS.md;
`ioctl(0, VT_WMWORKSPACE, 3)`, which moves the caller's own command window, is what /bin/demo still uses). As in
Hyprland, that workspace is then shown unless the rule says `silent`. A floating window's inside is under its title
bar; its program is told the size as any window's is (WIN_EV_RESIZE), and when a floating window that covered a
part of a graphical window goes, that window gets an expose for the part (or none at all, when the pixels were
put back from the save-under copy).

## The libraries
Two shared libraries (docs/LIBRARIES.md) make the device easy to use; each keeps its state in a structure the program
provides, as a library has no variables of its own (TD-130):

| Library | Structure | Routines |
|---|---|---|
| /lib/libgfx.so (`user/libgfx`) | `gfx_t`: the descriptor and a batch of 256 bytes | `gfx_begin`, `gfx_fill`, `gfx_line`, `gfx_ellipse`, `gfx_fill_ellipse`, `gfx_text`, `gfx_clip`, `gfx_flush` (one write for the whole batch; a full batch is sent at once), `gfx_text_width`, `gfx_send` (one request of four numbers written at once, with no batch) |
| /lib/libwin.so (`user/libwin`) | `win_t`: the descriptor, the inside's size, the last event, the part the last expose named | `win_open` (title, class), `win_close`, `win_timer`, `win_next_event` (waits; AL = the type, CX and DX its numbers; keeps the size and the exposed part up to date), `win_invalidate` (x, y, width, height: an expose for that rectangle follows), `win_theme` (ordinal 6: DI = a buffer of 48 bytes; the theme's colours); the desktop's `win_open_kind`, `win_list`, `win_act`, `win_place`, `win_icon`, `win_icon_data` (7-12: "The desktop's protocol") |

A program imports them with `IMPORT_FROM LIBGFX_NAME, ...` and `IMPORT_FROM LIBWIN_NAME, ...` after including
`user/libgfx/exports.inc` and `user/libwin/exports.inc`, which hold the structures too. libgfx imports libc (write) and
libwin imports libc and libgfx (`gfx_send`: one request written at once): a program that imports either has libc
mapped too (docs/LIBRARIES.md, "A library's imports").

A program with buttons, lists and fields does not use these two directly: /lib/libui.so (`user/libui`,
docs/APPLICATIONS.md, "Writing a libui program") is built on them, and keeps a `win_t` and a `gfx_t` in its own
`ui_t`. It turns WIN_EV_POINTER into what its widgets do (a press, a release, the focus); the kernel's relay carries
the event (docs/MOUSE.md), and the window server sends it (docs/GUI.md, "The pointer").

## The desktop's protocol

Decided 2026-12-10 (step/desk-wm; PLAN.md, "the desktop session is two programs"): the desktop session's taskbar,
launcher menu and desktop icons are /bin/desk, a C program drawing through libwin as any program does; the window
server gives it what a client cannot do alone, over the same device. The tiling session takes every kind as a normal
window and publishes no list.

**Kinds of window.** `ioctl(fd, WIN_CREATE_KIND, &win_create_kind_t)` (5709h) is WIN_CREATE with a third word, the
kind (the kernel passes it to the server in WIN_MSG_CREATE's flags; kernel/fs/win_desk.inc; libwin's `win_open_kind`):

| Kind | | |
|---|---|---|
| WIN_KIND_NORMAL (0) | a program's window | as WIN_CREATE |
| WIN_KIND_DESKTOP (1) | the whole screen, below every window, on every workspace | its inside is cleared to the WALLPAPER, not to the background: the server draws the wallpaper and the desk only its icons (a request is copied twice, program to ring to server: the wallpaper's 150 KB as requests would cost a PS/2 seconds) |
| WIN_KIND_DOCK (2) | above every normal window, never covered, never given the keyboard, on every workspace | first at 8, 444, 624 x 32; the strip from its top less 4 pixels to the screen's bottom is out of the WORK AREA (what a maximised window fills); its inside is cleared to the wallpaper, so a rounded bar's corners show it (step/desk) |
| WIN_KIND_POPUP (3) | above everything, given the keyboard | a click outside it (taken: it does nothing else) or Esc sends it WIN_EV_DISMISS; the desk closes it |

The desk's windows have no border, title bar or shadow: their inside is all of them, from a whole byte, and the
desk draws their look (the dock's rounded bar) itself. The floating windows' order keeps four bands (desktop, normal,
docks, popups); a window raised goes to the top of its band.

**Requests**, records of a write like the drawing requests (checked by the kernel; done even when the writer's window
is not on the screen):

| Record | Fields | Does |
|---|---|---|
| WIN_REQ_ACT (9) | colour = the action, x = a window's serial | WIN_ACT_FOCUS (1: focus and raise; a minimised window is shown, its workspace shown), _MINIMISE (2), _RESTORE (3: shown again when minimised, else back to its size before maximising), _MAXIMISE (4: the work area), _CLOSE (5: as Alt+Q), _LOGOFF (6: the session ends, as the "exit" dispatcher; x not looked at) |
| WIN_REQ_PLACE (10) | x, y, w, h in screen pixels, border included | the writer's own window goes there (a dock, a popup, a floating window; x and w made multiples of 8; a dock or popup may be 8 pixels small) |
| WIN_REQ_ICON (11) | x, y of the inside; after the header's 8 bytes a name, or with colour2 = WIN_ICON_DATA (1) a PIC1 picture | an icon (docs/ICONS.md) drawn by the server with its mask (transparent pixels keep what is under them), at x rounded down to a multiple of 8, clipped and under the windows above. A name is /usr/share/icons/NAME.icn ("terminal16"), read once and kept (8 slots, the oldest given up); a picture must fit the record (16 x 16: 166 bytes) |

**The list.** The server keeps a list of the session's normal windows (win_list_t, kernel/syscall/win_format.inc: a
count, then per window its serial, flags WIN_ENTRY_FOCUSED 1, _MINIMISED 2, _MAXIMISED 4, _GRAPHICAL 8, its workspace,
its title as its title bar shows it and its class, a terminal's being its program), in the order they were opened,
12 at most. Whenever it changes (a window opened, closed, focused, minimised, maximised, retitled) the server tells the
kernel the whole list (`WIN_LIST_SET`, 570Ah, its own descriptor) and sends **WIN_EV_LIST** (9) to every dock and
desktop window; any descriptor reads it with `ioctl(fd, WIN_LIST_GET, buffer)` (570Bh, WIN_LIST_SIZE = 530 bytes;
libwin's `win_list`). An unread WIN_EV_LIST is replaced by the next, so a slow desk reads the latest list once. The
events say only that it changed: a desk reads the list once when it starts. A SERIAL is the server's number for a
window, given at its opening, never 0 and never given again while the server runs.

**Events to the desk**: WIN_EV_LIST (9), WIN_EV_MENU (10: the "menu" dispatcher, Alt+Space in the desktop session,
sent to every dock and desktop window), WIN_EV_DISMISS (11: to a popup). Starting a program is the launcher's spawn
request (`ioctl(0, VT_WMSPAWN, command)` on the desk's terminal, tty1: the program opens in a window of its own; the kernel takes a spawn request from tty1 only
from a child of the window server, kernel/fs/fb.inc).

**From C** (user/include/win.h): every libwin routine as a `#pragma aux` giving 0 or -errno: `win_open`,
`win_open_kind`, `win_close`, `win_timer`, `win_next_event` (the event in `w->event`), `win_invalidate`,
`win_theme`, `win_list`, `win_act`, `win_place`, `win_icon`, `win_icon_data` (libwin's ordinals 1-12); the
constants and records are build/include/perdia_win.h, made from kernel/syscall/win_format.inc. `WIN_ENTRY(list, i)`
is the list's entry i. /bin/desktest (the tests' image only) uses each (tests `desk.session`, `desk.requests`).

## The clock
`/bin/clock` (`user/bin/clock.asm`; the manifest `/usr/share/apps/clock.app`, terminal = false): a face (a circle in
the accent colour and twelve marks), the hour, minute and second hands, and "Mon 2026-12-07  13:05:42" under it, all
sized from the window's inside. It asks for a timer event every tenth of a second and draws only when the second has
changed: the old second hand drawn again in the background's colour (which rubs it out exactly), then the hands and
the centre over it, the hour and minute hands rubbed out the same way when they move, all in one batch, so the
change reaches the screen in one write. It ends on WIN_EV_CLOSE, q or Esc. The time is the zone's of /etc/TZ (lib/tz.inc; UTC without the file).

## Tests
`clock.bind` (an exec rule: workspace 3 shown, the face, the hands at the test's 10:15, the date, the second hand
moving and rubbed out, an expose after a workspace switch, Alt+Q), `clock.silent`, `clock.launcher` (the launcher asks for the clock and goes; the clock takes the window opened for it; q closes it;
the terminal is free again), `clock.manifest`, `clock.windowrule` (a
silent rule and a shown one; a fill far larger than the window stays inside it), `clock.kill` (/bin/wintest ignores
the close event and is killed after the grace, not before), `clock.shared` (two clocks beside the window server, one
library slot), `wm.no_server` (no window without a server) and `wmconf.rules` (CMakeLists.txt). Each but
`clock.shared` was checked by breaking the code it guards. `wm.partial_expose`: /bin/wintest's WIN_REQ_BITMAP
picture pixel by pixel, its key "i" (WIN_REQ_INVALIDATE: the part cleared, named in the expose and filled in another
colour, the pixels round it untouched), and no expose at all when a window opens beside it without moving it. Since 0.35.0 the windows are drawn by the window server
and the programs started from the console are pid 4 on (the server is 2, its first window's shell 3).
