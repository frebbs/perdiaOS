; user/libui/paint.inc: libui's drawing tools: rounded shapes, rows of text cells, and the dispatch to each kind.
;
; Job: what every widget is drawn with (user/libui/widgets.inc has the widgets themselves). The look is flat and
; dark (docs/APPLICATIONS.md, "The look"): surfaces in the background's colour, shapes with ROUNDED ends, the accent
; colour on what has the focus. libgfx draws rectangles, ellipses and text, so a rounded rectangle is made of three
; rectangles (a middle one of the full height, and a lower strip at each side) and a filled circle in each corner;
; with the radius half the height it is a pill. Text is drawn in whole CELLS: a row of n cells is one request that
; paints the characters and their background together, padded with spaces to the row's width, so drawing a text
; over an older, longer one needs no clearing first, and nothing flickers.
;
; Every routine here takes the ui_t in BP and sends its requests to the ui_t's batch (ui_t.gfx); the batch is sent
; by ui_pending. A drawing error (the window gone) is not reported here: the next event is the window's close.

UI_RADIUS           equ 11              ; the corners' radius, at most: a control of 24 pixels is a pill
UI_CELLS_MAX        equ 80              ; the longest row of text: the screen's width
UI_INDENT           equ 0x01            ; ui_cells: leave the first cell blank (with UI_RIGHT and UI_CENTRE: the widget's flags)

        section .rodata
; How each kind is drawn.
ui_painters         dw ui_paint_nothing, ui_paint_nothing, ui_paint_nothing, ui_paint_label, ui_paint_button
                    dw ui_paint_toggle, ui_paint_field, ui_paint_list, ui_paint_meter, ui_paint_rule
                    dw ui_paint_nothing

        section .text

; ui_paint: draw a widget marked for drawing: all of it (UI_DIRTY), or its content (UI_CHANGED alone), and take
; the marks off. A widget with no room (a window too small) is not drawn.
;   in:  BP = the ui_t, BX = the widget
;   out: nothing; AX, CX, DX, SI, DI changed
ui_paint:
        cmp word [bx + ui_widget_t.w], 2 * UI_CELL
        jl .done
        cmp word [bx + ui_widget_t.h], UI_CELL
        jl .done
        mov al, [bx + ui_widget_t.kind]
        cmp al, UI_KINDS
        jae .done
        xor ah, ah
        shl ax, 1
        mov di, ax
        call [cs:ui_painters + di]
.done:  and byte [bx + ui_widget_t.flags], ~(UI_DIRTY | UI_CHANGED)
        ret

; ui_paint_nothing: a box or a space: nothing to draw.
;   in:  nothing
;   out: nothing
ui_paint_nothing:
        ret

; ui_g_fill: a filled rectangle in the window's batch.
;   in:  BP = the ui_t, AL = the colour, CX = x, DX = y, SI = the width, DI = the height
;   out: nothing
ui_g_fill:
        push ax
        push bx
        lea bx, [bp + ui_t.gfx]
        call gfx_fill
        pop bx
        pop ax
        ret

; ui_g_disc: a filled circle in the window's batch.
;   in:  BP = the ui_t, AL = the colour, CX, DX = the centre, SI = the radius
;   out: nothing
ui_g_disc:
        push ax
        push bx
        push di
        mov di, si
        lea bx, [bp + ui_t.gfx]
        call gfx_fill_ellipse
        pop di
        pop bx
        pop ax
        ret

; ui_g_text: text in the window's batch.
;   in:  BP = the ui_t, AL = the colour, AH = the cells' background, CX = x (a multiple of 8), DX = y, SI = the text
;   out: nothing
ui_g_text:
        push ax
        push bx
        lea bx, [bp + ui_t.gfx]
        call gfx_text
        pop bx
        pop ax
        ret

; ui_rect: a widget's rectangle.
;   in:  BX = the widget
;   out: CX = x, DX = y, SI = the width, DI = the height
ui_rect:
        mov cx, [bx + ui_widget_t.x]
        mov dx, [bx + ui_widget_t.y]
        mov si, [bx + ui_widget_t.w]
        mov di, [bx + ui_widget_t.h]
        ret

; ui_text_row: where a widget's one row of text goes: at its left edge, centred in its height.
;   in:  BX = the widget
;   out: CX = x, DX = y, DI = the cells it is wide
ui_text_row:
        mov cx, [bx + ui_widget_t.x]
        mov dx, [bx + ui_widget_t.h]
        sub dx, UI_ROW
        sar dx, 1
        add dx, [bx + ui_widget_t.y]
        mov di, [bx + ui_widget_t.w]
        shr di, 1
        shr di, 1
        shr di, 1
        ret

; ui_round: a filled rectangle with rounded corners: a pill when it is no taller than twice UI_RADIUS and a bit.
;   in:  BP = the ui_t, AL = the colour, CX = x, DX = y, SI = the width, DI = the height
;   out: nothing
ui_round:
        push bx
        push cx
        push dx
        push si
        push di
        test si, si
        jle .done
        test di, di
        jle .done
        mov bx, di                      ; BX = the radius: half the height or the width at most, and UI_RADIUS
        dec bx
        shr bx, 1
        cmp bx, UI_RADIUS
        jbe .height
        mov bx, UI_RADIUS
.height:
        push ax
        mov ax, si
        dec ax
        shr ax, 1
        cmp bx, ax
        jbe .width
        mov bx, ax
.width: pop ax
        push cx                         ; the middle, of the full height
        push si
        add cx, bx
        sub si, bx
        sub si, bx
        call ui_g_fill
        pop si
        pop cx
        test bx, bx
        jz .done
        push dx                         ; the two sides, without the corners
        push di
        add dx, bx
        sub di, bx
        sub di, bx
        push si
        mov si, bx
        call ui_g_fill
        pop si
        push cx
        add cx, si
        sub cx, bx
        push si
        mov si, bx
        call ui_g_fill
        pop si
        pop cx
        pop di
        pop dx
        add cx, bx                      ; the corners: a circle at each, its centre a radius in from both edges
        add dx, bx
        sub si, bx
        sub si, bx
        dec si                          ; SI, DI = from the left centres to the right ones, the upper to the lower
        sub di, bx
        sub di, bx
        dec di
        xchg si, bx                     ; (SI = the radius, BX = the way across)
        call ui_g_disc
        add cx, bx
        call ui_g_disc
        add dx, di
        call ui_g_disc
        sub cx, bx
        call ui_g_disc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; ui_frame: a widget's frame: a rounded ring two pixels thick round its rectangle, in the accent colour when the
; widget has the focus, the inside in the background's colour.
;   in:  BP = the ui_t, BX = the widget, AL = the ring's colour without the focus (UI_BACK: none)
;   out: nothing; AX, CX, DX, SI, DI changed
ui_frame:
        call ui_rect
        cmp bx, [bp + ui_t.focus]
        jne .ring
        mov al, UI_ACCENT
.ring:  call ui_round
        cmp al, UI_BACK
        je .done
        add cx, 2
        add dx, 2
        sub si, 4
        sub di, 4
        mov al, UI_BACK
        call ui_round
.done:  ret

; ui_cells: a row of text cells: a text in a number of cells, the rest of them blank, in one request.
;   in:  BP = the ui_t, SI = the text (0: none), AL = its colour, AH = the cells' colour, CX = x, DX = y,
;        DI = the cells (at most UI_CELLS_MAX are drawn), BL = UI_RIGHT or UI_CENTRE to place the text so, else it
;        starts at the left; with UI_INDENT after one blank cell
;   out: nothing
ui_cells:
        push ax
        push bx
        push cx
        push si
        push di
        cmp di, UI_CELLS_MAX
        jle .fits
        mov di, UI_CELLS_MAX
.fits:  test di, di
        jle .done
        sub sp, UI_CELLS_MAX + 2
        push ax                         ; the colours
        push cx                         ; x
        mov ah, bl                      ; AH = how to place the text
        mov bx, sp
        add bx, 4                       ; BX = the row, on the stack
        mov cx, di
.blank: mov byte [bx], ' '
        inc bx
        loop .blank
        mov byte [bx], 0
        sub bx, di
        push bx
        test si, si
        jz .copied
        test ah, UI_INDENT
        jz .length
        inc bx
        dec di
.length:
        push si
        xor cx, cx                      ; CX = the text's characters, at most the cells left
.count: cmp cx, di
        jae .counted
        cmp byte [si], 0
        je .counted
        inc si
        inc cx
        jmp .count
.counted:
        pop si
        sub di, cx                      ; DI = the cells left blank
        test ah, UI_RIGHT | UI_CENTRE
        jz .copy
        test ah, UI_CENTRE
        jz .right
        shr di, 1
.right: add bx, di
.copy:  jcxz .copied
.char:  mov al, [si]
        mov [bx], al
        inc si
        inc bx
        loop .char
.copied:
        pop si                          ; the row
        pop cx
        pop ax
        call ui_g_text
        add sp, UI_CELLS_MAX + 2
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret
