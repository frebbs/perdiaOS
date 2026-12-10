; user/wm/vt_draw.inc: the window server's terminals on the screen: drawing their cells, scrolling them, the cursor.
;
; Job: the screen half of the terminal emulator (user/wm/vt.inc keeps the grids, and notes what changed in them).
; vt_flush makes the screen match a terminal's grid: the cell at (row, col) starts at origin + row * 1280 + col in the
; planes (one text row is 16 scan lines of 80 bytes); the rows scrolled since the last flush are moved up in ONE copy
; of the window's pixels through the latches (gfx_copy_box, all four planes at once), however many they are, and
; each row's changed span of cells is drawn in one call of the driver (gfx_draw_cells), opaque, so nothing is
; cleared first and nothing flickers. A terminal is drawn only while it is shown (VT_SHOWN); vt_repaint draws all of
; it again; vt_touch notes a damaged rectangle of cells.
;
; THE CURSOR is an underline XORed into the bottom two scan lines of its cell, in the colour that turns the cell's
; background into its foreground. Only the terminal with the keyboard's focus (vt_focus) shows one. It is taken off
; before anything is drawn and put back after (vt_flush), solid for a half-period after anything is printed or the cursor moves
; (so it never vanishes while someone types), and then BLINKS: vt_blink, called from the server's loop, XORs it in or
; out every VT_BLINK_TICKS jiffies (the kernel's console blinks from the timer's interrupt; a program has none). The
; window manager draws much more than cells: around its drawing it calls vt_freeze, which takes the cursor off and
; keeps it off (even through the vt_putc calls in between) until the matching vt_thaw.

VT_BLINK_TICKS      equ HZ / 4          ; the cursor shows or hides every quarter second: two blinks a second

        section .data
vt_focus            dw 0                ; the terminal whose cursor is drawn (0: none)

        section .bss
