; user/bin/uitest.asm: /bin/uitest, the widget library's test program: every kind of widget, and what it reports.
;
; Job: let the short check drive /lib/libui.so (docs/APPLICATIONS.md, "Writing a libui program") as a person would,
; and see what it does: the program opens a window with one of each widget (a heading, three buttons of which one
; is disabled, a toggle, a field, a meter, a rule, a list of thirty rows, a status line) and prints every event the
; library gives it on its standard output, which the tests read on the console: "activate two", "change toggle 1",
; "change list 4", "change field abc", "key x", "paint 302x440". A press of button One moves the meter a step, so
; the tests see a widget drawn again by the program (ui_redraw).
;
; A pointer event from the window (the mouse, through the window server) is reported like the others: a widget's
; ("activate two"), or "pointer X,Y B" on no widget. The function keys also play the pointer, through ui_pointer, at places worked out
; from the widgets' rectangles (the library's hit-testing finds them back): F2 presses the left button on button
; Two and F3 lets it go there (a click: "activate two"); F4 presses on Two and F5 lets go on the heading (a press
; taken back: no event); F6 clicks the toggle; F7 clicks the list's fourth row shown, and again (select, then
; choose); F8 clicks in the field, at its third character. F9 shows a second widget table (ui_set), F10 the first
; again. q (when the field has not the focus) or Esc end it. With any argument ("uitest -q") the program opens its
; window and closes it at once: the libraries are loaded and let go, which a test repeats to see their memory used
; again (kernel/proc/lib.inc, lib_collect). The key m shows a message box (ui_message) and reports "message closed" when it is
; dismissed; h hides the meter (UI_HIDDEN) or shows it again, the widgets below taking its room.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_newline, putchar, put_udec32, complain
%include "user/libgfx/exports.inc"
%include "user/libwin/exports.inc"
%include "user/libui/exports.inc"
        IMPORT_FROM LIBUI_NAME, ui_open, ui_close, ui_next_event, ui_redraw, ui_set, ui_pointer, ui_number, ui_message

TEST_FIELD_MAX      equ 20              ; the field's characters
TEST_ROWS           equ 30              ; the list's rows
TEST_ROW_SIZE       equ 8               ; "row 12" and its zero, in 8 bytes
TEST_METER_MAX      equ 10
KEY_F2              equ 0x3C            ; the function keys' codes (F2 to F10 are 3Ch to 44h)
KEY_F10             equ 0x44

        section .rodata
test_title          db "UI test", 0
test_class          db "uitest", 0
test_device         db "/dev/win", 0
test_name           db "uitest", 0
test_heading        db "libui: every widget", 0
test_one            db "One", 0
test_two            db "Two", 0
test_off            db "Off", 0
test_toggle_text    db "Toggle", 0
test_second         db "A second table", 0
test_back           db "Back", 0
test_row            db "row ", 0
msg_activate        db "activate ", 0
msg_change          db "change ", 0
msg_key             db "key ", 0
msg_paint           db "paint ", 0
msg_pointer         db "pointer", 0
msg_close           db "close", 0
msg_boxed           db "message closed", 0
msg_hidden          db "meter flag toggled", 0
test_message_text   db "Something to read", 0
msg_quick           db "opened and closed", 13, 10, 0
name_one            db "one", 0
name_two            db "two", 0
name_toggle         db "toggle ", 0
name_field          db "field ", 0
name_list           db "list ", 0
name_back           db "back", 0
; What each function key does with the pointer: the widget, where in it (cells across, rows of 16 pixels down from
; its corner), and the buttons held then. F2 is the first.
test_script         dw button_two, 0x0001, UI_BUTTON_LEFT       ; F2: press on Two
                    dw button_two, 0x0001, 0                    ; F3: let go on Two
                    dw button_two, 0x0001, UI_BUTTON_LEFT       ; F4: press on Two
                    dw heading, 0x0001, 0                       ; F5: let go on the heading
                    dw toggle, 0x0002, UI_BUTTON_LEFT           ; F6: press on the toggle (and F5 lets go)
                    dw list, 0x0302, UI_BUTTON_LEFT             ; F7: press on the list's fourth row shown
                    dw field, 0x0003, UI_BUTTON_LEFT            ; F8: press in the field, on its third character

        section .data
