; user/libui/keys.inc: libui's keyboard: what a key does to the focused widget, or to the focus.
;
; Job: turn a key event into the widgets' behaviour (ui_next_event, user/libui/ui.inc, calls ui_key). In order:
;   1. Tab moves the focus to the next widget that takes it, Shift+Tab to the one before; but while no widget has
;      the focus, a program that set UI_STATE_TAB in its ui_t.state (after ui_open) gets Tab as UI_EV_KEY (decided
;      2026-12-10, step notes: an editor's text area is no widget, and a tab is typed there);
;   2. the focused widget is offered the key (ui_keys, a routine per kind): a button takes Enter and Space (it is
;      pressed: UI_EV_ACTIVATE), a toggle the same (it switches: UI_EV_CHANGE), a list the keys that move its
;      selection (Up, Down, Page Up, Page Down, Home, End: UI_EV_CHANGE) and Enter (UI_EV_ACTIVATE), a field the
;      characters, Backspace, Delete, Ctrl+U (UI_EV_CHANGE), Left, Right, Home, End (its cursor) and Enter
;      (UI_EV_ACTIVATE);
;   3. an arrow the widget did not take moves the focus to the nearest widget that way (ui_focus_towards);
;   4. any other key is the program's: UI_EV_KEY (Esc, letters outside a field, the function keys). So is every
;      key while NO widget has the focus, the arrows too: decided 2026-12-10 (step minesweeper), so that a program
;      that draws a place of its own (a game's board) can take the arrows by giving its widgets no focus (ui_focus 0).
; A key has a character (CL; 0 for the cursor keys), a key code (CH: the keyboard's make code) and modifiers (AH).
; A widget's routine is called with BX = the widget and those three; it answers CF set when the key is not its
; own, or CF clear and AL = the event the key made (0: none), keeping AH, CX and BX.

UI_KEY_SPACE        equ ' '
UI_KEY_KILL         equ 21              ; Ctrl+U: empty the field
UI_KEY_FIRST        equ ' '             ; the characters a field takes: ASCII's printable ones
UI_KEY_LAST         equ '~'

        section .rodata
; How each kind takes a key.
ui_keys             dw ui_key_unused, ui_key_unused, ui_key_unused, ui_key_unused, ui_key_button
                    dw ui_key_toggle, ui_key_field, ui_key_list, ui_key_unused, ui_key_unused
                    dw ui_key_unused

        section .text

; ui_key: a key event: the focus, the focused widget, or the program.
;   in:  BP = the ui_t, CL = the character, CH = the key code, AH = the modifiers
;   out: AL = the event (0: none for the program), SI = its widget (0: none); AH and CX kept
ui_key:
        push bx
        push di
        cmp cl, UI_KEY_TAB
        jne .widget
        cmp word [bp + ui_t.focus], 0
        jne .step
        test byte [bp + ui_t.state], UI_STATE_TAB
        jnz .program                    ; no widget has the focus and the program keeps Tab: an editor's text takes it
.step:  mov al, 1
        test ah, UI_MOD_SHIFT
        jz .tab
        mov al, -1
.tab:   call ui_focus_step
        jmp .none
.widget:
        mov bx, [bp + ui_t.focus]
        test bx, bx
        jz .free
        mov al, [bx + ui_widget_t.kind]
        push ax
        xor ah, ah
        shl ax, 1
        mov di, ax
        pop ax
        call [cs:ui_keys + di]
        jc .free
        mov si, bx
        test al, al
        jnz .done
        jmp .none
.free:  test cl, cl                     ; not the widget's: an arrow moves the focus
        jnz .program
        cmp word [bp + ui_t.focus], 0
        je .program                     ; no widget has the focus: the arrows are the program's
        cmp ch, UI_CODE_UP
        je .arrow
        cmp ch, UI_CODE_DOWN
        je .arrow
        cmp ch, UI_CODE_LEFT
        je .arrow
        cmp ch, UI_CODE_RIGHT
        jne .program
.arrow: call ui_focus_towards
.none:  xor al, al
        xor si, si
        jmp .done
.program:
        mov al, UI_EV_KEY
        xor si, si
.done:  pop di
        pop bx
        ret

; ui_key_unused: a widget that takes no key.
;   in:  nothing
;   out: CF set
ui_key_unused:
        stc
        ret

; ui_key_button: a button's keys: Enter or Space press it.
;   in:  BX = the button, CL = the character
;   out: CF clear and AL = UI_EV_ACTIVATE; or CF set (not its key)
ui_key_button:
        cmp cl, UI_KEY_ENTER
        je .press
        cmp cl, UI_KEY_SPACE
        je .press
        stc
        ret
.press: mov al, UI_EV_ACTIVATE
        clc
        ret

; ui_key_toggle: a toggle's keys: Enter or Space switch it.
;   in:  BX = the toggle, CL = the character
;   out: CF clear and AL = UI_EV_CHANGE; or CF set (not its key)
ui_key_toggle:
        cmp cl, UI_KEY_ENTER
        je ui_toggle_switch
        cmp cl, UI_KEY_SPACE
        je ui_toggle_switch
        stc
        ret
; ui_toggle_switch: switch a toggle, and mark its switch for drawing.
;   in:  BX = the toggle
;   out: CF clear and AL = UI_EV_CHANGE
ui_toggle_switch:
        xor word [bx + ui_widget_t.value], 1
        or byte [bx + ui_widget_t.flags], UI_CHANGED
        mov al, UI_EV_CHANGE
        clc
        ret

; ui_key_list: a list's keys: the selection moves a row (Up, Down), a page (Page Up, Page Down) or to an end (Home,
; End), and the rows scroll to keep it in sight; Enter chooses the selected row. When the rows do not scroll, only
; the row left and the row reached are drawn again.
;   in:  BP = the ui_t, BX = the list, CL = the character, CH = the key code
;   out: CF clear and AL = UI_EV_CHANGE (the selection moved), UI_EV_ACTIVATE (Enter) or 0; or CF set (not its key)
ui_key_list:
        push dx
        push si
        push di
        mov si, [bx + ui_widget_t.max]
        cmp cl, UI_KEY_ENTER
        jne .move
        xor al, al
        test si, si
        jz .used                        ; an empty list: nothing to choose
        mov al, UI_EV_ACTIVATE
        jmp .used
.move:  test cl, cl
        jnz .unused
        mov dx, [bx + ui_widget_t.value]        ; DX = the selection, DI = the selection before
        mov di, dx
        call ui_list_rows               ; AX = a page
        cmp ch, UI_CODE_UP
        jne .not_up
        mov ax, 1
        jmp .up
.not_up:
        cmp ch, UI_CODE_DOWN
        jne .not_down
        mov ax, 1
        jmp .down
.not_down:
        cmp ch, UI_CODE_PGUP
        je .up
        cmp ch, UI_CODE_PGDN
        je .down
        cmp ch, UI_CODE_HOME
        jne .not_home
        xor dx, dx
        jmp .moved
.not_home:
        cmp ch, UI_CODE_END
        jne .unused
        mov dx, si
        jmp .moved
.up:    sub dx, ax
        jnc .moved
        xor dx, dx
        jmp .moved
.down:  add dx, ax
        jnc .moved
        mov dx, si
.moved: mov [bx + ui_widget_t.value], dx
        call ui_list_fit                ; (a row past the last becomes the last)
        jc .scrolled
        mov al, UI_EV_EDGE              ; (an end reached already: the program is told)
        mov dx, [bx + ui_widget_t.value]
        cmp dx, di
        je .used                        ; it did not move
        mov ax, di
        call ui_list_row
        mov ax, dx
        call ui_list_row
        jmp .changed
.scrolled:
        or byte [bx + ui_widget_t.flags], UI_CHANGED
.changed:
        mov al, UI_EV_CHANGE
.used:  clc
        jmp .done
.unused:
        stc
.done:  pop di
        pop si
        pop dx
        ret

; ui_field_length: how long a field's text is.
;   in:  BX = the field
;   out: DX = its characters
ui_field_length:
        push si
        mov si, [bx + ui_widget_t.text]
        xor dx, dx
.next:  cmp byte [si], 0
        je .done
        inc si
        inc dx
        jmp .next
.done:  pop si
        ret

; ui_key_field: a field's keys: a character goes in at the cursor (while the buffer has room), Backspace takes out
; the one before it, Delete the one under it, Ctrl+U all of them; Left, Right, Home and End move the cursor; Enter
; is the program's sign that the text is ready. The text scrolls sideways to keep the cursor in sight.
;   in:  BX = the field, CL = the character, CH = the key code, AH = the modifiers
;   out: CF clear and AL = UI_EV_CHANGE (the text changed), UI_EV_ACTIVATE (Enter) or 0; or CF set (not its key)
ui_key_field:
        push dx
        push si
        push di
        call ui_field_length            ; DX = the text's length
        mov si, [bx + ui_widget_t.text]
        mov di, [bx + ui_widget_t.value]        ; DI = the cursor
        cmp di, dx
        jbe .sound
        mov di, dx                      ; (the program shortened the text)
.sound: cmp cl, UI_KEY_KILL
        jne .not_kill
        mov byte [si], 0
        xor di, di
        jmp .edited
.not_kill:
        test ah, UI_MOD_CTRL | UI_MOD_ALT
        jnz .unused
        cmp cl, UI_KEY_ENTER
        jne .not_enter
        mov al, UI_EV_ACTIVATE
        jmp .used
.not_enter:
        cmp cl, UI_KEY_BACKSPACE
        jne .not_back
        test di, di
        jz .quiet
        dec di
        jmp .delete
.not_back:
        test cl, cl
        jz .cursor
        cmp cl, UI_KEY_FIRST
        jb .unused
        cmp cl, UI_KEY_LAST
        ja .unused
        cmp dx, [bx + ui_widget_t.max]
        jae .quiet                      ; full
        add si, dx                      ; make room: the characters from the cursor on (and the zero) move up one
        inc dx
        sub dx, di                      ; DX = how many move
.shift: mov al, [si]
        mov [si + 1], al
        dec si
        dec dx
        jnz .shift
        mov [si + 1], cl
        inc di
        jmp .edited
.cursor:
        cmp ch, UI_CODE_DELETE
        jne .not_delete
        cmp di, dx
        jae .quiet
.delete:
        add si, di                      ; the characters after it (and the zero) move down one
.close: mov al, [si + 1]
        mov [si], al
        inc si
        test al, al
        jnz .close
.edited:
        mov al, UI_EV_CHANGE
        jmp .show
.not_delete:
        xor al, al
        cmp ch, UI_CODE_LEFT
        jne .not_left
        test di, di
        jz .show
        dec di
        jmp .show
.not_left:
        cmp ch, UI_CODE_RIGHT
        jne .not_right
        cmp di, dx
        jae .show
        inc di
        jmp .show
.not_right:
        cmp ch, UI_CODE_HOME
        jne .not_home
        xor di, di
        jmp .show
.not_home:
        cmp ch, UI_CODE_END
        jne .unused
        mov di, dx
.show:  mov [bx + ui_widget_t.value], di
        call ui_field_fit
        or byte [bx + ui_widget_t.flags], UI_CHANGED
        jmp .used
.quiet: xor al, al
.used:  clc
        jmp .done
.unused:
        stc
.done:  pop di
        pop si
        pop dx
        ret

; ui_field_fit: scroll a field's text sideways just as far as its cursor needs to be among the characters shown.
;   in:  BX = the field
;   out: nothing
ui_field_fit:
        push ax
        push dx
        mov dx, [bx + ui_widget_t.value]
        cmp dx, [bx + ui_widget_t.top]
        jae .right
        mov [bx + ui_widget_t.top], dx
.right: call ui_field_cells
        sub dx, ax
        inc dx                          ; DX = the first character that still shows the cursor in the last cell
        js .done
        cmp dx, [bx + ui_widget_t.top]
        jbe .done
        mov [bx + ui_widget_t.top], dx
.done:  pop dx
        pop ax
        ret