vt_cursor_at        resw 1              ; where the underline goes (its cell's first byte in the planes)
vt_blink_at         resw 1              ; the jiffy of the last change of the underline
vt_cursor_colour    resb 1              ; the colour it is XORed with
vt_cursor_drawn     resb 1              ; 1 while the underline is in the pixels
vt_cursor_live      resb 1              ; 1 while vt_blink may blink it (0 while anything draws)
vt_frozen           resb 1              ; vt_freeze calls not yet matched by vt_thaw
        alignb 2
vt_under            resb rect_t_size    ; vt_flush: the terminal's cells on the screen

        section .text

; vt_set_focus: give the keyboard's focus, and so the cursor, to a terminal (or to none).
;   in:  BX = the terminal, or 0 for none
;   out: nothing
vt_set_focus:
        call vt_cursor_hide
        mov [vt_focus], bx
        call vt_cursor_show
        ret

; vt_show: put a terminal on the screen or take it off: whether what is written to it is drawn. Nothing is drawn
; here (vt_repaint does that).
;   in:  BX = the terminal, AL = 1 to show it, 0 to take it off
;   out: nothing
vt_show:
        call vt_cursor_hide
        and byte [bx + vt_t.flags], ~VT_SHOWN & 0xFF
        test al, al
        jz .done
        or byte [bx + vt_t.flags], VT_SHOWN
.done:  call vt_cursor_show
        ret

; vt_freeze: take the cursor off the screen and keep it off until vt_thaw, so that a caller can draw with the VGA's
; registers (the window manager). Calls may nest.
;   in:  nothing
;   out: nothing
vt_freeze:
        call vt_cursor_hide
        inc byte [vt_frozen]
        ret

; vt_thaw: end a vt_freeze; the last one puts the cursor back.
;   in:  nothing
;   out: nothing
vt_thaw:
        dec byte [vt_frozen]
        jnz .done
        call vt_cursor_show
.done:  ret

; vt_cursor_hide: take the cursor off the screen, so a cell under it can be drawn, and stop the blinking until
; vt_cursor_show.
;   in:  nothing
;   out: nothing
vt_cursor_hide:
        mov byte [vt_cursor_live], 0    ; first: from here on vt_blink leaves the screen alone
        cmp byte [vt_cursor_drawn], 0
        je .done
        push bx
        push di
        mov bl, [vt_cursor_colour]
        mov di, [vt_cursor_at]
        call gfx_xor_underline          ; XOR again: the cell is as it was
        mov byte [vt_cursor_drawn], 0
        pop di
        pop bx
.done:  ret

; vt_cursor_show: draw the focused terminal's cursor where its col and row say, solid for a half-period, then
; blinking; nothing while a vt_freeze holds, or when no shown terminal has the focus.
;   in:  nothing
;   out: nothing
vt_cursor_show:
        cmp byte [vt_frozen], 0
        jne .none
        push bx
        mov bx, [vt_focus]
        test bx, bx
        jz .done
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        call vt_cursor_hide             ; (if it was still shown somewhere)
        push ax
        push cx
        push dx
        push di
        push es
        mov dx, [bx + vt_t.col]
        call vt_cell_offset
        mov es, [bx + vt_t.grid_seg]
        mov al, [es:di + 1]             ; the cell's attribute
        mov ah, al
        mov cl, ATTR_BG_SHIFT
        shr ah, cl
        mov al, [wm_col_active]
        xor al, ah
        and al, ALL_PLANES              ; background XOR this = the theme's accent (col.active_border)
        jnz .colour
        mov al, ALL_PLANES              ; the same colour on itself: show it anyway
.colour:
        call vt_plane_offset
        call occ_cursor                 ; under a floating window: no cursor (it would be XORed into that window)
        jc .covered
        push bx
        mov bl, al
        call gfx_xor_underline
        pop bx
        mov [vt_cursor_at], di
        mov [vt_cursor_colour], al
        mov byte [vt_cursor_drawn], 1
        mov ax, [wm_now]
        mov [vt_blink_at], ax           ; solid for a half-period from now
        mov byte [vt_cursor_live], 1    ; last: it may blink now
.covered:
        pop es
        pop di
        pop dx
        pop cx
        pop ax
.done:  pop bx
.none:  ret

; vt_blink: the server's loop's look at the cursor: every VT_BLINK_TICKS jiffies, XOR its underline in or out,
; unless something is drawing (vt_cursor_live is 0).
;   in:  nothing (wm_now: the loop's jiffies)
;   out: nothing
vt_blink:
        cmp byte [vt_cursor_live], 0
        je .done
        push ax
        mov ax, [wm_now]
        sub ax, [vt_blink_at]
        cmp ax, VT_BLINK_TICKS
        pop ax
        jb .done
        push ax
        mov ax, [wm_now]
        mov [vt_blink_at], ax
        pop ax
        push bx
        push di
        mov bl, [vt_cursor_colour]
        mov di, [vt_cursor_at]
        call gfx_xor_underline
        xor byte [vt_cursor_drawn], 1
        pop di
        pop bx
.done:  ret

; vt_repaint: draw a shown terminal again, every cell, from its grid.
;   in:  BX = the terminal
;   out: nothing
vt_repaint:
        call vt_touch_all
; vt_flush: make the screen match a terminal's grid, when it does not (VT_TOUCHED): the pixels moved up once by the
; rows scrolled since it last matched, then the changed spans drawn, row by row (or every cell, for VT_ALL), and the
; cursor put back where it is now (user/wm/vt.inc's header, "WRITING NEVER DRAWS").
;   in:  BX = the terminal
;   out: nothing
vt_flush:
        test byte [bx + vt_t.flags], VT_TOUCHED
        jz .clean
        test byte [bx + vt_t.flags], VT_SHOWN
        jz vt_spans_clear               ; off the screen: nothing to show (it is drawn whole when it comes back)
        pusha
        call occ_begin_vt               ; (the floating windows above its window are left out: user/wm/occlude.inc)
        cmp bx, [vt_focus]
        jne .hidden
        call vt_cursor_hide
.hidden:
        test byte [bx + vt_t.flags], VT_ALL
        jnz .all
        mov al, [bx + vt_t.scroll]
        test al, al
        jz .rows
        mov di, vt_under
        call vt_rect
        mov si, di
        call occ_touches                ; a floating window or its shadow lies over the cells: moving the pixels
        jc .all                         ; would move its own too, so every cell in sight is drawn instead
        PROF_ROWS
        mov dl, [bx + vt_t.rows]
        sub dl, al                      ; DL = the rows that stay on the screen, higher up
        mov ah, GFX_GLYPH_LINES
        mul ah
        mov cx, GFX_LINE_BYTES
        push dx
        mul cx                          ; AX = the bytes the rows go up by
        pop dx
        mov di, [bx + vt_t.origin]
        mov si, di
        add si, ax
        mov al, dl
        mov ah, GFX_GLYPH_LINES
        mul ah
        mov dx, ax                      ; DX = their scan lines
        xor ch, ch
        mov cl, [bx + vt_t.cols]
        call gfx_copy_box
        jmp .rows
.all:   mov ah, [bx + vt_t.cols]        ; every row's span: all of it
        xor al, al
        lea di, [bx + vt_t.spans]
        mov cx, VT_ROWS
        rep stosw
.rows:  xor dh, dh                      ; DH = each row
        lea si, [bx + vt_t.spans]
.row:   lodsw                           ; AL = the first changed column, AH = the one after the last
        mov dl, al
        mov cl, ah
        sub cl, al
        jbe .next                       ; none
        xor ch, ch
        call vt_draw_span
.next:  inc dh
        cmp dh, [bx + vt_t.rows]
        jb .row
        call vt_spans_clear
        cmp bx, [vt_focus]
        jne .done
        call vt_cursor_show
.done:  call occ_end
        popa
.clean: ret

; vt_touch: note that a rectangle of a terminal's cells is to be drawn again (a damaged part of its window); vt_flush
; draws it. With rows scrolled and not yet moved on the screen, the damage would move with them: all is drawn.
;   in:  BX = the terminal, DL = the first column, DH = the first row, CL = the column after the last, CH = the row
;        after the last (each held to the terminal's size)
;   out: nothing
vt_touch:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        cmp byte [bx + vt_t.scroll], 0
        jne vt_touch_all
        push ax
        push cx
        push dx
        push di
        or byte [bx + vt_t.flags], VT_TOUCHED
        cmp cl, [bx + vt_t.cols]
        jbe .cols
        mov cl, [bx + vt_t.cols]
.cols:  cmp ch, [bx + vt_t.rows]
        jbe .row
        mov ch, [bx + vt_t.rows]
.row:   cmp dh, ch
        jae .out
        cmp dl, cl
        jae .out
        mov al, dh
        xor ah, ah
        shl ax, 1
        mov di, ax
        lea di, [bx + di + vt_t.spans]
        cmp dl, [di]
        jae .first
        mov [di], dl
.first: cmp cl, [di + 1]
        jbe .last
        mov [di + 1], cl
.last:  inc dh
        jmp .row
.out:   pop di
        pop dx
        pop cx
        pop ax
.done:  ret

; vt_draw_span: draw a run of a row's cells from the grid: they are copied out of the grids' segment into the
; server's own (gfx_cells), where the driver draws them in one call (gfx_draw_cells).
;   in:  BX = the terminal, DH = the row, DL = the first column, CX = how many cells (1 or more)
;   out: nothing
vt_draw_span:
        PROF_COUNT prof_tail + prof_tail_t.cells, cx
        push ax
        push cx
        push si
        push di
        call vt_cell_offset             ; DI = the first cell, in the grids' segment
        mov si, di
        mov di, gfx_cells
        mov ax, [bx + vt_t.grid_seg]
        push cx
        push ds
        mov ds, ax
        rep movsw                       ; DS:SI (the grid) to ES:DI (the server's data)
        pop ds
        pop cx
        call vt_plane_offset            ; DI = where the first cell is drawn
        mov si, gfx_cells
        call occ_draw_cells             ; (gfx_draw_cells, less what floating windows above cover)
        pop di
        pop si
        pop cx
        pop ax
        ret

; vt_rect: where a terminal's cells are on the screen, in pixels.
;   in:  BX = the terminal, DI = a rect_t to fill in
;   out: nothing
vt_rect:
        push ax
        push cx
        push dx
        mov ax, [bx + vt_t.origin]
        xor dx, dx
        mov cx, GFX_LINE_BYTES
        div cx                          ; AX = the first scan line, DX = the first byte in it
        mov [di + rect_t.y], ax
        shl dx, 3
        mov [di + rect_t.x], dx
        xor ah, ah
        mov al, [bx + vt_t.cols]
        shl ax, 3
        mov [di + rect_t.w], ax
        xor ah, ah
        mov al, [bx + vt_t.rows]
        shl ax, 4
        mov [di + rect_t.h], ax
        pop dx
        pop cx
        pop ax
        ret

; vt_plane_offset: where a cell starts in the planes: origin + row * 1280 + column.
;   in:  BX = the terminal, DH = the row, DL = the column
;   out: DI = the offset of the cell's top-left byte
vt_plane_offset:
        push ax
        push dx
        mov al, dh
        xor ah, ah
        mov di, GFX_ROW_BYTES
        mul di                          ; DX:AX = the row's first byte (DX = 0)
        pop dx
        push dx
        xor dh, dh
        add ax, dx
        add ax, [bx + vt_t.origin]
        mov di, ax
        pop dx
        pop ax
        ret