widgets:            UI_VBOX 8, 8
heading:            UI_LABEL test_heading, UI_BRIGHT
                    UI_HBOX 0, 8, 0, 3
button_one:         UI_BUTTON test_one, 0
button_two:         UI_BUTTON test_two, 0
button_off:         UI_BUTTON test_off, 0, 0, 0, UI_DISABLED
                    UI_END
toggle:             UI_TOGGLE test_toggle_text, 0, 0
field:              UI_FIELD field_text, TEST_FIELD_MAX, 0
meter:              UI_METER 3, TEST_METER_MAX, 0
                    UI_RULE
list:               UI_LIST rows, TEST_ROW_SIZE, TEST_ROWS, 0
status:             UI_LABEL status_text, UI_TEXT, UI_RIGHT
                    UI_END
second:             UI_VBOX 16, 8
                    UI_LABEL test_second, UI_ACCENT2, UI_CENTRE
                    UI_SPACE
button_back:        UI_BUTTON test_back, 0, 12
                    UI_END

        section .bss
ui                  resb ui_t_size
field_text          resb TEST_FIELD_MAX + 1
rows                resb TEST_ROWS * TEST_ROW_SIZE
status_text         resb UI_NUMBER_SIZE

        section .text

; main: fill the list's rows, open the window, and report its events until q, Esc or the close.
;   in:  CX = argc
;   out: AX = 0, or 1 when the window cannot be opened
main:
        mov di, rows                    ; "row 0" ... "row 29"
        xor ax, ax
.row:   push di
        mov si, test_row
.text:  movsb
        cmp byte [si], 0
        jne .text
        xor dx, dx
        call ui_number
        pop di
        add di, TEST_ROW_SIZE
        inc ax
        cmp ax, TEST_ROWS
        jb .row
        mov bp, cx                      ; (argc, for after the window is open)
        mov bx, ui
        mov si, test_title
        mov di, test_class
        mov dx, widgets
        call ui_open
        jnc .opened
        mov si, test_device
        mov di, test_name
        call complain
        mov ax, 1
        ret
.opened:
        cmp bp, 2
        jb .loop
        mov si, msg_quick               ; any argument: close at once
        call puts
        jmp .quit
.loop:  mov bx, ui
        call ui_next_event
        jc .quit
        call test_report
        jnc .loop
.quit:  mov bx, ui
        call ui_close
        xor ax, ax
        ret

; test_report: print an event, and do what the test's keys ask.
;   in:  AL = the event, SI = its widget, AH, CX, DX = its numbers
;   out: CF set when the program is to end
test_report:
        cmp al, UI_EV_ACTIVATE
        jne .not_activate
        push si
        mov si, msg_activate
        call puts
        pop si
        cmp si, button_one
        jne .not_one
        mov ax, [meter + ui_widget_t.value]     ; One: the meter a step on, round to 0 after the most
        inc ax
        cmp ax, TEST_METER_MAX
        jbe .meter
        xor ax, ax
.meter: mov [meter + ui_widget_t.value], ax
        xor dx, dx
        mov di, status_text
        call ui_number
        mov bx, ui
        mov si, meter
        call ui_redraw
        mov si, status
        call ui_redraw
        mov si, name_one
        jmp .line
.not_one:
        cmp si, button_back
        jne .not_back
        mov bx, ui
        mov dx, widgets
        call ui_set
        mov si, name_back
        jmp .line
.not_back:
        cmp si, button_two
        jne test_widget
        mov si, name_two
        jmp .line
.not_activate:
        cmp al, UI_EV_CHANGE
        jne .not_change
        push si
        mov si, msg_change
        call puts
        pop si
        jmp test_widget
.not_change:
        cmp al, UI_EV_PAINT
        jne .not_paint
        mov si, msg_paint
        call puts
        mov ax, [ui + ui_t.win + win_t.w]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, 'x'
        call putchar
        mov ax, [ui + ui_t.win + win_t.h]
        call put_udec32
        jmp .end
