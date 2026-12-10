# Applications: what a program gets from perdiaOS

Decided 2026-12-07: the system provides everything a program needs for its user interface, as libraries built into
perdiaOS, so that an application is small and every application looks and behaves the same. This file lists those
needs, says which part of the system meets each one, and gives the order in which they are built (PLAN.md, "The
applications"). It is the map; each part gets its own document when it is built.

## Decisions (2026-12-07)
- **The launcher is Alt+R** (the mod key, as a Hyprland user binds rofi or wofi): it lists the installed
  applications, filters them as one types, and starts the one chosen. Ctrl+R stays free for programs (a shell's
  history search).
- **Applications are described by manifest files**, one per application in `/usr/share/apps`, written in the syntax
  of /etc/wm.conf (docs/CONFIG.md), as Linux's .desktop files describe theirs. Installing an application is copying
  its program and its manifest; the launcher reads the directory.
- **Libraries are shared segments**, as OS/2 1.x had them on the 286: a library is one code segment, loaded once and
  shared by every program that uses it, reached with far calls through a descriptor. A program's file lists the
  libraries it imports; the loader maps them. The kernel's own 64 KB segment stays out of it.
- **Graphical programs draw through requests, not through a framebuffer of their own.** A 640 x 480 window of 16
  colours is 150 KB, more than a segment and a large part of a 2 MB machine; so, as X11 did on machines of this
  size, a program asks the window manager to draw (rectangles, text, bitmaps) and repaints what it is told was
  uncovered. The window manager clips every request to the window.

## Manifests
An application is installed by copying its program to /bin and its manifest to `/usr/share/apps/NAME.app` (on the
system floppy: `disk/usr/share/apps/`). The applications disk (docs/DISK.md) holds the same two in `/apps/bin` and
`/apps/share/apps` (`disk-apps/share/apps/`): the launcher reads both directories, and the program a manifest names is
looked for in /bin and then in /apps/bin (the shell, the window server and the launcher do the same). A manifest is written in the syntax of /etc/wm.conf (docs/CONFIG.md: comments,
`name = value`, sections, variables), and holds these settings (case does not matter in their names):

| Setting | Value | |
|---|---|---|
| `name` | the name shown in the launcher | required |
| `exec` | the command: the program (in /bin, then /apps/bin, unless it has a "/") and its arguments, split at spaces | required |
| `comment` | a line saying what it does | |
| `category` | a word to group it by (`System`, `Utility`...) | the launcher gives each category a colour |
| `terminal` | a boolean: a program for a terminal; false for a graphical program (it opens its own window, docs/WINDOWS.md) | |
| `workspace` | the workspace (1-9) its window opens on, and which is then shown (docs/CONFIG.md, "Rules") | |
| `float` | a boolean: its window floats over the tiles (docs/GUI.md, "Floating windows") | |
| `size` | `WxH`: a floating window's size in pixels (`256x320`) | |
| `icon` | its picture's name (`/usr/share/icons/NAME.icn` and `NAME16.icn`: docs/ICONS.md) | kept, not used yet |

    # /usr/share/apps/date.app
    name = Date
    exec = date
    comment = Date and time (UTC)
    category = Utility
    terminal = true

`user/libapp/apps.inc` reads a directory of them (the files ending in `.app`) into a list sorted by name. A manifest
with a mistake (a setting not in the table above, a line that is not `name = value`, a value too long, a `bind`),
with no name or no command, a workspace not from 1 to 9, or a size that is not WxH, is skipped, with a note: `launch: /usr/share/apps/x.app:5: no
such setting: colour`. Limits: 32 applications; a name of 23 characters, a command of 63, a comment of 47.

## The launcher
Decided 2026-12-10: the launcher reads every manifest each time it starts and keeps no cache or index. Measured at a
286's pace (tests/boot_test.py --slow, 16 manifests): the whole start, the program's load included, takes 1.9 s over
a shell's idle command; a cache would have to be checked against the directory (which means reading it) and is
rebuilt at each boot (/tmp is empty then), so it was not built. The desktop session's launcher menu (/bin/desk)
reads the manifests once and keeps them; /bin/launch still reads them at each start.

`/bin/launch [DIR]` (Alt+R in the window manager; or typed in any shell) lists the manifests of DIR (default
/usr/share/apps). Decided 2026-12-07 (step 20): **Alt+R opens it as a floating window** in the middle of the
screen (`bind = $mod, R, exec, [float; size 336 324; notitle] launch`: 40 columns by 20 rows, with a shadow and
no title bar; it pops in), **it closes as soon as an application is chosen, and the application opens as its own
window**, tiled like any other, or floating when its manifest says so. Esc or Ctrl+C closes it; what it covered is
put back from the window server's save-under copy (docs/GUI.md).

It shows a search field ("Run: da_"), a rule, then a line per application: a dot in its category's colour, its
name, its comment; the chosen line is a pill in the accent colour with round ends (the font's glyphs 88h, 89h).
Typing filters the list (the letters typed must be in the name, the comment or the category, in any case; decided
2026-12-10); a name or a comment longer than its column ends in "..."; Up and Down move the pill;
Backspace and Ctrl+U take letters back; **a click of the mouse on a line runs that application** (the launcher
asks its terminal to report clicks: docs/GUI.md, "The pointer"). The list takes the rows its terminal has (TIOCGWINSZ), 16 at most, 40
columns at most, and scrolls to keep the chosen line in sight; the notes about skipped manifests come last. Its
entry "Tour" runs /bin/demo, which shows the system by running the other applications a scene at a time
(docs/PROGRAMS.md, "demo").

**The launcher asks; the window server starts** (`user/wm/spawn.inc`). Enter makes
`ioctl(0, VT_WMSPAWN, command)` (56F2h, perdiaOS's own request on the terminal, as VT_WMCONFIG is: the kernel
passes the text on to the server as a WIN_MSG_SPAWN message with the caller's terminal), and the launcher ends.
The command is what an `exec` bind's argument is: the manifest's rule in brackets, then its exec line
(`[workspace 3;float;size 256 320] calc`, or just `date`). The server waits until the launcher's own window has
closed (a 1 MB machine has no room for the launcher and the application at once), then opens a window for the
command as for a bind; a graphical program takes that window over when it opens its own (docs/WINDOWS.md), and
the window holds a terminal program's last output until a key ("[press a key to close]"), so that `date` can
be read. A command that cannot be run says so in its window (`wm: /bin/nope: No such file or directory`).
Where no server can take the request (the launcher typed in the console's shell, tty1: the kernel refuses it
there, as its program belongs on the console), the launcher becomes the application by execve in its own
process, as before, and the application takes over the terminal.

It reads keys one by one: decided 2026-12-07, the terminal has a non-canonical mode, set with `ioctl(TCSETS)` as
`tcsetattr` does (ICANON off; kernel/syscall/sys_tty.inc): each read then gives one key, not echoed, Up and Down as
`ESC [ A` and `ESC [ B`. The launcher sets the terminal back before it leaves or runs an application, and the shell
sets canonical mode again before each prompt, so a program stopped while reading keys cannot leave it so.

## What a program needs
| Need | What it covers | Where it is met |
|---|---|---|
| A window | open one with a title and a size wish; be told its real size (tiling decides), when it is shown, hidden, uncovered, focused, closed | the window server, /bin/wm (since 0.35.0), through a window device the kernel relays |
| Drawing | points, lines, rectangles, frames, rounded corners, bitmaps, a clip rectangle; the 16 colours by role (background, text, accent, border) from the theme | libgfx: builds requests; the window server draws them clipped (user/wm/request.inc) |
| Text | the system font (8x16), measuring a string, drawing it; later more sizes and bold | libgfx, fonts/ |
| Input | key events (key code, character, modifiers, press and release), mouse events (step 13), focus in and out | the window device's event queue; libwin reads it |
| An event loop | wait for the next event, or for a timer, without using the CPU | libwin, over read and poll on the window device |
| Timers | "wake me in n ticks", repeating, for animation and clocks | a poll timeout (kernel), libwin |
| Widgets | label, button, toggle, text field, list (with its scroll bar), meter, rule; a layout that fills a tiled window of any size | libui (built: "Writing a libui program"; a message box, `ui_message`, and a hidden flag; menus and file dialogs are not wanted: TD-200) |
| Dialogs | open and save a file, confirm, error message | libui, over the VFS (later: TD-200) |
| Resources | icons and images in a 16-colour format of perdiaOS's own; the manifest's icon | libgfx, tools/ (a converter) |
| Theme | colours, gaps and rounding from /etc/wm.conf, so applications match the windows | the window manager, passed with the window's first event |
| Configuration | an application's own settings, in the same syntax | lib/conf (shared) |
| Clipboard | copy and paste text between applications and terminals | the window manager holds it; libwin |
| Starting programs | run another application, by name or manifest, in a window of its own | the window server's spawn request (`ioctl VT_WMSPAWN`); execve and the manifests; libapp |
| Notifications | a short message in the bar | the window manager (later) |
| Sound | system sounds (a beep, an error, a notification), tones and music, sampled sound; several programs at once | a sound device and libsnd (see "Sound") |
| Files, time, memory, processes | as today | libc (system calls) |
| Terminal programs | a window with an ANSI terminal in it | already there: tty2-tty8; nothing new to learn |

## The libraries
Each is a shared segment with a table of entry points, called with far calls; the calling convention is the one of
docs/CONVENTIONS.md (registers in, CF on error), with DS = the caller's data, so a library reads and writes the
caller's buffers directly.

| Library | Job | Uses |
|---|---|---|
| libc | system calls, strings, stdio, errors: what user/libc is now | the kernel |
| libgfx | drawing requests, fonts, bitmaps, colours by role | libc |
| libwin | windows, events, the event loop, timers, the clipboard | libc, libgfx |
| libui | widgets, layout, the keyboard's focus, the pointer; later dialogs and the theme | libwin, libgfx, libc (it imports them: docs/LIBRARIES.md, "A library's imports") |
| libapp | the manifests: list, find and start applications (the launcher uses it) | libc |
| libsnd | system sounds by name, tones, notes and short tunes, FM instruments, playing a sampled sound (built: a static library, user/libsnd/; docs/SOUND.md) | libc |

## Writing a libui program
Decided 2026-12-07: a program with a user interface describes its window as a **widget table**, static data in the
program, and /lib/libui.so (`user/libui/`) does the rest: it lays the widgets out for whatever size the tile has, draws
them, moves the keyboard's focus, edits fields, scrolls lists, and tells the program only what it must know. A
program is then its table and its handlers. The whole of a small one:

    %include "user/libc/crt0_shared.inc"
            IMPORT_LIBC complain
    %include "user/libgfx/exports.inc"      ; gfx_t and win_t are inside ui_t: these two come first
    %include "user/libwin/exports.inc"
    %include "user/libui/exports.inc"
            IMPORT_FROM LIBUI_NAME, ui_open, ui_close, ui_next_event, ui_redraw, ui_number

            section .rodata
    title           db "Counter", 0
    class           db "counter", 0
    caption         db "Count", 0

            section .data
    widgets:        UI_VBOX 8, 8                    ; a column: 8 pixels of padding, 8 between its children
    label:          UI_LABEL text, UI_BRIGHT
                    UI_SPACE                        ; takes the room that is left
    button:         UI_BUTTON caption, pressed, 12  ; 12 cells wide; "pressed" is its handler
                    UI_END

            section .bss
    ui              resb ui_t_size
    text            resb UI_NUMBER_SIZE
    count           resw 1

            section .text
    main:   mov bx, ui
            mov si, title
            mov di, class
            mov dx, widgets
            call ui_open
            jc .failed                      ; no window server runs
            call ui_run                     ; until Esc or the window's close
            mov bx, ui
            call ui_close
            xor ax, ax
            ret
    .failed:
            mov si, title
            mov di, class
            call complain                   ; "counter: Counter: No such device"
            mov ax, 1
            ret

    pressed:                                ; Enter or Space on the button (later: a click)
            inc word [count]
            mov ax, [count]
            xor dx, dx
            mov di, text
            call ui_number                  ; the count as text, in the label's buffer
            mov bx, ui
            mov si, label
            call ui_redraw                  ; draw the label again, and nothing else
            clc                             ; (CF set would end the loop)
            ret

    %include "user/libui/run.inc"           ; ui_run, in the program's own text
    %include "user/libc/libc_shared.inc"

The same program in C (user/include/ui.h: the table is the macros `UI_VBOX` ... `UI_END`, the loop reads
`ui_next_event` into a `ui_event_t`):

    #include "ui.h"
    static ui_t ui;
    static char text[UI_NUMBER_SIZE];
    static int count;
    static ui_widget_t widgets[] = {
        UI_VBOX(8, 8, 0, 0),
            UI_LABEL(text, UI_BRIGHT, 0, 0),
            UI_SPACE(0, 0),
            UI_BUTTON("Count", 12, 0, 0),
        UI_END
    };
    int main(void) {
        ui_event_t ev;
        if (ui_open(&ui, "Counter", "counter", widgets)) return 1;
        for (;;) {
            if (ui_next_event(&ui, &ev) || ev.type == UI_EV_CLOSE) break;
            if (ev.type == UI_EV_ACTIVATE) {
                ui_number(++count, text);
                ui_redraw(&ui, &widgets[1]);
            }
        }
        ui_close(&ui);
        return 0;
    }

**The table** (`user/libui/exports.inc`: the macros and `ui_widget_t`). A box (`UI_VBOX padding, gap` a column,
`UI_HBOX` a row) holds the widgets up to its `UI_END`, other boxes among them. Along a box each child gets
what it wishes (its `.cells` or `.rows`, in units of 8 pixels; in a column its kind's own height when it names
none: a label 16 pixels, a control 24), and the children that wish nothing share what is left; across it a child
fills a column's width, or sits centred in a row at its own height (`user/libui/layout.inc`). Text starts only
on whole bytes of the screen, so every x and width is a multiple of 8.

| Widget | Macro | Does |
|---|---|---|
| label | `UI_LABEL text, colour [, flags, cells]` | a line of text; `UI_RIGHT` or `UI_CENTRE` place it |
| button | `UI_BUTTON caption, handler [, cells, rows, flags]` | a pill; Enter or Space press it: `UI_EV_ACTIVATE` |
| toggle | `UI_TOGGLE caption, value, handler` | a caption and a switch; `.value` is 0 or 1: `UI_EV_CHANGE` |
| field | `UI_FIELD buffer, most, handler [, cells]` | a line the user edits in the program's buffer (insert, Backspace, Delete, Ctrl+U, Left, Right, Home, End; it scrolls sideways): `UI_EV_CHANGE`, and `UI_EV_ACTIVATE` on Enter |
| list | `UI_LIST items, stride, count, handler [, rows, flags]` | rows of text, one selected (Up, Down, Page Up, Page Down, Home, End: `UI_EV_CHANGE`; Enter: `UI_EV_ACTIVATE`; the same keys with the selection already at that end: `UI_EV_EDGE`), scrolling, with a scroll bar that the pointer drags (a press on it holds it, the rows follow the pointer while the left button stays down, the release chooses nothing); the items are texts of `stride` bytes each, or (stride 0) a table of pointers; with `UI_COLOURED` an item's first byte is its colour |
| meter | `UI_METER value, most, colour` | a progress bar: a rounded track filled to value / most |
| rule | `UI_RULE` | a line across |
| space | `UI_SPACE [cells, rows]` | room; or a rectangle the program draws in itself at `UI_EV_PAINT` (through `ui_t.gfx`) |

**The routines** (each takes the `ui_t` in BX; the state is in the program's `ui_t` and table, as a library has no
variables of its own):

| Routine | Does |
|---|---|
| `ui_open` (SI title, DI class, DX table), `ui_close` | the window (libwin's), with its widgets |
| `ui_message` | a message box: BX = the ui_t, SI = the text, AL = its colour; the program's widgets are replaced by the text and an OK button until Enter, Space, Esc or a press ends it (CF set: the window is to close). The table is built on the caller's stack (user/libui/message.inc) |
| `ui_next_event` | waits; AL = `UI_EV_ACTIVATE`, `_CHANGE`, `_EDGE` (SI = the widget), `_KEY` (a key no widget took), `_TICK`, `_PAINT` (the whole window was just drawn), `_POINTER`, `_CLOSE` |
| `ui_redraw` (SI widget, or 0 for all) | draw it again before the next event, after the program changed its record |
| `ui_set` (DX table) | show another table in the window (/bin/files: its browser and its viewer) |
| `ui_focus` (SI widget), `ui_timer` (CX jiffies), `ui_flush` | the focus; a tick; draw now, in the middle of long work |
| `ui_pointer` (CX x, DX y, AL buttons) | a pointer event from the program (the tests' mouse) |
| `ui_number` (DX:AX, DI buffer) | a number as text |

`user/libui/run.inc` is the loop most programs want, included in the program's own text: `ui_run` calls the
widget's `.handler` for its events and the `ui_t`'s `.handler` for the others (AL = the event, SI = the widget,
BX = the `ui_t`; CF set ends the loop), and ends on the window's close, and on Esc in a program with no handler of
its own. (The library cannot call a program's routine itself: the program's code is another segment.)

**The keyboard.** Tab and Shift+Tab move the focus through the widgets that take it; an arrow the focused widget
does not use moves it to the nearest widget in that direction, so a grid of buttons is walked as it looks. Enter or
Space press a button or switch a toggle. Keys nothing took are the program's (`UI_EV_KEY`). With no widget focused (`ui_focus(ui, 0)`) every key, the arrows
too, reaches the program as `UI_EV_KEY`. A program that draws a place of its own in a `UI_SPACE` (a game's board) gives
the focus back after one of its buttons is used, so the keys stay its own.
A program that sets `UI_STATE_TAB` in `ui_t.state` after `ui_open` gets Tab as `UI_EV_KEY` while no widget has the
focus (notes types a tab); with a widget focused Tab still moves the focus.

**The pointer** (decided 2026-12-07, ahead of the mouse of step 13, so the widgets need no change then). A pointer
event carries the pointer's place in the window's inside and the buttons held: libui takes it from /dev/win as
`WIN_EV_POINTER` (type 8: a = x, b = y, c = the buttons, bit 0 the left one; docs/MOUSE.md), finds the widget under
the point by its rectangle, and turns a press or a release of the left button (a change of that bit between two
events) into what the keyboard does: a button is held down while pressed and activated by the release on it, a
toggle switches, a list selects the row (and chooses it at a second press), a field puts its cursor. The
window server sends such events since step 20 (docs/GUI.md, "The pointer": the tests `calc.pointer`,
`settings.pointer` and `files.pointer` click with QEMU's mouse); `ui_pointer` takes the same numbers from a
program, which is how libui's own tests click.

**Only what changed is drawn.** A widget is drawn when it is marked: all of it (the focus came or went), or only
its content (a field's text, a toggle's switch, a list's rows). A list whose selection moves without scrolling
draws two rows. Text is drawn as whole cells with their background, so nothing is cleared first and nothing
flickers. Everything waits in libgfx's batch until the next wait for an event.

### The look
Decided 2026-12-07: flat and dark, on the 16 colours by ROLE (the indices are fixed; the palette gives them their
hues): surfaces 0, lines and resting controls 8, text 7, headings and captions 15, the accent 14 for the focus and
the selection, with text 0 on it; 12 and 13 second accents; 10 good, 11 warning, 9 error
(`UI_BACK`, `UI_LINE`, `UI_TEXT`, `UI_BRIGHT`, `UI_ACCENT` ...). Shapes have rounded ends (a control of 24 pixels is a
pill): libgfx has rectangles and ellipses, so a rounded rectangle is three rectangles and four filled circles
(`user/libui/paint.inc`). A focused button is the accent itself; a focused toggle or field wears a ring of two
pixels in it.

### Tests
`ui.widgets` (every widget by keyboard, the focus's colours and ring, the field's editing, the list's scrolling,
a meter drawn again by the program), `ui.pointer` (press, release, a press taken back, the toggle, the list's rows,
the field's cursor), `ui.tables` (ui_set, the close), with /bin/uitest (docs/PROGRAMS.md); `lib.imports` and
`lib.reuse` for the loader (docs/LIBRARIES.md); the applications' own tests (docs/PROGRAMS.md: calc, files,
settings). The speed was looked at with QEMU's `-icount shift=8,sleep=on` (near a 286's): /bin/files boots, lists
the root, walks into a directory, opens a text of 12 KB and pages it in under six seconds, the boot included.

## Hidden widgets
Decided 2026-12-10: a widget with `UI_HIDDEN` in its flags is not drawn, takes no room and no gap in its box (the
others use it), cannot be hit by the pointer or take the focus. A program sets or clears the flag and calls
`ui_redraw` with SI = 0 (the whole window is laid out again). /bin/files shows its Arguments field this way (F2).

## Sound
A program needs to make itself heard without knowing the hardware: a system sound by its name (beep, error,
notification), a tone or a short tune, and, with a sound card, music and sampled sound. The kernel owns the hardware
and mixes or queues what several programs ask for; libsnd gives programs the calls.

| Hardware | What it can do | Of the period |
|---|---|---|
| The PC speaker (on the board, today) | one square-wave tone at a time, from the 8254's channel 2 through port 61h; sampled sound only by tricks that take the whole CPU | every PC |
| AdLib (Yamaha OPL2, ISA) | 9 FM voices: music and effects, the CPU only writes registers | 1987 |
| Sound Blaster 1.x/2.0 (OPL2 + an 8-bit DAC, ISA, DMA) | the AdLib's music plus sampled sound up to 22 kHz mono, played by DMA | 1989-1991 |
| Sound Blaster Pro (OPL3, stereo, ISA) | stereo samples and 18 FM voices | 1991 |

The Model 30-286 has ISA slots, so any of these can be added to the 86Box machine. Decided 2026-12-07: a Sound
Blaster 16, driven first as a Sound Blaster 2.0. Built (docs/SOUND.md): the speaker's tones through ioctl on a
terminal, /dev/dsp, /dev/mixer and /dev/dmfm0 for the card, and libsnd over them, with the speaker as the fallback
for tunes. Not built: the kernel neither mixes nor queues what several programs play (one at a time has /dev/dsp).

## The order
1. **The launcher, for terminal programs** (built: "Manifests" and "The launcher" above). Alt+R opens a window running /bin/launch, which lists the manifests in
   /usr/share/apps; typing filters the list, Enter starts the application in that window (execve), Esc closes it.
   Terminal programs work at once. (Until there are floating windows, the launcher is a tile.)
2. **Shared libraries.** A PEX file of version 2 lists its imports; a library is a PEX file of its own kind; the
   loader gives each library one segment, shared, and puts its descriptor in each importer's LDT; far calls reach
   it. libc is the first library, and the programs in /bin become small.
3. **Room in the kernel** (TD-110): the terminals' records and the pfs caches leave the kernel's segment, so the
   window device fits.
4. **Graphical windows** (built: docs/WINDOWS.md). A window kind whose content a program draws: a window device
   (/dev/win), its requests and its events; libgfx and libwin; the first graphical application, /bin/clock. A
   graphical application started from the launcher (or an `exec` bind) takes the launcher's window over; Alt+Q asks
   it to close and kills it two seconds later if it has not; exec rules, window rules and a manifest's workspace
   open it on another workspace.
5. **The window server** (step 14, brought forward on 2026-12-07: PLAN.md; built in 0.35.0, docs/GUI.md): the window
   manager, its configuration reader, the drawing code and the font leave the kernel for a program, /bin/wm, with the
   same requests and events; step 14d (0.36.0) took the kernel's copy out.
6. **libui and the first real applications** (built: "Writing a libui program" below; before it, programs drawn
   with libgfx alone: docs/PROGRAMS.md): the widget library /lib/libui.so, and with it a file manager with a text
   viewer (/bin/files), a calculator (/bin/calc) and a settings panel for the window manager (/bin/settings).
7. **Sound** (built: docs/SOUND.md): the speaker with system sounds and tones, and libsnd; the sound card's driver
   (FM music, sampled sound by DMA): a Sound Blaster 16, driven first as a Sound Blaster 2.0 (decided 2026-12-07,
   PLAN.md), then with its own 16-bit and stereo commands.
8. **The mouse** (step 13) adds pointer events to the window server.
9. **Floating windows** (the launcher floats over the tiles and closes once an application is chosen) and the bar's
   CPU, memory and date; **networking** (an NE2000, the stack a server program). Decided 2026-12-07 (PLAN.md).
