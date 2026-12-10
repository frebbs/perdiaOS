; user/libui/pointer.inc: libui's pointer: what a mouse does to the widgets, by where it is.
;
; Job: the widgets' behaviour under a pointer, ready for the mouse (step 13). Decided 2026-12-07: a pointer event
; says where the pointer is in the window's inside (x, y, in pixels) and which buttons are held; libui compares
; the buttons with those of the event before to find a PRESS or a RELEASE of the left button, and finds the widget
; under the pointer by its rectangle (HIT-TESTING: ui_hit). Then:
;   - a press on a widget that takes the focus gives it the focus, and: a BUTTON is held down (drawn bright) until
;     the release, which presses it (UI_EV_ACTIVATE) if the pointer is still on it, as buttons do everywhere, so a
;     press can be taken back by moving away; a TOGGLE switches (UI_EV_CHANGE); a LIST selects the row under the
;     pointer (UI_EV_CHANGE), and a press on the row already selected chooses it (UI_EV_ACTIVATE); a FIELD puts its
;     cursor at the character under the pointer;
;   - a press on a list's SCROLL BAR (its last cell) holds the bar: while the left button stays down the pointer's moves
;     drag the rows (ui_list_drag: UI_EV_CHANGE), and the release chooses nothing (decided 2026-12-10);
;   - anything else (a move, a press on no widget, the other buttons) is the program's: UI_EV_POINTER.
; The events come from ui_next_event when the window's event is UI_WIN_EV_POINTER (user/libui/exports.inc: /dev/win's
; WIN_EV_POINTER, which the window server sends for the window under the pointer); ui_pointer, an entry point, takes
; the same numbers from the program, so the widgets are tested without a mouse (/bin/uitest).

        section .text

