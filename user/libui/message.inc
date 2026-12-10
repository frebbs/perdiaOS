; user/libui/message.inc: libui's message box: a line of text and an OK button, shown over the window's own widgets.
;
; Job: the one dialog applications need to say something that must be seen (an error, a refusal): ui_message puts a
; widget table of its own in the window (ui_set), waits for the answer, and puts the program's table and its focus
; back. Decided 2026-12-10: no other dialog is in the library (no menus, no file dialogs, no choices): a program
; that needs more makes its own widget table and ui_set, as docs/APPLICATIONS.md says ("Writing a libui program").
; A shared library has no variables, so the table is built on the caller's stack from the template below (the
; library's constants are read through CS; the widgets' pointers are offsets in the caller's data segment), with the
; caller's text for the label.
;
; The box is a column: room, the text (centred), room, the button OK. Enter, Space, Esc and a press of the button end
; it; the window's other events (the timer, the pointer) are passed over while it is shown; a request to close the
; window ends it too, and says so.

UI_MSG_LABEL        equ 2 * ui_widget_t_size    ; the template's third widget is the text,
UI_MSG_BUTTON       equ 4 * ui_widget_t_size    ; and its fifth the button
UI_MSG_TABLE        equ 6 * ui_widget_t_size    ; the widgets, then the button's caption
UI_MSG_SIZE         equ UI_MSG_TABLE + 4

        section .rodata
ui_msg_template:
        UI_VBOX 16, 8
        UI_SPACE
        UI_LABEL 0, UI_TEXT, UI_CENTRE
        UI_SPACE
        UI_BUTTON 0, 0, 12
        UI_END
        db "OK", 0, 0

        section .text

; ui_message: show a message and wait until it is dismissed.
;   in:  BX = the ui_t, SI = the text (zero-terminated: one line), AL = its colour (UI_TEXT, UI_ERROR, UI_GOOD ...)
;   out: CF clear when it was dismissed (the program's own widgets are shown again, with the focus they had); CF set
;        when the window is to be closed (UI_EV_CLOSE came: the program should end) or is gone
ui_message:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov bp, bx                      ; BP = the ui_t
        mov dx, si                      ; DX = the text
        mov ah, al                      ; AH = its colour
        sub sp, UI_MSG_SIZE
        mov di, sp
        mov si, ui_msg_template
        mov cx, UI_MSG_SIZE
.copy:  mov al, [cs:si]
        mov [di], al
        inc si
        inc di
        loop .copy
        mov bx, sp                      ; BX = the table, on the stack
        mov [bx + UI_MSG_LABEL + ui_widget_t.text], dx
        mov [bx + UI_MSG_LABEL + ui_widget_t.colour], ah
        lea ax, [bx + UI_MSG_TABLE]
        mov [bx + UI_MSG_BUTTON + ui_widget_t.text], ax
        push word [bp + ui_t.widgets]   ; what to come back to
        push word [bp + ui_t.focus]
        mov dx, bx
        mov bx, bp
        call ui_set                     ; (the button has the focus)
.wait:  mov bx, bp
        call ui_next_event
        jc .gone
        cmp al, UI_EV_ACTIVATE
        je .done
        cmp al, UI_EV_CLOSE
        je .closed
        cmp al, UI_EV_KEY
        jne .wait
        cmp cl, UI_KEY_ESC
        je .done
        cmp cl, UI_KEY_ENTER
        je .done
        cmp cl, UI_KEY_SPACE
        jne .wait
.done:  clc
.back:  pop si                          ; the focus it was,
        pop dx                          ; and the table
        pushf
        mov bx, bp
        call ui_set
        call ui_focus                   ; (BX = the ui_t, SI = the widget)
        popf
        add sp, UI_MSG_SIZE
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.closed:
.gone:  stc
        jmp .back
