; user/libui/layout.inc: libui's layout: every widget's rectangle, worked out from the window's size.
;
; Job: a tiled window has whatever size the window manager gives it, so a program does not place its widgets: it
; puts them in BOXES, and this file gives each its rectangle whenever the window is exposed. A box is a column
; (UI_KIND_VBOX) or a row (UI_KIND_HBOX) of the widgets that follow it in the table, up to its UI_END; boxes nest.
; Along the box (down a column, across a row) each child gets what it WISHES: its .rows or .cells times 8 pixels,
; or in a column, when .rows is 0, its kind's own height (a label 16 pixels, a button 24 ...); a child that wishes
; nothing (a list, a space, a box, a button in a row) is ELASTIC: the elastic children share equally what the
; others leave. Between two children is the box's gap, and round them all its padding. Across the box a child of
; a column is as wide as the column (or its .cells, if it names any), and a child of a row is as tall as its own
; height, centred in the row.
;
; Text can only start on a whole byte of the screen (docs/WINDOWS.md), so every x and every width here is a
; multiple of 8: a program gives paddings and gaps of rows in multiples of 8 pixels, and an elastic share across is
; rounded down to one. Heights are free. A HIDDEN child (UI_HIDDEN) is given no size and no gap: the others use its room.

UI_BOX_SHARE        equ 0               ; ui_layout_box's variables, from BP: an elastic child's size along the box
UI_BOX_AT           equ 2               ; where the next child starts along the box
UI_BOX_SIDE         equ 4               ; where the children start across it
UI_BOX_ACROSS       equ 6               ; the room across it
UI_BOX_GAP          equ 8               ; the gap between two children
UI_BOX_KIND         equ 10              ; UI_KIND_VBOX or UI_KIND_HBOX
UI_BOX_LOCALS       equ 12

        section .rodata
; Each kind's own height in a column, in pixels (0: elastic).
ui_heights          db 0, 0, 0, UI_ROW, UI_CONTROL, UI_CONTROL, UI_CONTROL, 0, UI_ROW, UI_CELL, 0

        section .text

; ui_layout: give every widget of the table its rectangle: the first has the whole inside of the window (its width
; rounded down to whole cells).
;   in:  BP = the ui_t
;   out: nothing
ui_layout:
        push ax
        push bx
        mov bx, [bp + ui_t.widgets]
        xor ax, ax
        mov [bx + ui_widget_t.x], ax
        mov [bx + ui_widget_t.y], ax
        mov ax, [bp + ui_t.win + win_t.w]
        and ax, ~(UI_CELL - 1)
        mov [bx + ui_widget_t.w], ax
        mov ax, [bp + ui_t.win + win_t.h]
        mov [bx + ui_widget_t.h], ax
        call ui_layout_box
        pop bx
        pop ax
        ret

; ui_after: the widget after a widget and, if it is a box, after everything in it.
;   in:  SI = a widget
;   out: SI = the next widget at its level
ui_after:
        push ax
        push cx
        xor cx, cx                      ; CX = how many boxes are open
.next:  mov al, [si + ui_widget_t.kind]
        add si, ui_widget_t_size
        cmp al, UI_KIND_HBOX
        ja .leaf
        test al, al
        jz .close
        inc cx
        jmp .next
.close: dec cx
        jg .next
        jmp .done
.leaf:  test cx, cx
        jnz .next
.done:  pop cx
        pop ax
        ret

; ui_wish: what a widget wishes along a box.
;   in:  SI = the widget, AL = the box's kind (UI_KIND_VBOX: its height; UI_KIND_HBOX: its width)
;   out: AX = pixels (0: elastic)
ui_wish:
        cmp al, UI_KIND_VBOX
        je ui_wish_height
        mov al, [si + ui_widget_t.cells]
        jmp ui_wish_height.times
; ui_wish_height: the height a widget wishes: its .rows, or its kind's own.
;   in:  SI = the widget
;   out: AX = pixels (0: elastic)
ui_wish_height:
        mov al, [si + ui_widget_t.rows]
        test al, al
        jnz .times
        push bx
        mov bl, [si + ui_widget_t.kind]
        xor bh, bh
        mov al, [cs:ui_heights + bx]
        pop bx
        xor ah, ah
        ret
.times: xor ah, ah
        shl ax, 1
        shl ax, 1
        shl ax, 1
        ret

; ui_layout_box: lay out a box's children inside its rectangle, and the boxes among them. A widget that is no box
; has no children: nothing to do.
;   in:  BX = the box (its rectangle set)
;   out: nothing
ui_layout_box:
        cmp byte [bx + ui_widget_t.kind], UI_KIND_VBOX
        jb .leaf
        cmp byte [bx + ui_widget_t.kind], UI_KIND_HBOX
        jbe .box