; ui_pointer: a pointer event given by the program: as if the pointer were there with those buttons held.
;   in:  BX = the ui_t, CX = x, DX = y (pixels of the window's inside), AL = the buttons held (UI_BUTTON_*)
;   out: AL = the event (0: none; UI_EV_ACTIVATE, UI_EV_CHANGE, UI_EV_POINTER), SI = its widget (0: none), AH = the
;        buttons
ui_pointer:
        push bp
        mov bp, bx
        call ui_pointer_at
        pop bp
        ret

; ui_hit: the widget that takes the focus under a point.
;   in:  BP = the ui_t, CX = x, DX = y
;   out: BX = the widget, or 0 when there is none there
ui_hit:
        push ax
        mov bx, [bp + ui_t.widgets]
.next:  cmp bx, [bp + ui_t.end]
        jae .none
        call ui_takes_focus
        jc .step
        mov ax, cx
        sub ax, [bx + ui_widget_t.x]
        jl .step
        cmp ax, [bx + ui_widget_t.w]
        jge .step
        mov ax, dx
        sub ax, [bx + ui_widget_t.y]
        jl .step
        cmp ax, [bx + ui_widget_t.h]
        jl .done
.step:  add bx, ui_widget_t_size
        jmp .next
.none:  xor bx, bx
.done:  pop ax
        ret

; ui_pointer_at: a pointer event: a press or a release of the left button on a widget, or the program's.
;   in:  BP = the ui_t, CX = x, DX = y, AL = the buttons held
;   out: AL = the event (0: none), SI = its widget (0: none), AH = the buttons; CX, DX kept
ui_pointer_at:
        push bx
        push di
        mov ah, [bp + ui_t.buttons]     ; AH = the buttons before
        mov [bp + ui_t.buttons], al
        xor ah, al                      ; AH = those that changed
        test ah, UI_BUTTON_LEFT
        mov ah, al
        jz .unchanged
        test al, UI_BUTTON_LEFT
        jz .release
        call ui_hit                     ; a press
        test bx, bx
        jz .program
        call ui_focus_set
        mov si, bx
        mov al, [bx + ui_widget_t.kind]
        cmp al, UI_KIND_BUTTON
        jne .not_button
        or byte [bx + ui_widget_t.flags], UI_PRESSED | UI_DIRTY
        mov [bp + ui_t.held], bx
        jmp .none
.not_button:
        cmp al, UI_KIND_TOGGLE
        jne .not_toggle
        call ui_toggle_switch
        jmp .done
.not_toggle:
        cmp al, UI_KIND_LIST
        jne .field
        call ui_on_bar                  ; on the scroll bar of a list that has one: it is held, and drags the rows
        jc .rows
        mov [bp + ui_t.held], bx
        or byte [bp + ui_t.state], UI_STATE_DRAG
        call ui_list_drag
        jmp .done
.rows:  mov di, dx                      ; the row under the pointer
        sub di, [bx + ui_widget_t.y]
        shr di, 1
        shr di, 1
        shr di, 1
        shr di, 1
        add di, [bx + ui_widget_t.top]
        cmp di, [bx + ui_widget_t.max]
        jae .none                       ; under the last item
        mov al, UI_EV_ACTIVATE
        cmp di, [bx + ui_widget_t.value]
        je .done
        mov [bx + ui_widget_t.value], di
        or byte [bx + ui_widget_t.flags], UI_CHANGED
        mov al, UI_EV_CHANGE
        jmp .done
.field: push dx
        call ui_field_length            ; DX = the text's length
        mov di, cx                      ; the character under the pointer (the text starts a cell in)
        sub di, [bx + ui_widget_t.x]
        sub di, UI_CELL
        jns .cell
        xor di, di
.cell:  shr di, 1
        shr di, 1
        shr di, 1
        add di, [bx + ui_widget_t.top]
        cmp di, dx
        jbe .put
        mov di, dx
.put:   pop dx
        mov [bx + ui_widget_t.value], di
        or byte [bx + ui_widget_t.flags], UI_CHANGED
        jmp .none
.release:
        test byte [bp + ui_t.state], UI_STATE_DRAG
        jz .button_up
        and byte [bp + ui_t.state], ~UI_STATE_DRAG      ; a scroll bar let go: nothing is chosen
        mov word [bp + ui_t.held], 0
        jmp .none
.button_up:
        mov si, [bp + ui_t.held]
        test si, si
        jz .program
        mov word [bp + ui_t.held], 0
        and byte [si + ui_widget_t.flags], ~UI_PRESSED
        or byte [si + ui_widget_t.flags], UI_DIRTY
        call ui_hit
        cmp bx, si
        mov al, UI_EV_ACTIVATE
        je .done
.none:  xor al, al
        xor si, si
        jmp .done
.unchanged:
        test byte [bp + ui_t.state], UI_STATE_DRAG
        jz .program
        test al, UI_BUTTON_LEFT
        jz .program
        mov bx, [bp + ui_t.held]        ; the left button still holds a scroll bar: the pointer moves it
        mov si, bx
        call ui_list_drag
        jmp .done
.program:
        mov al, UI_EV_POINTER
        xor si, si
.done:  mov ah, [bp + ui_t.buttons]
        pop di
        pop bx
        ret

; ui_on_bar: is a point on a list's scroll bar (its last cell), the list having more rows than it shows?
;   in:  BP = the ui_t, BX = the list, CX = x
;   out: CF clear when it is; CF set when not
ui_on_bar:
        push ax
        mov ax, [bx + ui_widget_t.x]
        add ax, [bx + ui_widget_t.w]
        sub ax, UI_CELL
        cmp cx, ax
        jl .no
        call ui_list_rows
        cmp ax, [bx + ui_widget_t.max]
        jae .no                         ; every row is shown: no bar
        pop ax
        clc
        ret
.no:    pop ax
        stc
        ret

; ui_list_drag: the pointer holds a list's scroll bar: the first row shown goes where the pointer is, in proportion
; to the bar's length, and the selection moves with it (the selection is kept in view: ui_list_fit).
;   in:  BP = the ui_t, BX = the list, DX = the pointer's y
;   out: AL = UI_EV_CHANGE when the rows moved, else 0; CX, DX kept
ui_list_drag:
        push cx
        push dx
        push di
        call ui_list_rows
        mov cx, [bx + ui_widget_t.max]
        sub cx, ax                      ; CX = the most the first row shown can be
        jbe .none
        mov ax, dx
        sub ax, [bx + ui_widget_t.y]
        jns .below
        xor ax, ax
.below: mov di, [bx + ui_widget_t.h]
        dec di
        cmp ax, di
        jbe .inside
        mov ax, di
.inside:
        inc di                          ; DI = the bar's length
        inc cx
        mul cx                          ; DX:AX = how far down the bar times the first rows there can be
        dec cx
        div di                          ; AX = the first row shown asked for
        cmp ax, cx
        jbe .set
        mov ax, cx
.set:   mov dx, [bx + ui_widget_t.top]  ; DX = the first row shown before
        sub ax, dx                      ; AX = how far it moves
        jz .none
        add [bx + ui_widget_t.top], ax
        add ax, [bx + ui_widget_t.value]        ; the selection moves as far
        jns .selected
        xor ax, ax
.selected:
        mov [bx + ui_widget_t.value], ax
        call ui_list_fit
        or byte [bx + ui_widget_t.flags], UI_CHANGED
        mov al, UI_EV_CHANGE
        jmp .done
.none:  xor al, al
.done:  pop di
        pop dx
        pop cx
        ret
