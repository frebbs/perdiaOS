; kernel/syscall/win_format.inc: the window device's language: its requests, drawing records and events.
;
; Job: say, in ONE place shared by the kernel (kernel/fs/win.inc), the window server (user/wm/) and programs (libgfx,
; libwin, /bin/clock), what a graphical program and the window manager say to each other through /dev/win
; (docs/WINDOWS.md). A program opens /dev/win, and ioctl(fd, WIN_CREATE, &win_create_t) gives it a WINDOW, whose
; inside it draws on; from then on:
;   - write(fd, records, n) sends DRAWING REQUESTS, each a record that starts with a win_req_t header: an operation
;     (WIN_REQ_*), the record's size in bytes, one or two colours, and four coordinates. Many records go in one
;     write. Coordinates are pixels from the top-left corner of the window's inside, signed; the window manager
;     moves them to the window's place, cuts them to the window (and to a clip rectangle the program may set), and
;     draws them only while the window is on the screen;
;   - read(fd, events, n) waits for EVENTS, win_event_t records of 8 bytes: the window was uncovered and must be
;     drawn again (WIN_EV_EXPOSE: all of it, or the part it names), it changed size (WIN_EV_RESIZE), it got or lost the keyboard, a key, the
;     user asked it to close (Alt+Q), a timer's tick (ioctl WIN_TIMER), the pointer (WIN_EV_POINTER).
; Decided 2026-12-07: X11's way on machines of this size, requests and events through a device rather than a
; framebuffer per window (docs/APPLICATIONS.md, "Decisions"); the records are of fixed fields, so neither side needs
; a parser. Colours are the 16 of the palette (0-15), or a ROLE (WIN_COLOUR_*) that the window manager turns into the
; colour /etc/wm.conf gives it, so applications follow the theme.

        section .text