.leaf:  ret
.box:   push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        sub sp, UI_BOX_LOCALS
        mov bp, sp
        mov al, [bx + ui_widget_t.kind]
        xor ah, ah
        mov [bp + UI_BOX_KIND], ax
        mov ax, [bx + ui_widget_t.top]
        mov [bp + UI_BOX_GAP], ax
        mov di, [bx + ui_widget_t.max]  ; DI = the padding
        mov ax, [bx + ui_widget_t.x]    ; AX, CX = where the inside starts across and down; DX, SI = its size
        add ax, di
        mov cx, [bx + ui_widget_t.y]
        add cx, di
        shl di, 1
        mov dx, [bx + ui_widget_t.w]
        sub dx, di
        jns .wide
        xor dx, dx
.wide:  mov si, [bx + ui_widget_t.h]
        sub si, di
        jns .tall
        xor si, si
.tall:  cmp byte [bp + UI_BOX_KIND], UI_KIND_VBOX
        je .column
        xchg ax, cx                     ; a row: along is across the screen
        xchg dx, si
.column:
        mov [bp + UI_BOX_SIDE], ax      ; (a column: its left edge; a row: its top)
        mov [bp + UI_BOX_AT], cx
        mov [bp + UI_BOX_ACROSS], dx
        mov di, si                      ; DI = the room along the box
        lea si, [bx + ui_widget_t_size] ; the first child
        push si
        xor cx, cx                      ; CX = the elastic children, DX = what the others and the gaps take
        xor dx, dx
.measure:
        cmp byte [si + ui_widget_t.kind], UI_END_BOX
        je .measured
        test byte [si + ui_widget_t.flags], UI_HIDDEN
        jnz .skipped                    ; a hidden child takes no room, and no gap
        mov al, [bp + UI_BOX_KIND]
        call ui_wish
        test ax, ax
        jnz .fixed
        inc cx
.fixed: add dx, ax
        add dx, [bp + UI_BOX_GAP]
.skipped:
        call ui_after
        jmp .measure
.measured:
        pop si
        xor ax, ax
        jcxz .shared                    ; no elastic child: no share
        sub dx, [bp + UI_BOX_GAP]       ; (one gap fewer than children)
        mov ax, di
        sub ax, dx
        jns .left
        xor ax, ax
.left:  xor dx, dx
        div cx                          ; AX = each elastic child's share
        cmp byte [bp + UI_BOX_KIND], UI_KIND_VBOX
        je .shared
        and ax, ~(UI_CELL - 1)
.shared:
        mov [bp + UI_BOX_SHARE], ax
.place: cmp byte [si + ui_widget_t.kind], UI_END_BOX
        je .done
        test byte [si + ui_widget_t.flags], UI_HIDDEN
        jz .shown
        xor ax, ax                      ; hidden: no size, so nothing is drawn or hit
        mov [si + ui_widget_t.w], ax
        mov [si + ui_widget_t.h], ax
        call ui_after
        jmp .place
.shown: mov al, [bp + UI_BOX_KIND]
        call ui_wish
        test ax, ax
        jnz .sized
        mov ax, [bp + UI_BOX_SHARE]
.sized: mov cx, [bp + UI_BOX_AT]        ; CX = where it starts along the box, AX = its size along it
        mov dx, cx
        add dx, ax
        add dx, [bp + UI_BOX_GAP]
        mov [bp + UI_BOX_AT], dx
        mov dx, [bp + UI_BOX_ACROSS]
        cmp byte [bp + UI_BOX_KIND], UI_KIND_VBOX
        jne .in_row
        mov [si + ui_widget_t.y], cx
        mov [si + ui_widget_t.h], ax
        mov ax, [bp + UI_BOX_SIDE]
        mov [si + ui_widget_t.x], ax
        mov al, [si + ui_widget_t.cells]        ; as wide as the column, or its own width if that is less
        xor ah, ah
        shl ax, 1
        shl ax, 1
        shl ax, 1
        jz .full
        cmp ax, dx
        jb .width
.full:  mov ax, dx
.width: mov [si + ui_widget_t.w], ax
        jmp .placed
.in_row:
        mov [si + ui_widget_t.x], cx
        mov [si + ui_widget_t.w], ax
        call ui_wish_height             ; as tall as it wishes, centred; or as the row
        test ax, ax
        jz .whole
        cmp ax, dx
        jb .height
.whole: mov ax, dx
.height:
        mov [si + ui_widget_t.h], ax
        sub dx, ax
        shr dx, 1
        add dx, [bp + UI_BOX_SIDE]
        mov [si + ui_widget_t.y], dx
.placed:
        mov bx, si
        call ui_layout_box              ; its own children, if it is a box
        call ui_after
        jmp .place
.done:  add sp, UI_BOX_LOCALS
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
