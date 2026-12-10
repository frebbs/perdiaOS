; kernel/vt_draw.inc: the console's terminal on the screen: drawing its cells, scrolling it, and the cursor.
;
; Job: the screen half of the terminal (kernel/vt.inc keeps its grid). In graphics (drivers/vga_gfx.inc, mode 12h)
; every changed cell is drawn as a glyph, full screen: the screen is a RING of 51 text rows in video memory, and the
; terminal's top is the ring row its .top names (one text row is 16 scan lines of 80 bytes). Scrolling copies the
; grid up one row, moves .top on by one (the CRTC then shows the screen from one row lower: no pixels are copied), and
; paints the new bottom row.
;
; The terminal is drawn only while it is shown (VT_SHOWN: the console has the screen, not /dev/fb0's owner);
; vt_repaint draws all of it again from its grid.
;
; THE CURSOR is an underline XORed into the bottom two scan lines of its cell, in the colour that turns the cell's
; background into its foreground. It is taken off before anything is drawn and put back after. THE CURSOR BLINKS,
; as the VGA's text-mode cursor does: vt_blink_tick, a tick hook of the timer (kernel/drivers/pit.inc), XORs the
; underline in or out every VT_BLINK_TICKS jiffies, two blinks a second. The timer may interrupt anything, so it touches the screen only while vt_cursor_live is 1:
; vt_cursor_hide clears it before the terminal draws (the VGA's registers are then in use, and a cell is being changed
; under the cursor) and vt_cursor_show sets it again once the cursor is back, so no XOR is ever left behind in a
; redrawn cell. Decided 2026-12-07: the cursor is shown solid for a whole half-period after anything is printed or
; the cursor moves, as on a text screen, so it never vanishes while someone types; the pixel tests
; (tests/boot_test.py --pixels) wait for a moment when it is shown, and --blink watches it go and come back.
; A switch of screens (kernel/fs/fb.inc) uses the VGA's registers: around it, vt_freeze takes the cursor off and keeps
; it off (even through vt_putc calls in between) until the matching vt_thaw.
;
; In text mode (-DPERDIA_TEXT_CONSOLE) the VGA draws the grid itself and its CRTC draws the cursor: the routines
; here then only move that cursor.

VT_BLINK_TICKS      equ HZ / 4          ; the cursor shows or hides every quarter second: two blinks a second

        section .bss
vt_cursor_at        resw 1              ; graphics: where the underline goes (its cell's first byte in the planes)
vt_cursor_colour    resb 1              ; graphics: the colour it is XORed with
vt_cursor_drawn     resb 1              ; graphics: 1 while the underline is in the pixels
vt_cursor_live      resb 1              ; graphics: 1 while the timer may blink it (0 while anything draws)
vt_blink_ticks      resb 1              ; graphics: ticks left until the next blink
vt_frozen           resb 1              ; vt_freeze calls not yet matched by vt_thaw

        section .text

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
; registers (a switch of screens). Calls may nest.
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

%ifndef PERDIA_TEXT_CONSOLE
; vt_cursor_hide: take the cursor off the screen, so a cell under it can be drawn, and stop the blinking until
; vt_cursor_show.
;   in:  nothing
;   out: nothing
vt_cursor_hide:
        mov byte [vt_cursor_live], 0    ; first: from here on the timer leaves the screen alone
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

; vt_cursor_show: draw tty1's cursor where its col and row say, solid for a half-period, then blinking; nothing while
; a vt_freeze holds, or while tty1 is not shown.
;   in:  nothing
;   out: nothing
vt_cursor_show:
        cmp byte [vt_frozen], 0
        jne .none
        push bx
        mov bx, vt_tty1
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
        xor al, ah
        and al, ALL_PLANES              ; background XOR this = foreground
        jnz .colour
        mov al, ALL_PLANES              ; the same colour on itself: show it anyway
.colour:
        call vt_plane_offset
        push bx
        mov bl, al
        call gfx_xor_underline
        pop bx
        mov [vt_cursor_at], di
        mov [vt_cursor_colour], al
        mov byte [vt_cursor_drawn], 1
        mov byte [vt_blink_ticks], VT_BLINK_TICKS
        mov byte [vt_cursor_live], 1    ; last: the timer may blink it now
        pop es
        pop di
        pop dx
        pop cx
        pop ax
.done:  pop bx
.none:  ret

; vt_blink_tick: the timer's tick hook (kernel/drivers/pit.inc): every VT_BLINK_TICKS ticks, XOR the cursor's
; underline in or out, unless something is drawing (vt_cursor_live is 0). Runs in IRQ 0's handler with interrupts
; off and DS anything; the VGA is in its resting state whenever vt_cursor_live is 1.
;   in:  nothing
;   out: nothing; every register kept
vt_blink_tick:
        cmp byte [vt_cursor_live], 0
        je .done
        dec byte [vt_blink_ticks]
        jnz .done
        mov byte [vt_blink_ticks], VT_BLINK_TICKS
        push bx
        push di
        mov bl, [vt_cursor_colour]
        mov di, [vt_cursor_at]
        call gfx_xor_underline          ; (it reaches the planes through ES, which it sets and puts back)
        xor byte [vt_cursor_drawn], 1
        pop di
        pop bx
.done:  ret

; vt_draw_cell: draw one cell of a terminal's grid on the screen (when the terminal is shown).
;   in:  BX = the terminal, DH = the row, DL = the column
;   out: nothing
vt_draw_cell:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        push ax
        push di
        push es
        call vt_cell_offset
        mov es, [bx + vt_t.grid_seg]
        mov ax, [es:di]                 ; AL = the character, AH = its attribute
        call vt_plane_offset
        push bx
        mov bl, ah
        call gfx_draw_glyph
        pop bx
        pop es
        pop di
        pop ax
.done:  ret

; vt_repaint: draw a shown terminal again, every cell, from its grid, from the ring's row 0.
;   in:  BX = the terminal
;   out: nothing
vt_repaint:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        push ax
        push dx
        call vt_cursor_hide
        xor ax, ax
        mov [bx + vt_t.top], ax
        call gfx_show
        xor dx, dx                      ; DH = the row, DL = the column
.cell:  call vt_draw_cell
        inc dl
        cmp dl, [bx + vt_t.cols]
        jb .cell
        xor dl, dl
        inc dh
        cmp dh, [bx + vt_t.rows]
        jb .cell
        call vt_cursor_show
        pop dx
        pop ax
.done:  ret

; vt_scroll_screen: show a terminal's scroll on the screen: its rows up one, a blank last row (see the file's header).
;   in:  BX = the terminal (its grid already scrolled)
;   out: nothing
vt_scroll_screen:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        push ax
        push cx
        push dx
        push di
        mov ax, [bx + vt_t.top]
        inc ax
        cmp ax, GFX_RING_ROWS
        jb .top
        xor ax, ax                      ; round the ring
.top:   mov [bx + vt_t.top], ax
        call gfx_show
        mov dh, [bx + vt_t.rows]        ; the new last row, column 0
        dec dh
        xor dl, dl
        call vt_plane_offset
        mov cx, GFX_ROW_BYTES
        call vt_background
        push bx
        mov bl, al
        call gfx_fill                   ; it last showed the row from 51 rows back: paint it over
        pop bx
        pop di
        pop dx
        pop cx
        pop ax
.done:  ret

; vt_blank_screen: paint a shown terminal's screen in its background colour, the ring shown from its row 0 again.
;   in:  BX = the terminal
;   out: nothing
vt_blank_screen:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        push ax
        push cx
        push dx
        push di
        xor ax, ax
        mov [bx + vt_t.top], ax
        call gfx_show
        xor di, di
        mov cx, VT_ROWS * GFX_ROW_BYTES
        call vt_background
        push bx
        mov bl, al
        call gfx_fill
        pop bx
        pop di
        pop dx
        pop cx
        pop ax
.done:  ret

; vt_plane_offset: where a cell starts in the planes: its row's place in the ring (top + row, round the ring) times
; 1280, plus its column.
;   in:  BX = the terminal, DH = the row, DL = the column
;   out: DI = the offset of the cell's top-left byte
vt_plane_offset:
        push ax
        push dx
        mov al, dh
        xor ah, ah
        add ax, [bx + vt_t.top]
        cmp ax, GFX_RING_ROWS
        jb .times
        sub ax, GFX_RING_ROWS
.times: mov di, GFX_ROW_BYTES
        mul di                          ; DX:AX = the row's first byte (DX = 0)
        pop dx
        push dx
        xor dh, dh
        add ax, dx
        mov di, ax
        pop dx
        pop ax
        ret

; vt_background: the background colour of a terminal's current attribute.
;   in:  BX = the terminal
;   out: AL = the colour (0-15)
vt_background:
        push cx
        mov al, [bx + vt_t.attr]
        mov cl, ATTR_BG_SHIFT
        shr al, cl
        pop cx
        ret
%else
; vt_cursor_hide: nothing to do in text mode: the CRTC draws the cursor.
;   in:  nothing
;   out: nothing
vt_cursor_hide:
        ret

; vt_cursor_show: move the CRTC's cursor to tty1's cursor.
;   in:  nothing
;   out: nothing
vt_cursor_show:
        push dx
        mov dx, [vt_tty1 + vt_t.col]
        call text_set_cursor
        pop dx
        ret

; vt_draw_cell: nothing to draw in text mode: the grid is the screen.
;   in:  BX = the terminal, DH = the row, DL = the column
;   out: nothing
vt_draw_cell:
        ret

; vt_repaint: nothing to draw in text mode.
;   in:  BX = the terminal
;   out: nothing
vt_repaint:
        ret

; vt_scroll_screen: nothing to draw in text mode: scrolling the grid scrolled the screen.
;   in:  BX = the terminal
;   out: nothing
vt_scroll_screen:
        ret

; vt_blank_screen: nothing to draw in text mode.
;   in:  BX = the terminal
;   out: nothing
vt_blank_screen:
        ret
%endif
