; user/wm/desk_look.inc: the desktop session's windows: their title bars and dots, and what the pointer does to them.
;
; Job: the look and the handling decided for the desktop session (PLAN.md, "the desktop's look is dark and modern";
; docs/GUI.md, "The desktop session"). Every window there floats; each is ONE PIECE in perdia night: a flat dark
; surface (colour 0), a thin border (DESK_BORDER, the line colour 8; the focused window's in the accent, 14: the
; configuration's col.inactive_border and col.active_border), rounded corners showing the wallpaper, the soft shadow,
; and a TITLE BAR of the same surface (WM_TITLE_H scan lines) with the title at its left (bright text when focused,
; grey when not) and three small DOTS at its right: minimise (amber, 11), maximise (green, 10), close (rose, 9). The
; pointer over a dot shows its glyph in it (a bar, a square, a cross: desk_hover).
;
; THE POINTER (desk_pressed, called by ptr_pressed in this session): a click focuses and raises a window; the left
; button on its title bar drags it (its outline, as every drag: user/wm/pointer.inc), twice within DESK_DOUBLE jiffies
; maximises it or restores it; on a dot minimises, maximises or restores, or closes it (as killactive); within
; DESK_GRIP pixels of an edge (DESK_CORNER along a corner: two edges) drags that edge, or that corner, to resize it
; (desk_drag_rect). Alt and a button still move and resize (the "bindm" binds). A press outside an open POPUP only
; dismisses it (WIN_EV_DISMISS), as a menu closes. The pointer keeps its arrow's shape: a second shape for the edges
; would cost a second save-under of the arrow's box for little.

DESK_TITLE_DOT_R    equ 5               ; a dot's radius
DESK_DOT_STEP       equ 16              ; from one dot's centre to the next
DESK_DOT_BACK       equ 12              ; the close dot's centre: so far left of the window's right edge
DESK_DOT_Y          equ WM_TITLE_H / 2  ; the dots' centre: down the title bar
DESK_DOT_HIT        equ 6               ; a press this near a dot's centre (across) is the dot's
DESK_DOTS_ROOM      equ 56              ; the title bar's right part kept for the dots
DESK_GLYPH          equ 2               ; a glyph's half size
DESK_GRIP           equ 4               ; pixels inside a window's edge that resize it
DESK_CORNER         equ 12              ; pixels along an edge from a corner that resize by the corner
DESK_DOUBLE         equ 40              ; jiffies between two clicks of a double click
DESK_EDGE_LEFT      equ 0x01            ; desk_edges: the edges a drag moves
DESK_EDGE_RIGHT     equ 0x02
DESK_EDGE_TOP       equ 0x04
DESK_EDGE_BOTTOM    equ 0x08
DESK_TITLE_FOCUSED  equ 15              ; the title's colour: bright when focused,
DESK_TITLE_OTHER    equ 7               ;   grey when not
DESK_DOT_MIN        equ 11              ; the dots' colours: amber,
DESK_DOT_MAX        equ 10              ;   green,
DESK_DOT_CLOSE      equ 9               ;   rose

        section .rodata
; The dots, from the right: their hit part, their colour.
desk_dots           db WM_HIT_CLOSE, DESK_DOT_CLOSE, WM_HIT_MAX, DESK_DOT_MAX, WM_HIT_MIN, DESK_DOT_MIN
desk_dots_end:

        section .data
desk_hover_win      db WM_NONE          ; the window whose dot the pointer is over,
desk_click_win      db WM_NONE          ; the window of the last click on a title bar

        section .bss
desk_hover_part     resb 1              ;   and which dot
desk_edges          resb 1              ; wm_hit's edges for the pixel it looked at
desk_drag_edges     resb 1              ; the edges a resizing drag moves
        alignb 2
desk_click_at       resw 1              ; the jiffy of the last click on a title bar
desk_shape          resw 4              ; a dot or a glyph's line: four words for draw_ellipse, draw_segment
desk_box            resb rect_t_size    ; a glyph's square

        section .text

; desk_title_paint: draw a window's title bar in the session's look (the file's header): float_title_paint's work
; in this session, when the clip rectangle touches it.
;   in:  AL = the window; between occ_begin for it and occ_end
;   out: nothing
desk_title_paint:
        pusha
        call wm_title_of                ; DX
        test dx, dx
        jz .done
        call wm_win
        call wm_border_of
        xor ch, ch                      ; CX = the border
        mov bx, [si + wm_win_t.rect + rect_t.x]
        mov di, bx                      ; DI = the window's left edge
        add bx, cx
        mov [decor_strip + rect_t.x], bx
        mov bx, [si + wm_win_t.rect + rect_t.y]
        add bx, cx
        mov [decor_strip + rect_t.y], bx
        mov bx, [si + wm_win_t.rect + rect_t.w]
        mov bp, bx                      ; BP = its width
        sub bx, cx
        sub bx, cx
        mov [decor_strip + rect_t.w], bx
        mov [decor_strip + rect_t.h], dx
        push si
        mov si, decor_strip
        call draw_clipped
        pop si
        jc .done                        ; none of it is to be drawn
        push si
        push di
        mov si, draw_clip
        mov di, decor_clip
        mov cx, rect_t_size / 2
        rep movsw
        mov si, decor_strip
        call draw_set_clip              ; all of it: its text is drawn in whole cells
        push ax
        mov al, WM_WINDOW_BG
        call draw_fill                  ; the surface, as the window's
        pop ax
        pop di
        pop si
        mov bl, [wm_ws]
        xor bh, bh
        mov dl, DESK_TITLE_OTHER | (WM_WINDOW_BG << ATTR_BG_SHIFT)
        cmp [wm_ws_focus + bx], al
        jne .text
        mov dl, DESK_TITLE_FOCUSED | (WM_WINDOW_BG << ATTR_BG_SHIFT)
.text:  push di
        mov di, decor_text
        call wm_title_for
        pop di
        mov bx, bp
        sub bx, GFX_GLYPH_WIDTH + DESK_DOTS_ROOM
        jle .dots
        shr bx, DRAW_BYTE_SHIFT         ; BX = the cells the title may have
        cmp bx, WM_BAR_TITLE_MAX
        jbe .cut
        mov bx, WM_BAR_TITLE_MAX
.cut:   mov byte [decor_text + bx], 0
        push ax
        mov ax, di
        add ax, GFX_GLYPH_WIDTH         ; the first whole cell inside the border
        mov bx, [decor_strip + rect_t.y]
        add bx, WM_TITLE_TEXT_Y
        push si
        mov si, decor_text
        call draw_text
        pop si
        pop ax
.dots:  mov bx, desk_dots
        mov cx, di
        add cx, bp
        sub cx, DESK_DOT_BACK           ; CX = the close dot's centre
.dot:   mov dx, [si + wm_win_t.rect + rect_t.y]
        add dx, DESK_BORDER + DESK_DOT_Y
        mov [desk_shape], cx
        mov [desk_shape + 2], dx
        mov word [desk_shape + 4], DESK_TITLE_DOT_R
        mov word [desk_shape + 6], DESK_TITLE_DOT_R
        push ax
        push si
        mov si, desk_shape
        mov al, [bx + 1]
        mov ah, 1
        call draw_ellipse               ; the dot, filled
        pop si
        pop ax
        cmp al, [desk_hover_win]
        jne .next
        mov ah, [bx]
        cmp ah, [desk_hover_part]
        jne .next
        call desk_glyph                 ; the pointer is over it: its glyph
.next:  sub cx, DESK_DOT_STEP
        add bx, 2
        cmp bx, desk_dots_end
        jb .dot
        mov si, decor_clip
        call draw_set_clip
.done:  popa
        ret

; desk_glyph: a dot's glyph, in the surface's colour: a bar (minimise), a square (maximise), a cross (close).
;   in:  AH = the dot (WM_HIT_MIN, WM_HIT_MAX, WM_HIT_CLOSE), CX, DX = its centre
;   out: nothing
desk_glyph:
        pusha
        mov si, desk_shape
        mov al, WM_WINDOW_BG
        mov bx, cx
        sub bx, DESK_GLYPH
        mov [si], bx                    ; x0 = the left,
        add bx, 2 * DESK_GLYPH
        mov [si + 4], bx                ; x1 = the right
        cmp ah, WM_HIT_MIN
        jne .max
        mov [si + 2], dx
        mov [si + 6], dx
        call draw_segment               ; a bar across the middle
        jmp .done
.max:   cmp ah, WM_HIT_MAX
        jne .close
        mov bx, [si]
        mov [desk_box + rect_t.x], bx
        mov bx, dx
        sub bx, DESK_GLYPH
        mov [desk_box + rect_t.y], bx
        mov word [desk_box + rect_t.w], 2 * DESK_GLYPH + 1
        mov word [desk_box + rect_t.h], 2 * DESK_GLYPH + 1
        mov si, desk_box
        mov cl, 1
        call draw_frame                 ; a square
        jmp .done
.close: mov bx, dx
        sub bx, DESK_GLYPH
        mov [si + 2], bx
        add bx, 2 * DESK_GLYPH
        mov [si + 6], bx
        call draw_segment               ; the cross's two strokes
        mov [si + 2], bx
        sub bx, 2 * DESK_GLYPH
        mov [si + 6], bx
        call draw_segment
.done:  popa
        ret

; desk_part: which part of a window a pixel is, in this session (wm_hit's answer): a dot, the title bar, an edge
; (desk_edges says which), the inside. The desk's own windows and a fullscreen one are all inside.
;   in:  AL = the window (the pixel is in it), SI = its wm_win_t, DX = x, BX = y
;   out: AH = WM_HIT_INSIDE, WM_HIT_TITLE, WM_HIT_MIN, WM_HIT_MAX, WM_HIT_CLOSE or WM_HIT_BORDER
desk_part:
        push bx
        push cx
        push dx
        push di
        mov byte [desk_edges], 0
        mov ah, WM_HIT_INSIDE
        test byte [si + wm_win_t.flags], WM_WIN_KIND
        jnz .done
        call wm_border_of
        test cl, cl
        jz .done                        ; (fullscreen)
        sub dx, [si + wm_win_t.rect + rect_t.x]     ; DX = x in the window
        sub bx, [si + wm_win_t.rect + rect_t.y]     ; BX = y in it
        mov cx, DESK_GRIP
        call .edges                     ; the edges within the grip,
        test byte [desk_edges], DESK_EDGE_LEFT | DESK_EDGE_RIGHT
        jz .side
        mov cx, DESK_CORNER             ; and along a corner, the other edge too
        call .rows
.side:  test byte [desk_edges], DESK_EDGE_TOP | DESK_EDGE_BOTTOM
        jz .edged
        mov cx, DESK_CORNER
        call .columns
.edged: cmp byte [desk_edges], 0
        je .title
        mov ah, WM_HIT_BORDER
        jmp .done
.title: push dx
        call wm_title_of                ; DX = the title bar's height
        mov cx, dx
        pop dx
        add cx, DESK_BORDER
        cmp bx, cx
        jae .done                       ; under it: the inside
        mov ah, WM_HIT_TITLE
        mov cx, [si + wm_win_t.rect + rect_t.w]
        sub cx, DESK_DOT_BACK           ; CX = the close dot's centre, in the window
        mov di, desk_dots
.dot:   mov bx, dx
        sub bx, cx
        jns .near
        neg bx
.near:  cmp bx, DESK_DOT_HIT
        ja .next
        mov ah, [di]
        jmp .done
.next:  sub cx, DESK_DOT_STEP
        add di, 2
        cmp di, desk_dots_end
        jb .dot
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret
.edges:                                 ; every edge within CX pixels
        call .columns
.rows:  cmp bx, cx                      ; the top or the bottom edge, within CX
        jge .low
        or byte [desk_edges], DESK_EDGE_TOP
.low:   push ax
        mov ax, [si + wm_win_t.rect + rect_t.h]
        sub ax, cx
        cmp bx, ax
        pop ax
        jl .rows_done
        or byte [desk_edges], DESK_EDGE_BOTTOM
.rows_done:
        ret
.columns:                               ; the left or the right edge, within CX
        cmp dx, cx
        jge .right
        or byte [desk_edges], DESK_EDGE_LEFT
.right: push ax
        mov ax, [si + wm_win_t.rect + rect_t.w]
        sub ax, cx
        cmp dx, ax
        pop ax
        jl .columns_done
        or byte [desk_edges], DESK_EDGE_RIGHT
.columns_done:
        ret

; desk_hover: the pointer has moved (no drag): when it comes over a dot, or leaves one, the title bars concerned are
; drawn again, the glyph shown or gone.
;   in:  cur_x, cur_y
;   out: nothing
desk_hover:
        cmp byte [wm_desk], 0
        je .none
        pusha
        mov ax, [cur_x]
        mov bx, [cur_y]
        call wm_hit                     ; AL = the window, AH = the part
        cmp ah, WM_HIT_MIN
        je .dot
        cmp ah, WM_HIT_MAX
        je .dot
        cmp ah, WM_HIT_CLOSE
        je .dot
        mov ax, WM_NONE                 ; (no dot: part 0)
.dot:   cmp al, [desk_hover_win]
        jne .changed
        cmp ah, [desk_hover_part]
        je .same
.changed:
        mov bl, [desk_hover_win]
        mov [desk_hover_win], al
        mov [desk_hover_part], ah
        call desk_title_again
        cmp bl, al
        je .same
        mov al, bl
        call desk_title_again
.same:  popa
.none:  ret

; desk_title_again: draw a window's title bar again (its dots' glyphs), when it is in sight.
;   in:  AL = the window, or WM_NONE
;   out: nothing
desk_title_again:
        cmp al, WM_NONE
        je .none
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        pop si
        jz .none
        call wm_visible
        jc .none
        call vt_freeze
        call draw_clip_screen
        call occ_begin
        call float_title_paint
        call occ_end
        call vt_thaw
.none:  ret

; desk_pressed: a button newly pressed, in this session (the file's header, THE POINTER).
;   in:  CL = the buttons newly pressed, cur_x, cur_y
;   out: CF set when the press was taken here; CF clear when it is a window's inside: AL = the window, DH = the part
;        (ptr_pressed then gives it to the window's program or terminal)
desk_pressed:
        push bx
        push cx
        mov ax, [cur_x]
        mov bx, [cur_y]
        call wm_hit                     ; AL = the window, AH = the part
        call desk_popup_open            ; BL = a popup in sight, or WM_NONE
        cmp bl, WM_NONE
        je .press
        cmp bl, al
        je .press
        mov al, bl                      ; a press outside the popup: it is dismissed, and nothing else
        mov ah, WIN_EV_DISMISS
        call win_signal
        jmp .taken
.press: cmp al, WM_NONE
        je .taken
        mov dl, al                      ; DL = the window, DH = the part
        mov dh, ah
        call desk_kind_of
        jnz .plain                      ; (the desk's windows are never dragged)
        mov al, dl
        call ptr_bind                   ; CH = a "bindm" bind's dispatcher for this button
        jc .plain
        mov ah, PTR_DRAG_MOVE
        cmp ch, WM_ACT_MOVEWIN
        je .drag
        mov ah, PTR_DRAG_SIZE
.drag:  call ptr_drag_begin
        jnc .taken
.plain: mov al, dl
        call wm_focus                   ; (raised; nothing for a dock)
        test cl, WIN_BUTTON_LEFT
        jz .inside
        cmp dh, WM_HIT_TITLE
        je .title
        cmp dh, WM_HIT_MIN
        jne .max
        call desk_minimise
        jmp .taken
.max:   cmp dh, WM_HIT_MAX
        jne .close
        call desk_toggle_max
        jmp .taken
.close: cmp dh, WM_HIT_CLOSE
        jne .edge
        call wm_kill
        jmp .taken
.edge:  cmp dh, WM_HIT_BORDER
        jne .inside
        mov ah, [desk_edges]
        mov [desk_drag_edges], ah
        mov ah, PTR_DRAG_EDGES
        call ptr_drag_begin
        jmp .taken
.title: mov bx, [wm_now]
        cmp al, [desk_click_win]
        jne .first
        sub bx, [desk_click_at]
        cmp bx, DESK_DOUBLE
        jae .first
        mov byte [desk_click_win], WM_NONE      ; the second click: maximised, or restored
        call desk_toggle_max
        jmp .taken
.first: mov [desk_click_win], al
        mov bx, [wm_now]
        mov [desk_click_at], bx
        mov ah, PTR_DRAG_MOVE
        call ptr_drag_begin
.taken: pop cx
        pop bx
        stc
        ret
.inside:
        mov al, dl
        pop cx
        pop bx
        clc
        ret

; desk_popup_open: the popup in sight, if one is.
;   in:  nothing
;   out: BL = the popup window, or WM_NONE
desk_popup_open:
        push ax
        xor al, al
.win:   call desk_kind_of
        cmp ah, WM_WIN_POPUP
        jne .next
        call wm_visible
        jnc .found
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        mov al, WM_NONE
.found: mov bl, al
        pop ax
        ret

; desk_drag_rect: the outline of a window whose edges are dragged: each edge in desk_drag_edges moved by as far as
; the pointer has gone, the window kept at least a floating window's least size (the edge opposite stays).
;   in:  ptr_drag_win, ptr_from, cur_x, cur_y, desk_drag_edges
;   out: nothing (ptr_outline)
desk_drag_rect:
        pusha
        mov al, [ptr_drag_win]
        call wm_win
        add si, wm_win_t.rect
        mov di, ptr_outline
        call wm_rect_copy
        call ptr_drag_far               ; CX, DX
        mov ax, cx
        mov bp, WM_FLOAT_MIN_W
        test byte [desk_drag_edges], DESK_EDGE_LEFT
        jz .right
        mov bx, ptr_outline + rect_t.x
        call .near
.right: test byte [desk_drag_edges], DESK_EDGE_RIGHT
        jz .top
        mov bx, ptr_outline + rect_t.w
        call .far
.top:   mov ax, dx
        mov bp, WM_FLOAT_MIN_H
        test byte [desk_drag_edges], DESK_EDGE_TOP
        jz .bottom
        mov bx, ptr_outline + rect_t.y
        call .near
.bottom:
        test byte [desk_drag_edges], DESK_EDGE_BOTTOM
        jz .done
        mov bx, ptr_outline + rect_t.h
        call .far
.done:  popa
        ret
.near:                                  ; the near edge (x or y at BX) moved by AX, the size (BX + 4) less AX
        add [bx], ax
        sub [bx + 4], ax
        mov cx, bp
        sub cx, [bx + 4]                ; CX = how far below the least size
        jle .kept
        sub [bx], cx
        mov [bx + 4], bp
.kept:  ret
.far:                                   ; the far edge: the size (at BX) more by AX
        add [bx], ax
        cmp [bx], bp
        jge .wide
        mov [bx], bp
.wide:  ret

; desk_dragged: a drag of a window has ended (ptr_drag_end): an edges' drag gives it its outline; a maximised window
; that was moved or resized is maximised no more.
;   in:  AL = the window, AH = the drag (PTR_DRAG_*), CX, DX = how far the pointer went
;   out: nothing
desk_dragged:
        push si
        push di
        push cx
        cmp ah, PTR_DRAG_EDGES
        jne .moved
        mov si, ptr_outline
        mov di, float_new
        call wm_rect_copy
        call float_change
.moved: or cx, dx
        jz .done
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MAXED
        jz .done
        and byte [si + wm_win_t.flags], ~WM_WIN_MAXED & 0xFF
        mov byte [desk_dirty], 1
.done:  pop cx
        pop di
        pop si
        ret