.not_paint:
        cmp al, UI_EV_CLOSE
        jne .not_close
        mov si, msg_close
        call puts
        call put_newline
        stc
        ret
.not_close:
        cmp al, UI_EV_POINTER
        jne .not_pointer
        mov si, msg_pointer             ; "pointer X,Y B": the window's own event, on no widget
        call puts
        mov al, ' '
        call putchar
        push dx
        mov al, ah
        xor ah, ah
        push ax
        mov ax, cx
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, ','
        call putchar
        pop bx
        pop ax
        call put_udec32
        mov al, ' '
        call putchar
        mov ax, bx
        call put_udec32
        jmp .end
.not_pointer:
        cmp al, UI_EV_KEY
        jne .ignore
        test cl, cl
        jz .function
        cmp cl, 'm'
        je .message                     ; m: a message box (ui_message)
        cmp cl, 'h'
        je .hide                        ; h: the meter hidden (UI_HIDDEN), or shown again
        mov si, msg_key
        call puts
        mov al, cl
        cmp al, UI_KEY_ESC
        je .leave
        call putchar
        cmp cl, 'q'
        jne .end
.leave: call put_newline
        stc
        ret
.hide:  xor byte [meter + ui_widget_t.flags], UI_HIDDEN
        mov bx, ui
        xor si, si
        call ui_redraw                  ; (the whole window: the widgets below move up, or down)
        mov si, msg_hidden
        jmp .line
.message:
        mov bx, ui
        mov si, test_message_text
        mov al, UI_ACCENT
        call ui_message
        mov si, msg_boxed
        jmp .line
.function:
        cmp ch, KEY_F10
        ja .ignore
        jne .not_first
        mov dx, widgets                 ; F10: the first table again
        jmp .table
.not_first:
        cmp ch, KEY_F10 - 1
        jne .script
        mov dx, second                  ; F9: the second table
.table: mov bx, ui
        call ui_set
        jmp .ignore
.script:
        sub ch, KEY_F2
        jb .ignore
        jmp test_pointer
.line:  call puts
.end:   call put_newline
.ignore:
        clc
        ret

; test_widget: the end of an event's line: the widget's name and its value (a toggle's state, a list's selection,
; a field's text).
;   in:  SI = the widget
;   out: CF clear
test_widget:
        cmp si, toggle
        jne .not_toggle
        mov si, name_toggle
        mov ax, [toggle + ui_widget_t.value]
        jmp .number
.not_toggle:
        cmp si, list
        jne .not_list
        mov si, name_list
        mov ax, [list + ui_widget_t.value]
.number:
        call puts
        xor dx, dx
        xor cx, cx
        call put_udec32
        jmp .end
.not_list:
        mov si, name_field
        call puts
        mov si, field_text
        call puts
.end:   call put_newline
        clc
        ret

; test_pointer: a function key's pointer event, from test_script: the pointer at a place in a widget, with buttons
; held; what the library answers is reported as an event from the window is.
;   in:  CH = the key's number (0: F2)
;   out: CF set when the program is to end
test_pointer:
        mov al, ch
        mov ah, 6
        mul ah
        mov bx, ax
        add bx, test_script
        mov si, [bx]                    ; SI = the widget
        mov ax, [bx + 2]                ; AL = cells across, AH = rows down
        mov cl, al
        xor ch, ch
        shl cx, 1
        shl cx, 1
        shl cx, 1
        add cx, [si + ui_widget_t.x]
        add cx, 4                       ; (the middle of the cell)
        mov dl, ah
        xor dh, dh
        shl dx, 1
        shl dx, 1
        shl dx, 1
        shl dx, 1
        add dx, [si + ui_widget_t.y]
        add dx, 8                       ; (and of the row)
        mov al, [bx + 4]
        mov bx, ui
        call ui_pointer
        test al, al
        jz .none
        cmp al, UI_EV_POINTER
        jne test_report
        mov si, msg_pointer
        call puts
        call put_newline
.none:  clc
        ret

%include "user/libc/libc_shared.inc"
