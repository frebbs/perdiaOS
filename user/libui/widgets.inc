; user/libui/widgets.inc: libui's widgets as they are drawn: label, button, toggle, field, list, meter, rule.
;
; Job: one routine per kind of widget (ui_paint, user/libui/paint.inc, calls them through ui_painters), each
; drawing the widget in its rectangle from the widget's own record: nothing is remembered between two drawings, so
; a program changes a widget by changing its record and asking for it to be drawn (ui_redraw). The look
; (docs/APPLICATIONS.md, "The look"):
;   - a LABEL is text on the background, in its colour;
;   - a BUTTON is a pill: dim with a bright caption, the accent with a dark caption when it has the focus, bright
;     while the pointer holds it down;
;   - a TOGGLE is a caption and a switch at its right: a dim track with the knob at the left when off, the accent
;     with the knob at the right when on; the focus draws a ring round the whole widget;
;   - a FIELD is a ring (dim, or the accent with the focus) round its text, the cursor a cell in the accent;
;   - a LIST is rows of text; the selected row is a bar, the accent when the list has the focus, dim when not; a
;     thin scroll bar at its right shows where the rows shown are among all of them;
;   - a METER is a thin rounded track, filled from the left in its colour;
;   - a RULE is a line across.
; Each routine is called with BP = the ui_t and BX = the widget, and may change AX, CX, DX, SI and DI. A routine
; that draws a frame draws it only when the widget is UI_DIRTY: a change of content (UI_CHANGED) leaves it alone.

UI_SWITCH_W         equ 32              ; a toggle's switch
UI_SWITCH_H         equ 16
UI_SWITCH_ROOM      equ 6               ; the cells a toggle keeps at its right for the switch
UI_KNOB             equ 5               ; its knob's radius
UI_METER_H          equ 8               ; a meter's bar
UI_BAR_W            equ 4               ; a list's scroll bar's thumb
UI_THUMB_MIN        equ 8               ; ... at least this tall

        section .text

; ui_paint_label: a label: its text in its colour, placed by its flags, the rest of its row blank.
;   in:  BP = the ui_t, BX = the label
;   out: nothing
ui_paint_label:
        call ui_text_row
        mov si, [bx + ui_widget_t.text]
        mov al, [bx + ui_widget_t.colour]
        mov ah, UI_BACK
        push bx
        mov bl, [bx + ui_widget_t.flags]
        and bl, UI_RIGHT | UI_CENTRE
        call ui_cells
        pop bx
        ret

; ui_paint_button: a button: a pill and its caption, centred.
;   in:  BP = the ui_t, BX = the button
;   out: nothing
ui_paint_button:
        mov ax, UI_BRIGHT | (UI_LINE << 8)      ; AL = the caption's colour, AH = the pill's
        test byte [bx + ui_widget_t.flags], UI_DISABLED
        jz .able
        mov al, UI_BACK
.able:  cmp bx, [bp + ui_t.focus]
        jne .held
        mov ax, UI_BACK | (UI_ACCENT << 8)
.held:  test byte [bx + ui_widget_t.flags], UI_PRESSED
        jz .draw
        mov ax, UI_BACK | (UI_BRIGHT << 8)
.draw:  push ax
        mov al, ah
        call ui_rect
        call ui_round
        pop ax
        call ui_text_row
        add cx, UI_CELL
        sub di, 2
        mov si, [bx + ui_widget_t.text]
        push bx
        mov bl, UI_CENTRE
        call ui_cells
        pop bx
        ret

; ui_paint_toggle: a toggle: its caption, and its switch off or on; the focus's ring when all of it is drawn.
;   in:  BP = the ui_t, BX = the toggle
;   out: nothing
ui_paint_toggle:
        test byte [bx + ui_widget_t.flags], UI_DIRTY
        jz .switch
        mov al, UI_BACK
        call ui_frame
        call ui_text_row
        add cx, UI_CELL
        sub di, UI_SWITCH_ROOM + 1
        mov si, [bx + ui_widget_t.text]
        mov ax, UI_TEXT | (UI_BACK << 8)
        cmp bx, [bp + ui_t.focus]
        jne .caption
        mov al, UI_BRIGHT
.caption:
        push bx
        xor bl, bl
        call ui_cells
        pop bx
.switch:
        mov cx, [bx + ui_widget_t.x]    ; the switch: at the right, centred in the height
        add cx, [bx + ui_widget_t.w]
        sub cx, UI_SWITCH_W + UI_CELL
        mov dx, [bx + ui_widget_t.h]
        sub dx, UI_SWITCH_H
        sar dx, 1
        add dx, [bx + ui_widget_t.y]
        mov si, UI_SWITCH_W
        mov di, UI_SWITCH_H
        mov al, UI_LINE
        cmp word [bx + ui_widget_t.value], 0
        je .track
        mov al, UI_ACCENT