%ifndef WIN_FORMAT_INC
%define WIN_FORMAT_INC                  ; (included by each library's list of entry points too: once is enough)

; ioctl's requests on /dev/win (perdiaOS's own, 57xxh).
WIN_CREATE          equ 0x5701          ; argument: a win_create_t. Opens the window; one per descriptor
WIN_DESTROY         equ 0x5702          ; closes the window (closing the descriptor does not: the window is the process's)
WIN_TIMER           equ 0x5703          ; argument: jiffies between two WIN_EV_TIMER events (HZ a second), 0: none
WIN_SIZE            equ 0x5704          ; argument: a win_size_t, filled with the inside's size now
WIN_SERVE           equ 0x5705          ; the caller becomes the window server; this descriptor carries its messages
                                        ; (5706h was WIN_WAIT, the server's rest, until it waited in poll)
WIN_THEME_SET       equ 0x5707          ; the server: argument WIN_THEME_SIZE bytes, the theme's 16 colours it has loaded
WIN_THEME_GET       equ 0x5708          ; any descriptor: argument a buffer of WIN_THEME_SIZE bytes, filled with them
WIN_THEME_SIZE      equ 48              ; the theme: the sixteen colours' red, green and blue, 6 bits each (0-63), as the DAC has them
WIN_CREATE_KIND     equ 0x5709          ; argument: a win_create_kind_t: WIN_CREATE for a window of a kind (below)
WIN_LIST_SET        equ 0x570A          ; the server: argument WIN_LIST_SIZE bytes, the list of windows (win_list_t)
WIN_LIST_GET        equ 0x570B          ; any descriptor: argument a buffer of WIN_LIST_SIZE bytes, filled with it

; A window's KIND (decided 2026-12-10, docs/WINDOWS.md, "The desktop's protocol"): what the desktop session's
; /bin/desk opens. The tiling session takes every kind as a normal window.
WIN_KIND_NORMAL     equ 0               ; a program's window, as WIN_CREATE opens
WIN_KIND_DESKTOP    equ 1               ; the whole screen, below every other window, the wallpaper drawn under it
WIN_KIND_DOCK       equ 2               ; above every normal window, never covered nor focused; its strip is kept
                                        ; out of the work area (the taskbar)
WIN_KIND_POPUP      equ 3               ; above everything, focused; a click outside it or Esc sends WIN_EV_DISMISS
WIN_KINDS           equ 4

WIN_TITLE_SIZE      equ 24              ; a window's title, its zero included (shown in the bar)
WIN_CLASS_SIZE      equ 16              ; its class, its zero included (what windowrule matches: docs/CONFIG.md)

; WIN_CREATE's argument: where the title and the class are (zero-terminated, in the caller's segment).
struc win_create_t
    .title      resw 1
    .class      resw 1
endstruc

; WIN_CREATE_KIND's argument: win_create_t and the kind.
struc win_create_kind_t
    .title      resw 1
    .class      resw 1
    .kind       resw 1                  ; WIN_KIND_*
endstruc

; The list of windows the server tells the kernel (WIN_LIST_SET) and any program reads (WIN_LIST_GET): the normal
; windows of the session (not the desktop's own kinds), the lowest first as they lie on the screen.
WIN_LIST_MAX        equ 12              ; windows in the list at most
struc win_entry_t
    .serial     resw 1                  ; the window's number for WIN_REQ_ACT (the server's, never 0; not the kernel's)
    .flags      resb 1                  ; WIN_ENTRY_*
    .ws         resb 1                  ; its workspace, 0-8
    .title      resb WIN_TITLE_SIZE     ; its title, as its title bar shows it
    .class      resb WIN_CLASS_SIZE     ; a graphical window's class; a terminal's program
endstruc
WIN_ENTRY_FOCUSED   equ 0x01            ; win_entry_t.flags: it has the keyboard,
WIN_ENTRY_MINIMISED equ 0x02            ;   it is minimised (hidden, kept in the list),
WIN_ENTRY_MAXIMISED equ 0x04            ;   it fills the work area,
WIN_ENTRY_GRAPHICAL equ 0x08            ;   a program draws it (else a terminal's window)
struc win_list_t
    .count      resb 1                  ; the entries that follow
    .session    resb 1                  ; 1 in the desktop session, 0 in the tiling one
    .entries    resb WIN_LIST_MAX * win_entry_t_size
endstruc
WIN_LIST_SIZE       equ win_list_t_size

; WIN_SIZE's argument.
struc win_size_t
    .w          resw 1
    .h          resw 1
endstruc

; An event, as read gives it.
struc win_event_t
    .type       resb 1                  ; WIN_EV_*
    .mods       resb 1                  ; a key's modifiers (KBD_MOD_*: 1 Shift, 2 Ctrl, 4 Alt)
    .a          resw 1                  ; resize: the width; key: the character (low byte) and key code; timer: the
    .b          resw 1                  ;   ticks gone by; resize: the height; expose: a, b = the part's x and y;
    .c          resw 1                  ;   pointer: a, b = its x and y. c: expose: the part's size (below);
                                        ;   pointer: the buttons held; else 0
endstruc
WIN_EV_EXPOSE       equ 1               ; draw the inside again: all of it when c = 0; else the part at (a, b) whose
                                        ; width is c's low byte and height c's high byte, in units of 8 pixels
                                        ; (rounded up: drawing more than the part is always right)
WIN_EV_RESIZE       equ 2               ; the inside's size is a, b: sent before a window's first expose, and when
                                        ; the size changes (an expose follows)
WIN_EV_FOCUS_IN     equ 3               ; the keyboard's keys come to this window now
WIN_EV_FOCUS_OUT    equ 4               ; ... and no longer
WIN_EV_KEY          equ 5               ; a key: a = the character and the key code, mods
WIN_EV_CLOSE        equ 6               ; the user asks the window to close (Alt+Q): a program that has not ended
                                        ; WIN_CLOSE_GRACE jiffies later is killed (SIGKILL)
WIN_EV_TIMER        equ 7               ; the timer: a = how many of its periods have gone by since the last one
WIN_EV_POINTER      equ 8               ; the pointer moved over the window, or its buttons changed: a, b = where it
                                        ; is (pixels of the inside, signed: a pointer dragged out of the window goes
                                        ; on reporting), c = the buttons held (WIN_BUTTON_*). A press or a release
                                        ; is a change of c between two events
WIN_BUTTON_LEFT     equ 0x01
WIN_BUTTON_RIGHT    equ 0x02
WIN_BUTTON_MIDDLE   equ 0x04
WIN_EV_LIST         equ 9               ; the desktop's windows (DOCK, DESKTOP): the list of windows has changed: read it
                                        ; again (WIN_LIST_GET). Replaces an unread one
WIN_EV_MENU         equ 10              ; the desktop's windows: the "menu" dispatcher (Alt+Space): open the launcher menu
WIN_EV_DISMISS      equ 11              ; a POPUP: a click outside it, or Esc: close it
WIN_CLOSE_GRACE     equ 200             ; jiffies (two seconds)
WIN_EV_GONE         equ 0x80            ; the server to the kernel only: the window is closed (no room for it, or closed)

; What the window server reads from its descriptor (kernel/fs/win.inc): messages, each this header and its bytes.
struc win_msg_t
    .type       resb 1                  ; WIN_MSG_*
    .flags      resb 1                  ; DRAW: WIN_MSG_FIRST on a write's first piece; WORKSPACE, SPAWN: the caller's tty
                                        ; unit; CREATE: the window's kind (WIN_KIND_*)
    .size       resw 1                  ; the message's bytes, this header included
    .id         resw 1                  ; the window (WORKSPACE: the argument, n + 100h for silent)
    .pid        resw 1                  ; CREATE: the owner; WORKSPACE: the caller
endstruc
WIN_MSG_CREATE      equ 1               ; a window is opened: its title (WIN_TITLE_SIZE bytes), then its class
WIN_MSG_DRAW        equ 2               ; drawing records, whole
WIN_MSG_DESTROY     equ 3               ; the window is closed, or its owner has ended
WIN_MSG_CONFIG      equ 4               ; read this configuration file (its path, zero-terminated): "wm FILE"
WIN_MSG_WORKSPACE   equ 5               ; VT_WMWORKSPACE: move the caller's command window to a workspace
WIN_MSG_SPAWN       equ 6               ; VT_WMSPAWN: start this command (its text, zero-terminated) in a window
WIN_MSG_FIRST       equ 0x01            ; a write's first piece: the clip rectangle starts again from the window's inside
WIN_MSG_MAX         equ win_msg_t_size + 256    ; the longest message

; What the window server writes to its descriptor: events for the windows' queues.
struc win_post_t
    .id         resw 1                  ; the window
    .event      resb win_event_t_size
endstruc

; A drawing request's header; a request is this record (WIN_REQ_SIZE bytes), or for text the header's first 8
; bytes and then the characters (the record's size says how many).
struc win_req_t
    .op         resb 1                  ; WIN_REQ_*
    .size       resb 1                  ; the record's bytes, header included
    .colour     resb 1                  ; the colour drawn with (text: its foreground)
    .colour2    resb 1                  ; text: the background of its cells
    .x          resw 1                  ; fill, clip: the rectangle; line: from (x, y) to (w, h);
    .y          resw 1                  ;   ellipse: the centre (x, y) and the radii (w, h; at most 255 tall);
    .w          resw 1                  ;   text: where its first cell's top-left corner is (x rounded down to a
    .h          resw 1                  ;   multiple of 8, the font's cells being on whole bytes), then the text
endstruc
WIN_REQ_SIZE        equ win_req_t_size
WIN_REQ_TEXT        equ win_req_t.w     ; where a text request's characters start
WIN_REQ_FILL        equ 1               ; a rectangle, filled
WIN_REQ_LINE        equ 2               ; a line, one pixel wide, both ends included
WIN_REQ_ELLIPSE     equ 3               ; an ellipse's outline (a circle when both radii are the same)
WIN_REQ_FILL_ELLIPSE equ 4              ; an ellipse, filled
WIN_REQ_PRINT       equ 5               ; text in the 8 x 16 font
WIN_REQ_CLIP        equ 6               ; draw only inside this rectangle (of the window) from here to the write's end
WIN_REQ_INVALIDATE  equ 7               ; this rectangle is to be drawn again: the server clears it and sends an
                                        ; expose that names it (as Windows' InvalidateRect, X11's XClearArea)
WIN_REQ_BITMAP      equ 8               ; a picture of one bit a pixel: at (x rounded down to a multiple of 8, y), w
                                        ; pixels wide (rows of whole bytes, the leftmost pixel in bit 7) and h rows
                                        ; high, the rows after this header; 1s in the colour, 0s in colour2; drawn
                                        ; only when all of it is inside the window (and the clip rectangle)
WIN_REQ_ACT         equ 9               ; the desktop's request about another window: colour = the action (WIN_ACT_*), x =
                                        ; the window's serial (win_entry_t); draws nothing
WIN_REQ_PLACE       equ 10              ; put this window at (x, y), w x h, in screen pixels, its border included: a
                                        ; DOCK, POPUP or a floating window (x and w are made multiples of 8)
WIN_REQ_ICON        equ 11              ; an icon (docs/ICONS.md) at (x rounded down to a multiple of 8, y): after the
                                        ; header's first 8 bytes, its name in /usr/share/icons ("terminal16": NAME.icn),
                                        ; or with colour2 = WIN_ICON_DATA a PIC1 picture itself (16 x 16: 166 bytes)
WIN_REQ_OPS         equ 11
WIN_ACT_FOCUS       equ 1               ; WIN_REQ_ACT's actions: focus and raise it (a minimised one is restored),
WIN_ACT_MINIMISE    equ 2               ;   minimise it,
WIN_ACT_RESTORE     equ 3               ;   restore it: shown again when minimised, else its size before maximising,
WIN_ACT_MAXIMISE    equ 4               ;   make it fill the work area,
WIN_ACT_CLOSE       equ 5               ;   ask it to close (as killactive),
WIN_ACT_LOGOFF      equ 6               ;   end the session (as the "exit" dispatcher; the serial is not looked at)
WIN_ACTS            equ 7
WIN_ICON_DATA       equ 1               ; WIN_REQ_ICON's colour2: the record holds the picture, not a name
WIN_REQ_MAX         equ 255             ; the largest record (its size is a byte)
WIN_COLOUR_BACKGROUND equ 16            ; the colours by role: a window's inside,
WIN_COLOUR_TEXT     equ 17              ;   text,
WIN_COLOUR_ACCENT   equ 18              ;   the accent (col.active_border),
WIN_COLOUR_BORDER   equ 19              ;   lines and frames (col.inactive_border)
WIN_COLOURS         equ 20
%endif
