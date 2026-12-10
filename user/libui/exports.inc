; user/libui/exports.inc: the widget library's entry points, numbered, and what a program needs to use them.
;
; Job: as user/libc/exports.inc for the C library: each routine's ORDINAL in /lib/libui.so, read by the library
; (user/lib/libui.asm, through user/lib/library.inc) and by the programs that import it (after
; user/libc/crt0_shared.inc: IMPORT_FROM LIBUI_NAME, ...). An ordinal is never changed or given to another routine;
; new ones go at the end.
;   EXPORT ordinal, routine
; It also holds everything a program writes its user interface with (docs/APPLICATIONS.md, "Writing a libui
; program"): ui_t, the window's state the program provides; ui_widget_t, one widget; the widget kinds, flags, events
; and colours; and the macros that write a WIDGET TABLE, the static description of a window's content, in the
; program's .data:
;       my_widgets:     UI_VBOX 8, 8                    ; a column, 8 pixels of padding, 8 between its children
;                       UI_LABEL my_title, UI_BRIGHT
;       my_button:      UI_BUTTON my_caption, my_pressed
;                       UI_END
; A box (UI_VBOX a column, UI_HBOX a row) holds the widgets up to its UI_END, other boxes among them; the table is one
; box, or one widget. The library works out each widget's rectangle from the window's size (user/libui/layout.inc)
; and keeps it in the widget, so the table is data the program may read and change: a label's text, a meter's value,
; a list's count; ui_redraw then draws that widget again, and nothing else.

;
; A program includes user/libgfx/exports.inc and user/libwin/exports.inc BEFORE this file: ui_t holds a gfx_t and a
; win_t. It need import nothing from them unless it draws something of its own.

        section .rodata

; The kinds of widget.
UI_END_BOX          equ 0               ; ends a box (the macro UI_END)
UI_KIND_VBOX        equ 1               ; a column of widgets
UI_KIND_HBOX        equ 2               ; a row of widgets
UI_KIND_LABEL       equ 3               ; a line of text
UI_KIND_BUTTON      equ 4               ; a pill with a caption: Enter or Space presses it
UI_KIND_TOGGLE      equ 5               ; a caption and a switch, off or on
UI_KIND_FIELD       equ 6               ; a line of text the user edits
UI_KIND_LIST        equ 7               ; rows of text, one selected, scrolling
UI_KIND_METER       equ 8               ; a bar filled from 0 to its most (a progress bar)
UI_KIND_RULE        equ 9               ; a thin line between two parts
UI_KIND_SPACE       equ 10              ; nothing: room between widgets, or a place the program draws in itself
UI_KINDS            equ 11

; A widget's flags.
UI_DISABLED         equ 0x01            ; cannot be focused or pressed; drawn dim
UI_RIGHT            equ 0x02            ; a label's text ends at its right edge
UI_CENTRE           equ 0x04            ; a label's text is centred
UI_COLOURED         equ 0x08            ; a list: each item's first byte is its colour, its text follows
UI_HIDDEN           equ 0x10            ; not drawn, takes no room in its box, cannot be focused or hit: a program shows
                                        ; and hides a widget by this flag and ui_redraw of the box (or ui_set)
UI_PRESSED          equ 0x20            ; a button held down by the pointer (the library's)
UI_CHANGED          equ 0x40            ; its content must be drawn again (the library's, and ui_redraw's)
UI_DIRTY            equ 0x80            ; all of it must be drawn again (the library's)

; The colours, by their role in the theme (the 16 of the VGA's palette; docs/APPLICATIONS.md, "The look").
UI_BACK             equ 0               ; a window's surface
UI_LINE             equ 8               ; borders, rules, an unfocused button, a meter's track
UI_TEXT             equ 7               ; text
UI_BRIGHT           equ 15              ; headings, a button's caption
UI_ACCENT           equ 14              ; the focus and the selection (with UI_BACK text on it)
UI_ACCENT2          equ 12              ; a second accent
UI_ACCENT3          equ 13              ; a third
UI_GOOD             equ 10
UI_WARN             equ 11
UI_ERROR            equ 9

; What ui_next_event returns in AL.
UI_EV_ACTIVATE      equ 1               ; SI = a button pressed, a list's row chosen (Enter), Enter in a field
UI_EV_CHANGE        equ 2               ; SI = a toggle switched, a list's selection moved, a field's text edited
UI_EV_KEY           equ 3               ; a key no widget took: CL = the character, CH = the key code, AH = modifiers
UI_EV_TICK          equ 4               ; the timer (ui_timer): CX = its periods gone by
UI_EV_CLOSE         equ 5               ; the window is asked to close (Alt+Q), or is gone
UI_EV_PAINT         equ 6               ; the whole window was just drawn again: draw what is the program's own
UI_EV_EDGE          equ 8               ; SI = a list: Up, Page Up or Home pressed with the first row selected, or Down, Page
                                        ; Down or End with the last: the program may show what lies beyond (Files' viewer)
UI_EV_POINTER       equ 7               ; the pointer moved or its buttons changed, over no widget: CX, DX = where
                                        ; (pixels of the inside), AH = the buttons held

; The pointer, as /dev/win reports it (WIN_EV_POINTER, kernel/syscall/win_format.inc; decided 2026-12-07, before
; the mouse, so that the widgets were ready): an event whose a and b are the pointer's x and y in the window's
; inside and whose c holds the buttons held (UI_BUTTON_*). A press or a release is a change of those bits between
; two events.
UI_WIN_EV_POINTER   equ WIN_EV_POINTER
UI_BUTTON_LEFT      equ WIN_BUTTON_LEFT
UI_BUTTON_RIGHT     equ WIN_BUTTON_RIGHT
UI_BUTTON_MIDDLE    equ WIN_BUTTON_MIDDLE

; Key codes and characters a program meets in UI_EV_KEY (the keyboard's set-1 make codes: kernel/drivers/kbd.inc).
UI_KEY_ESC          equ 27              ; characters
UI_KEY_ENTER        equ 13
UI_KEY_TAB          equ 9
UI_KEY_BACKSPACE    equ 8
UI_CODE_HOME        equ 0x47            ; key codes (the character is 0)
UI_CODE_UP          equ 0x48
UI_CODE_PGUP        equ 0x49
UI_CODE_LEFT        equ 0x4B
UI_CODE_RIGHT       equ 0x4D
UI_CODE_END         equ 0x4F
UI_CODE_DOWN        equ 0x50
UI_CODE_PGDN        equ 0x51
UI_CODE_DELETE      equ 0x53
UI_MOD_SHIFT        equ 0x01
UI_MOD_CTRL         equ 0x02
UI_MOD_ALT          equ 0x04

UI_CELL             equ 8               ; the grid sizes are given in: 8 pixels, a character's width
UI_ROW              equ 16              ; a row of text, and of a list
UI_CONTROL          equ 24              ; a button, a toggle, a field: a row and 4 pixels above and below
UI_NUMBER_SIZE      equ 12              ; ui_number's buffer: ten digits, a sign, the zero

; One widget. The first four bytes and .text to .handler are the program's (the macros below write them); the
; rectangle is the library's.
struc ui_widget_t
    .kind       resb 1                  ; UI_KIND_*, or UI_END_BOX
    .flags      resb 1                  ; UI_DISABLED, UI_RIGHT ...
    .cells      resb 1                  ; the width wished, in cells of 8 pixels; 0: all there is, or a share of it
    .rows       resb 1                  ; the height wished, in units of 8 pixels; 0: the kind's own, or a share
    .x          resw 1                  ; where it is, in pixels of the window's inside (set by the layout)
    .y          resw 1
    .w          resw 1
    .h          resw 1
    .text       resw 1                  ; its caption; a field's buffer; a list's items
    .value      resw 1                  ; toggle: 0 or 1; meter: its value; list: the row selected; field: the cursor
    .max        resw 1                  ; meter: the value of a full bar; list: its rows; field: the most characters;
                                        ; box: its padding, in pixels
    .top        resw 1                  ; list: the first row shown; field: the first character shown;
                                        ; box: the gap between its children, in pixels
    .handler    resw 1                  ; the program's routine for its events (ui_run calls it), or 0
    .colour     resb 1                  ; label: its colour; meter: the bar's (0: the accent)
    .stride     resb 1                  ; list: an item's bytes, the items one after another at .text (each
                                        ; zero-terminated inside its bytes); 0: .text is a table of pointers to them
endstruc

; A program's window and its widgets: the state libui keeps for it, in the program's memory (a shared library has
; no variables of its own).
struc ui_t
    .win        resb win_t_size         ; the window (libwin): .win.w and .win.h are its inside's size
    .gfx        resb gfx_t_size         ; the drawing batch (libgfx): a program draws its own things through it
    .widgets    resw 1                  ; the widget table shown
    .end        resw 1                  ; where that table ends
    .focus      resw 1                  ; the widget the keys go to, or 0
    .handler    resw 1                  ; the program's routine for the events of no widget (ui_run), or 0
    .held       resw 1                  ; the button the pointer holds down, or 0
    .buttons    resb 1                  ; the pointer's buttons at its last event
    .state      resb 1                  ; UI_STATE_*
endstruc
UI_STATE_CLEAR      equ 0x01            ; the whole window is to be cleared and drawn (a new table, ui_redraw 0)
UI_STATE_DRAG       equ 0x02            ; the pointer holds a list's scroll bar (ui_t.held is the list)
UI_STATE_TAB        equ 0x04            ; the program's, set after ui_open: Tab is its key while no widget has the focus

; The widget table's macros: UI_WIDGET writes one record; the others name its fields by kind.
;   UI_WIDGET kind, flags, cells, rows, text, value, max, top, handler, colour, stride
%macro UI_WIDGET 11
        istruc ui_widget_t
            at ui_widget_t.kind,    db %1
            at ui_widget_t.flags,   db %2
            at ui_widget_t.cells,   db %3
            at ui_widget_t.rows,    db %4
            at ui_widget_t.text,    dw %5
            at ui_widget_t.value,   dw %6
            at ui_widget_t.max,     dw %7
            at ui_widget_t.top,     dw %8
            at ui_widget_t.handler, dw %9
            at ui_widget_t.colour,  db %10
            at ui_widget_t.stride,  db %11
        iend
%endmacro
; UI_VBOX padding, gap [, cells, rows]: a column. UI_HBOX the same: a row. UI_END ends either.
%macro UI_VBOX 2-4 0, 0
        UI_WIDGET UI_KIND_VBOX, 0, %3, %4, 0, 0, %1, %2, 0, 0, 0
%endmacro
%macro UI_HBOX 2-4 0, 0
        UI_WIDGET UI_KIND_HBOX, 0, %3, %4, 0, 0, %1, %2, 0, 0, 0
%endmacro
%macro UI_END 0
        UI_WIDGET UI_END_BOX, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
%endmacro
; UI_LABEL text, colour [, flags, cells]
%macro UI_LABEL 2-4 0, 0
        UI_WIDGET UI_KIND_LABEL, %3, %4, 0, %1, 0, 0, 0, 0, %2, 0
%endmacro
; UI_BUTTON caption, handler [, cells, rows, flags]
%macro UI_BUTTON 2-5 0, 0, 0
        UI_WIDGET UI_KIND_BUTTON, %5, %3, %4, %1, 0, 0, 0, %2, 0, 0
%endmacro
; UI_TOGGLE caption, value (0 or 1), handler [, flags]
%macro UI_TOGGLE 3-4 0
        UI_WIDGET UI_KIND_TOGGLE, %4, 0, 0, %1, %2, 0, 0, %3, 0, 0
%endmacro
; UI_FIELD buffer, the most characters (the buffer has one byte more), handler [, cells]
%macro UI_FIELD 3-4 0
        UI_WIDGET UI_KIND_FIELD, 0, %4, 0, %1, 0, %2, 0, %3, 0, 0
%endmacro
; UI_LIST items, stride, count, handler [, rows (units of 8 pixels), flags, cells]
%macro UI_LIST 4-7 0, 0, 0
        UI_WIDGET UI_KIND_LIST, %6, %7, %5, %1, 0, %3, 0, %4, 0, %2
%endmacro
; UI_METER value, the most, colour [, cells]
%macro UI_METER 3-4 0
        UI_WIDGET UI_KIND_METER, 0, %4, 0, 0, %1, %2, 0, 0, %3, 0
%endmacro
; UI_RULE: a line across.
%macro UI_RULE 0
        UI_WIDGET UI_KIND_RULE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
%endmacro
; UI_SPACE [cells, rows]: room (0, 0: a share of what is left).
%macro UI_SPACE 0-2 0, 0
        UI_WIDGET UI_KIND_SPACE, 0, %1, %2, 0, 0, 0, 0, 0, 0, 0
%endmacro

%define LIBUI_NAME "libui.so"           ; the library's file, in /lib

        EXPORT  1, ui_open
        EXPORT  2, ui_close
        EXPORT  3, ui_next_event
        EXPORT  4, ui_redraw
        EXPORT  5, ui_set
        EXPORT  6, ui_focus
        EXPORT  7, ui_timer
        EXPORT  8, ui_pointer
        EXPORT  9, ui_number
        EXPORT 10, ui_flush
        EXPORT 11, ui_message