.track: call ui_round
        add cx, UI_SWITCH_H / 2 - 1     ; the knob: a circle at the track's left end, or its right
        add dx, UI_SWITCH_H / 2 - 1
        mov al, UI_TEXT
        cmp word [bx + ui_widget_t.value], 0
        je .knob
        add cx, UI_SWITCH_W - UI_SWITCH_H + 1
        mov al, UI_BRIGHT
.knob:  mov si, UI_KNOB
        jmp ui_g_disc

; ui_field_cells: how many characters a field shows.
;   in:  BX = the field
;   out: AX = the cells for its text
ui_field_cells:
        mov ax, [bx + ui_widget_t.w]
        shr ax, 1
        shr ax, 1
        shr ax, 1
        sub ax, 2
        ret

; ui_paint_field: a field: its ring when all of it is drawn, then its text from the first character shown, and the
; cursor's cell in the accent while it has the focus.
;   in:  BP = the ui_t, BX = the field
;   out: nothing
ui_paint_field:
        test byte [bx + ui_widget_t.flags], UI_DIRTY
        jz .text
        mov al, UI_LINE
        call ui_frame
.text:  call ui_text_row
        add cx, UI_CELL
        sub di, 2
        mov si, [bx + ui_widget_t.text]
        add si, [bx + ui_widget_t.top]
        mov ax, UI_BRIGHT | (UI_BACK << 8)
        push bx
        xor bl, bl
        call ui_cells
        pop bx
        cmp bx, [bp + ui_t.focus]
        jne .done
        mov ax, [bx + ui_widget_t.value]        ; the cursor: the character under it, or a blank at the text's end
        mov si, [bx + ui_widget_t.text]
        add si, ax
        sub ax, [bx + ui_widget_t.top]
        cmp ax, di
        jae .done
        shl ax, 1
        shl ax, 1
        shl ax, 1
        add cx, ax
        mov al, [si]
        test al, al
        jnz .cell
        mov al, ' '
.cell:  xor ah, ah
        push ax                         ; the character and a zero: a text of one cell
        mov si, sp
        mov ax, UI_BACK | (UI_ACCENT << 8)
        call ui_g_text
        pop ax
.done:  ret

; ui_list_rows: how many rows a list shows.
;   in:  BX = the list
;   out: AX = the rows
ui_list_rows:
        mov ax, [bx + ui_widget_t.h]
        shr ax, 1
        shr ax, 1
        shr ax, 1
        shr ax, 1
        ret

; ui_list_fit: keep a list's numbers sound: the selection on a row there is, and shown: the first row shown moves
; just as far as the selection needs.
;   in:  BX = the list
;   out: CF set when the first row shown has changed; else clear
ui_list_fit:
        push ax
        push cx
        push dx
        mov dx, [bx + ui_widget_t.top]  ; DX = the first row shown before
        mov cx, [bx + ui_widget_t.value]
        mov ax, [bx + ui_widget_t.max]
        cmp cx, ax
        jb .on_a_row
        mov cx, ax
        sub cx, 1                       ; the last row (an empty list: row 0)
        adc cx, 0
        mov [bx + ui_widget_t.value], cx
.on_a_row:
        cmp cx, [bx + ui_widget_t.top]
        jae .below
        mov [bx + ui_widget_t.top], cx  ; above the rows shown: it becomes the first
.below: call ui_list_rows
        test ax, ax
        jz .done
        sub cx, ax
        inc cx                          ; CX = the first row that still shows the selection as the last
        js .end
        cmp cx, [bx + ui_widget_t.top]
        jbe .end
        mov [bx + ui_widget_t.top], cx
.end:   mov cx, [bx + ui_widget_t.max]  ; and no blank rows under the last item while rows are hidden above
        sub cx, ax
        jae .most
        xor cx, cx
.most:  cmp [bx + ui_widget_t.top], cx
        jbe .done
        mov [bx + ui_widget_t.top], cx
.done:  cmp dx, [bx + ui_widget_t.top]
        je .same                        ; (CF clear)
        stc
.same:  pop dx
        pop cx
        pop ax
        ret

; ui_paint_list: a list: every row shown, and the scroll bar.
;   in:  BP = the ui_t, BX = the list
;   out: nothing
ui_paint_list:
        call ui_list_fit
        call ui_list_rows
        mov cx, ax
        jcxz .bar
        mov ax, [bx + ui_widget_t.top]
.row:   call ui_list_row
        inc ax
        loop .row
