; user/wm/occlude.inc: drawing under floating windows: what a window above hides is not drawn.
;
; Job: let every window draw as if it were alone, while FLOATING WINDOWS (user/wm/float.inc) lie over it. The window
; server keeps no window's pixels, so nothing may ever be drawn over a window that is above: a tile that scrolls
; under a floating calculator must update only the part of itself in sight. Whoever draws a window's part of the
; screen brackets the drawing with
;       occ_begin   AL = the window being drawn (WM_NONE: the wallpaper, under every window)
;       occ_end
; and between the two the drawing library leaves out the rectangles of the floating windows above that window (the
; OCCLUDERS: occ_list, from the lowest to the topmost, as the windows' order has them):
;   - a filled rectangle (draw_fill, so also lines, ellipses, frames, corners, the wallpaper) is cut into the pieces
;     round each occluder it touches (occ_fill: at most four pieces an occluder, each cut again by the next);
;   - a run of character cells (occ_draw_cells) is drawn whole where no occluder touches it; a cell wholly under one
;     is left out, and a cell cut by an occluder's top or bottom edge is drawn as a bitmap a scan line at a time.
;     A floating window's left and right edges are always on whole bytes (float_fit), so no cell or bitmap byte is
;     ever cut from the side;
;   - a bitmap (occ_draw_bitmap) is drawn row by row, each row's bytes in sight as runs.
; With no floating window on the screen occ_count is 0 and each of these is the plain routine, at the cost of one
; comparison. The pairs may nest when the inner one is for the same window (a terminal's flush inside its window's
; painting): only the outermost builds and ends the list.
;
; WHAT ELSE THE BRACKET DOES. Everything drawn between the two is noted as one rectangle (occ_dirty), and occ_end
; uses it twice: a floating window's SHADOW (user/wm/shadow.inc) that the drawing went through is laid again over
; what was drawn, and the SAVE-UNDER copy of what the topmost floating window covers (user/wm/saveunder.inc) is
; dropped when something was drawn inside its rectangle, since the copy is then no longer what is under it.
; A terminal's scroll copies pixels (user/wm/vt_draw.inc): occ_touches says when a floating window or its shadow
; lies over the terminal, and the terminal is then drawn again instead. occ_cursor says whether the terminal's
; cursor is in sight.

OCC_MAX             equ WM_MAX_WINDOWS  ; occluders at most: every window floating
OCC_SEEN            equ 0               ; occ_cell_state: the cell is in sight,
OCC_HIDDEN          equ 1               ;   wholly under a floating window,
OCC_PARTLY          equ 2               ;   or cut by one's top or bottom edge
OCC_NO_RUN          equ 0xFFFF          ; occ_draw_bitmap: no run of bytes in sight is open

; A rectangle as its edges: x0 <= x < x1, y0 <= y < y1.
struc occ_t
    .x0         resw 1
    .y0         resw 1
    .x1         resw 1
    .y1         resw 1
endstruc

        section .bss
        alignb 2
occ_list            resb OCC_MAX * occ_t_size   ; the occluders, the lowest first
occ_from            resw 1              ; the first of them that counts (a shadow is cut by those above its window)
occ_end_at          resw 1              ; the list's end
occ_dirty           resb occ_t_size     ; everything drawn since occ_begin, as one rectangle (x0 > x1: nothing)
occ_cell_x          resw 1              ; occ_draw_cells: the cell being looked at, in pixels
occ_cell_y          resw 1
occ_run_cells       resw 1              ; and the run of cells in sight gathered: where its cells are,
occ_run_at          resw 1              ;   where it is drawn,
occ_run_count       resw 1              ;   and how many
occ_bm_x            resw 1              ; occ_draw_bitmap: the row's first pixel,
occ_bm_y            resw 1              ;   its scan line,
occ_bm_bytes        resw 1              ;   a row's bytes,
occ_bm_rows         resw 1              ;   and the rows left
occ_wins            resb OCC_MAX        ; each occluder's window
occ_count           resb 1              ; the occluders (0: nothing is hidden; every routine's fast path)
occ_depth           resb 1              ; occ_begin calls not yet ended
occ_quiet           resb 1              ; 1 while shadows are laid again: that drawing is not noted
occ_colour          resb 1              ; occ_fill: the colour of the pieces

        section .text

; occ_begin: from here to occ_end, drawing leaves out the floating windows above a window (the file's header).
;   in:  AL = the window that is drawn, or WM_NONE for what lies under every window
;   out: nothing
occ_begin:
        inc byte [occ_depth]
        cmp byte [occ_depth], 1
        jne .done                       ; (nested: the outer one's list stands)
        mov byte [occ_count], 0
        cmp byte [wm_z_count], 0
        je .done                        ; no floating window: nothing hides anything
        pusha
        mov word [occ_dirty + occ_t.x0], 0x7FFF
        mov word [occ_dirty + occ_t.y0], 0x7FFF
        mov word [occ_dirty + occ_t.x1], 0x8000
        mov word [occ_dirty + occ_t.y1], 0x8000
        mov ah, al                      ; AH = the window drawn
        mov cl, [wm_z_count]
        xor ch, ch                      ; CX = the floating windows
        xor bx, bx
        xor dx, dx                      ; DX = the first place in the order above it: 0 unless it floats itself
.find:  cmp bx, cx
        jae .above
        cmp [wm_z + bx], ah
        jne .other
        lea dx, [bx + 1]
.other: inc bx
        jmp .find
.above: mov bx, dx
        mov di, occ_list
.add:   cmp bx, cx
        jae .built
        mov al, [wm_z + bx]
        call wm_visible
        jc .skip
        call wm_win                     ; SI = its record
        push bx
        mov bl, [occ_count]
        xor bh, bh
        mov [occ_wins + bx], al
        inc byte [occ_count]
        pop bx
        mov ax, [si + wm_win_t.rect + rect_t.x]
        mov [di + occ_t.x0], ax
        add ax, [si + wm_win_t.rect + rect_t.w]
        mov [di + occ_t.x1], ax
        mov ax, [si + wm_win_t.rect + rect_t.y]
        mov [di + occ_t.y0], ax
        add ax, [si + wm_win_t.rect + rect_t.h]
        mov [di + occ_t.y1], ax
        add di, occ_t_size
.skip:  inc bx
        jmp .add
.built: mov [occ_end_at], di
        mov word [occ_from], occ_list
        call su_watching                ; (user/wm/saveunder.inc: is its copy's owner one of them?)
        popa
.done:  ret

; occ_begin_vt: occ_begin for the window a terminal is drawn in.
;   in:  BX = the terminal (a vt_t)
;   out: nothing
occ_begin_vt:
        push ax
        push si
        xor al, al
.find:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        cmp [si + wm_win_t.vt], bx
        je .found
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
        mov al, WM_NONE                 ; (a terminal with no window is not drawn: under everything will do)
.found: call occ_begin
        pop si
        pop ax
        ret

; occ_end: the end of the drawing occ_begin opened: the shadows it went through are laid again, and drawing is
; whole again.
;   in:  nothing
;   out: nothing
occ_end:
        dec byte [occ_depth]
        jnz .done
        cmp byte [occ_count], 0
        je .done
        call shadow_again               ; (user/wm/shadow.inc: over occ_dirty)
        mov byte [occ_count], 0
.done:  ret

; occ_note: note a rectangle as drawn in (the file's header, WHAT ELSE THE BRACKET DOES).
;   in:  AX = x0, BX = y0, CX = x1, DX = y1 (as it is drawn: clipped, before the occluders are cut out)
;   out: nothing
occ_note:
        cmp byte [occ_quiet], 0
        jne .done
        cmp ax, [occ_dirty + occ_t.x0]
        jge .left
        mov [occ_dirty + occ_t.x0], ax
.left:  cmp bx, [occ_dirty + occ_t.y0]
        jge .top
        mov [occ_dirty + occ_t.y0], bx
.top:   cmp cx, [occ_dirty + occ_t.x1]
        jle .right
        mov [occ_dirty + occ_t.x1], cx
.right: cmp dx, [occ_dirty + occ_t.y1]
        jle .bottom
        mov [occ_dirty + occ_t.y1], dx
.bottom:
        call su_note                    ; (user/wm/saveunder.inc)
.done:  ret

; occ_fill: draw_fill's work while floating windows are above: the clipped rectangle less the occluders, a piece
; at a time.
;   in:  AL = the colour (as draw_fill's), draw_x0, draw_x1, draw_y0, draw_y1 = the rectangle (clipped, not empty)
;   out: nothing; draw_x0 ... draw_y1 changed
occ_fill:
        pusha
        mov [occ_colour], al
        mov ax, [draw_x0]
        mov bx, [draw_y0]
        mov cx, [draw_x1]
        mov dx, [draw_y1]
        call occ_note
        mov si, [occ_from]
        call occ_split
        popa
        ret

; occ_split: fill a rectangle less the occluders from one on: where the occluder touches it, the strip above, the
; strip below and the parts left and right of it are each cut by the occluders after it; a rectangle no occluder
; touches is filled.
;   in:  AX = x0, BX = y0, CX = x1, DX = y1, SI = the first occluder to cut it by, occ_colour
;   out: nothing; AX, BX, CX, DX, SI, DI changed
occ_split:
.next:  cmp si, [occ_end_at]
        jae .draw
        cmp ax, [si + occ_t.x1]
        jge .miss
        cmp cx, [si + occ_t.x0]
        jle .miss
        cmp bx, [si + occ_t.y1]
        jge .miss
        cmp dx, [si + occ_t.y0]
        jle .miss
        push dx                         ; the strip above the occluder
        mov dx, [si + occ_t.y0]
        cmp bx, dx
        jge .no_top
        call .rest
        mov bx, dx
.no_top:
        pop dx
        push bx                         ; the strip below it
        mov bx, [si + occ_t.y1]
        cmp bx, dx
        jge .no_bottom
        call .rest
        mov dx, bx
.no_bottom:
        pop bx
        push cx                         ; on its own lines, the part left of it
        mov cx, [si + occ_t.x0]
        cmp ax, cx
        jge .no_left
        call .rest
.no_left:
        pop cx
        mov ax, [si + occ_t.x1]         ; and the part right of it
        cmp ax, cx
        jge .none
        call .rest
.none:  ret
.miss:  add si, occ_t_size
        jmp .next
.rest:                                  ; the rectangle in AX-DX, cut by the occluders after SI's; all kept
        push ax
        push bx
        push cx
        push dx
        push si
        add si, occ_t_size
        call occ_split
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.draw:  mov [draw_x0], ax
        mov [draw_y0], bx
        mov [draw_x1], cx
        mov [draw_y1], dx
        mov al, [occ_colour]
        jmp draw_fill_part

; occ_draw_cells: gfx_draw_cells for a window that may lie under floating windows (the file's header).
;   in:  SI = the cells (two bytes each), CX = how many (1 or more), DI = the offset in the planes of the first
;        cell's top-left byte
;   out: nothing
occ_draw_cells:
        cmp byte [occ_count], 0
        jne .under
        jmp gfx_draw_cells
.under: pusha
        mov bp, cx                      ; BP = the cells left
        mov ax, di
        xor dx, dx
        mov bx, GFX_LINE_BYTES
        div bx                          ; AX = the cells' first scan line, DX = the first one's byte in it
        shl dx, DRAW_BYTE_SHIFT
        mov [occ_cell_x], dx
        mov [occ_cell_y], ax
        mov bx, ax
        mov ax, dx
        mov cx, bp
        shl cx, DRAW_BYTE_SHIFT
        add cx, ax
        mov dx, bx
        add dx, GFX_GLYPH_LINES
        call occ_note
        mov word [occ_run_count], 0
.cell:  call occ_cell_state             ; AL
        test al, al
        jnz .cut
        cmp word [occ_run_count], 0
        jne .more
        mov [occ_run_cells], si         ; in sight: it starts, or lengthens, a run drawn in one call
        mov [occ_run_at], di
.more:  inc word [occ_run_count]
        jmp .next
.cut:   call .flush
        cmp al, OCC_HIDDEN
        je .next
        push si                         ; cut by an edge: its glyph as a bitmap, the rows in sight only
        push di
        mov bh, [si + 1]
        mov al, [si]
        xor ah, ah
        shl ax, 4
        add ax, gfx_font
        mov si, ax
        mov cx, 1
        mov dx, GFX_GLYPH_LINES
        call occ_draw_bitmap
        pop di
        pop si
.next:  add si, 2
        inc di
        add word [occ_cell_x], GFX_GLYPH_WIDTH
        dec bp
        jnz .cell
        call .flush
        popa
        ret
.flush:                                 ; draw the run gathered, if any
        cmp word [occ_run_count], 0
        je .flushed
        push cx
        push si
        push di
        mov si, [occ_run_cells]
        mov di, [occ_run_at]
        mov cx, [occ_run_count]
        call gfx_draw_cells
        pop di
        pop si
        pop cx
        mov word [occ_run_count], 0
.flushed:
        ret

; occ_cell_state: is a character cell in sight? Its left and right edges are never cut (a floating window's sides
; are on whole bytes), so only its 16 scan lines are compared.
;   in:  occ_cell_x, occ_cell_y = the cell's top-left pixel
;   out: AL = OCC_SEEN, OCC_HIDDEN or OCC_PARTLY
occ_cell_state:
        push bx
        push cx
        push dx
        push si
        mov bx, [occ_cell_x]
        mov dx, [occ_cell_y]
        mov cx, dx
        add cx, GFX_GLYPH_LINES         ; CX = the scan line after its last
        xor al, al
        mov si, [occ_from]
.next:  cmp si, [occ_end_at]
        jae .done
        cmp bx, [si + occ_t.x0]
        jl .miss
        cmp bx, [si + occ_t.x1]
        jge .miss
        cmp cx, [si + occ_t.y0]
        jle .miss
        cmp dx, [si + occ_t.y1]
        jge .miss
        mov al, OCC_PARTLY
        cmp dx, [si + occ_t.y0]
        jl .miss
        cmp cx, [si + occ_t.y1]
        jg .miss
        mov al, OCC_HIDDEN              ; one occluder covers all of it
        jmp .done
.miss:  add si, occ_t_size
        jmp .next
.done:  pop si
        pop dx
        pop cx
        pop bx
        ret

; occ_draw_bitmap: gfx_draw_bitmap for a window that may lie under floating windows: row by row, the bytes in
; sight as runs.
;   in:  SI = the rows (CX bytes each), DI = the offset in the planes of the top-left byte, CX = a row's bytes,
;        DX = the rows, BH = the attribute (as gfx_draw_bitmap's)
;   out: nothing
occ_draw_bitmap:
        cmp byte [occ_count], 0
        jne .under
        jmp gfx_draw_bitmap
.under: pusha
        mov [occ_bm_bytes], cx
        mov [occ_bm_rows], dx
        mov ax, di
        xor dx, dx
        mov bp, GFX_LINE_BYTES
        div bp                          ; AX = the first row's scan line, DX = its first byte
        shl dx, DRAW_BYTE_SHIFT
        mov [occ_bm_x], dx
        mov [occ_bm_y], ax
        push bx
        mov bx, ax
        mov ax, dx
        shl cx, DRAW_BYTE_SHIFT
        add cx, ax
        mov dx, bx
        add dx, [occ_bm_rows]
        call occ_note
        pop bx
.row:   xor cx, cx                      ; CX = each byte of the row
        mov bp, OCC_NO_RUN              ; BP = where the run of bytes in sight started
.byte:  cmp cx, [occ_bm_bytes]
        jae .ends
        mov ax, cx
        shl ax, DRAW_BYTE_SHIFT
        add ax, [occ_bm_x]
        mov dx, [occ_bm_y]
        call occ_point
        jc .hidden
        cmp bp, OCC_NO_RUN
        jne .step
        mov bp, cx
        jmp .step
.hidden:
        call .run
.step:  inc cx
        jmp .byte
.ends:  call .run
        add si, [occ_bm_bytes]
        add di, GFX_LINE_BYTES
        inc word [occ_bm_y]
        dec word [occ_bm_rows]
        jnz .row
        popa
        ret
.run:                                   ; draw the row's bytes BP to CX - 1, when a run is open
        cmp bp, OCC_NO_RUN
        je .no_run
        push cx
        push dx
        push si
        push di
        sub cx, bp
        add si, bp
        add di, bp
        mov dx, 1
        call gfx_draw_bitmap
        pop di
        pop si
        pop dx
        pop cx
        mov bp, OCC_NO_RUN
.no_run:
        ret

; occ_point: is a pixel under an occluder?
;   in:  AX = x, DX = y
;   out: CF set when it is hidden; CF clear when it is in sight
occ_point:
        push si
        mov si, [occ_from]
.next:  cmp si, [occ_end_at]
        jae .seen
        cmp ax, [si + occ_t.x0]
        jl .miss
        cmp ax, [si + occ_t.x1]
        jge .miss
        cmp dx, [si + occ_t.y0]
        jl .miss
        cmp dx, [si + occ_t.y1]
        jge .miss
        pop si
        stc
        ret
.miss:  add si, occ_t_size
        jmp .next
.seen:  pop si
        clc
        ret

; occ_touches: does an occluder, or the shadow under it, lie over a rectangle? (A terminal must not scroll by
; copying its pixels then: the floating window's would move with them.)
;   in:  SI = a rect_t; between occ_begin and occ_end
;   out: CF set when one does; CF clear when none does
occ_touches:
        cmp byte [occ_count], 0
        je .none
        push ax
        push bx
        push cx
        push dx
        push di
        push bp
        mov ax, [si + rect_t.x]
        mov cx, ax
        add cx, [si + rect_t.w]
        mov bx, [si + rect_t.y]
        mov dx, bx
        add dx, [si + rect_t.h]
        mov di, [occ_from]
.next:  cmp di, [occ_end_at]
        jae .clear
        cmp cx, [di + occ_t.x0]
        jle .miss
        cmp dx, [di + occ_t.y0]
        jle .miss
        mov bp, [di + occ_t.x1]
        add bp, [wm_shadow_now]
        cmp ax, bp
        jge .miss
        mov bp, [di + occ_t.y1]
        add bp, [wm_shadow_now]
        cmp bx, bp
        jge .miss
        stc
        jmp .done
.miss:  add di, occ_t_size
        jmp .next
.clear: clc
.done:  pop bp
        pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.none:  clc
        ret

; occ_cursor: is a terminal's cursor cell under a floating window? (The cursor is XORed into the pixels: it must
; not be drawn into another window's.)
;   in:  BX = the terminal, DI = the offset in the planes of the cursor's cell
;   out: CF set when the cell, or a part of it, is covered; CF clear when it is in sight
occ_cursor:
        push ax
        push cx
        push dx
        call occ_begin_vt
        xor al, al
        cmp byte [occ_count], 0
        je .known
        mov ax, di
        xor dx, dx
        mov cx, GFX_LINE_BYTES
        div cx
        shl dx, DRAW_BYTE_SHIFT
        mov [occ_cell_x], dx
        mov [occ_cell_y], ax
        call occ_cell_state
.known: call occ_end
        cmp al, OCC_SEEN
        pop dx
        pop cx
        pop ax
        je .seen
        stc
        ret
.seen:  clc
        ret