.bar:   mov cx, [bx + ui_widget_t.x]    ; the scroll bar's column: cleared, then the thumb
        add cx, [bx + ui_widget_t.w]
        sub cx, UI_CELL
        mov dx, [bx + ui_widget_t.y]
        mov si, UI_CELL
        mov di, [bx + ui_widget_t.h]
        mov al, UI_BACK
        call ui_g_fill
        call ui_list_rows
        mov si, ax                      ; SI = the rows shown
        mov ax, [bx + ui_widget_t.max]
        cmp ax, si
        jbe .done                       ; every row is shown: no bar
        push ax
        mov ax, di
        mul si
        pop cx                          ; CX = all the rows
        div cx                          ; AX = the thumb's height: the share of the rows shown
        cmp ax, UI_THUMB_MIN
        jae .thumb
        mov ax, UI_THUMB_MIN
.thumb: sub cx, si                      ; CX = the most the first row shown can be
        sub di, ax                      ; DI = how far the thumb can go down
        push ax
        mov ax, di
        mul word [bx + ui_widget_t.top]
        div cx
        pop di                          ; DI = the thumb's height
        mov dx, [bx + ui_widget_t.y]
        add dx, ax
        mov cx, [bx + ui_widget_t.x]
        add cx, [bx + ui_widget_t.w]
        sub cx, UI_CELL - 2
        mov si, UI_BAR_W
        mov al, UI_LINE
        cmp bx, [bp + ui_t.focus]
        jne .draw
        mov al, UI_TEXT
.draw:  call ui_round
.done:  ret

; ui_list_row: one row of a list, if it is among those shown: its item's text (blank past the last item), as a bar
; when it is the selected one.
;   in:  BP = the ui_t, BX = the list, AX = the row (its item's number)
;   out: nothing
ui_list_row:
        push ax
        push cx
        push dx
        push si
        push di
        mov dx, ax                      ; DX = the row
        sub ax, [bx + ui_widget_t.top]
        jb .done
        mov cx, ax                      ; CX = its place among the rows shown
        call ui_list_rows
        cmp cx, ax
        jae .done
        xor si, si                      ; SI = its text; AL = its colour
        mov ax, UI_TEXT | (UI_BACK << 8)
        cmp dx, [bx + ui_widget_t.max]
        jae .place
        mov al, [bx + ui_widget_t.stride]
        xor ah, ah
        test al, al
        jz .pointers
        push dx
        mul dx
        pop dx
        mov si, [bx + ui_widget_t.text] ; items of a fixed size, one after another
        add si, ax
        jmp .item
.pointers:
        mov si, dx                      ; a table of pointers to the items
        shl si, 1
        add si, [bx + ui_widget_t.text]
        mov si, [si]
.item:  mov ax, UI_TEXT | (UI_BACK << 8)
        test byte [bx + ui_widget_t.flags], UI_COLOURED
        jz .chosen
        mov al, [si]                    ; the item's first byte is its colour
        inc si
.chosen:
        cmp dx, [bx + ui_widget_t.value]
        jne .place
        mov ax, UI_BRIGHT | (UI_LINE << 8)
        cmp bx, [bp + ui_t.focus]
        jne .place
        mov ax, UI_BACK | (UI_ACCENT << 8)
.place: mov dx, cx                      ; y: the row's place times a row's height
        mov cl, 4
        shl dx, cl
        add dx, [bx + ui_widget_t.y]
        mov cx, [bx + ui_widget_t.x]
        mov di, [bx + ui_widget_t.w]
        shr di, 1
        shr di, 1
        shr di, 1
        dec di                          ; (the last cell is the scroll bar's)
        push bx
        mov bl, UI_INDENT
        call ui_cells
        pop bx
.done:  pop di
        pop si
        pop dx
        pop cx
        pop ax
        ret

; ui_paint_meter: a meter: its track, and over it the bar: the value's share of the most, of the width.
;   in:  BP = the ui_t, BX = the meter
;   out: nothing
ui_paint_meter:
        call ui_rect
        sub di, UI_METER_H
        sar di, 1
        add dx, di
        mov di, UI_METER_H
        mov al, UI_LINE
        call ui_round
        mov ax, [bx + ui_widget_t.value]
        mov cx, [bx + ui_widget_t.max]
        cmp ax, cx
        jbe .share
        mov ax, cx                      ; (more than full is full)
.share: test ax, ax
        jz .done
        push dx
        mul si
        div cx                          ; AX = the bar's width (the most is not 0: the value is not)
        pop dx
        cmp ax, UI_METER_H
        jae .bar
        mov ax, UI_METER_H              ; at least a dot
.bar:   mov si, ax
        mov cx, [bx + ui_widget_t.x]
        mov al, [bx + ui_widget_t.colour]
        test al, al
        jnz .draw
        mov al, UI_ACCENT
.draw:  call ui_round
.done:  ret

; ui_paint_rule: a rule: a line across the middle of its rectangle.
;   in:  BP = the ui_t, BX = the rule
;   out: nothing
ui_paint_rule:
        call ui_rect
        shr di, 1
        add dx, di
        mov di, 1
        mov al, UI_LINE
        jmp ui_g_fill
