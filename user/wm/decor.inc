; user/wm/decor.inc: floating windows' title bars, and which window (and which part of it) is at a point.
;
; Job: the decoration only floating windows have (docs/GUI.md, "Floating windows"; tiled windows stay borderless
; but for their frame, as Hyprland's): a TITLE BAR, a strip WM_TITLE_H scan lines tall inside the border along the
; window's top, with the window's title (a terminal's name and, when it has the focus, its program, as the bar
; shows it; a graphical window's own title) and, at its right end, a CLOSE MARK (a glyph of the font, 87h). The
; focused window's strip is in the accent colour (general:col.active_border) with text in the background's colour,
; the others' in the line colour (col.inactive_border) with grey text. The window's INSIDE starts under the strip
; (wm_title_of gives the strip's height to whoever works an inside out: wm_inside_of, win_inner_of,
; wm_place_terminal). "decoration:titlebar = false" leaves the strips out; so does a window's own rule "notitle"
; (the launcher's), and a fullscreen window has none.
;
; The strip is drawn with the border (wm_paint_border calls float_title_paint), so it follows the focus; text is
; drawn in whole cells, so a strip that a damaged rectangle touches is drawn whole (under the floating windows
; above its own, as everything is: user/wm/occlude.inc).
;
; wm_hit answers "what is at this pixel?" for a pointer (user/wm/pointer.inc): the topmost window there and the
; part of it: its title bar (to drag it by), its close mark, its border (to resize it by), its inside.

WM_TITLE_H          equ 18              ; a title bar's scan lines: a line of text and a pixel above and below
WM_TITLE_TEXT_Y     equ 1               ; the text's first scan line in the strip
WM_TITLE_MARK_BACK  equ 16              ; the close mark's cell: so far left of the window's right edge
WM_TITLE_SPARE      equ 4               ; cells of a window's width that hold no title: the margins and the mark
WM_TITLE_COLOUR     equ 7               ; an unfocused window's title: grey text
WM_TITLE_FOCUSED    equ 0               ; the focused one's: the background's colour
GLYPH_CLOSE         equ 0x87            ; the close mark (fonts/perdia8x16.txt)
WM_HIT_NONE         equ 0               ; wm_hit: no window there,
WM_HIT_INSIDE       equ 1               ;   a window's inside,
WM_HIT_TITLE        equ 2               ;   its title bar,
WM_HIT_CLOSE        equ 3               ;   the close mark on it,
WM_HIT_BORDER       equ 4               ;   its border (in the desktop session, near an edge: desk_edges)
WM_HIT_MIN          equ 5               ;   the desktop session's dots: minimise,
WM_HIT_MAX          equ 6               ;   maximise (close is WM_HIT_CLOSE: user/wm/desk_look.inc)

        section .rodata
decor_mark          db GLYPH_CLOSE, 0   ; the close mark, as a string

        section .bss
wm_titlebar         resb 1              ; decoration:titlebar: 1 when floating windows have title bars
        alignb 2
decor_strip         resb rect_t_size    ; a title bar's rectangle
decor_clip          resb rect_t_size    ; the clip rectangle float_title_paint found
decor_text          resb WM_BAR_TITLE_MAX + 1   ; a title

        section .text

; wm_title_of: the height of a window's title bar.
;   in:  AL = the window (in use)
;   out: DX = WM_TITLE_H, or 0 when it has none (a tile, a fullscreen window, a window with "notitle", or title
;        bars switched off)
wm_title_of:
        push bx
        push si
        xor dx, dx
        cmp byte [wm_titlebar], 0
        je .done
        call wm_win
        mov bl, [si + wm_win_t.flags]
        and bl, WM_WIN_FLOAT | WM_WIN_BARE | WM_WIN_KIND
        cmp bl, WM_WIN_FLOAT
        jne .done                       ; (the desk's own windows have none)
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        cmp [wm_ws_full + bx], al
        je .done
        mov dx, WM_TITLE_H
.done:  pop si
        pop bx
        ret

; float_title_paint: draw a floating window's title bar (the file's header), when the clip rectangle touches it.
;   in:  AL = the window; between occ_begin for it and occ_end
;   out: nothing
float_title_paint:
        cmp byte [wm_desk], 0
        jne desk_title_paint            ; (the desktop session's look: user/wm/desk_look.inc)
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
        mov si, decor_strip
        call draw_clipped
        jc .done                        ; none of it is to be drawn
        push di
        mov si, draw_clip
        mov di, decor_clip
        mov cx, rect_t_size / 2
        rep movsw
        pop di
        mov si, decor_strip
        call draw_set_clip              ; all of it: its text is drawn in whole cells
        mov bl, [wm_ws]
        xor bh, bh
        mov dh, [wm_col_inactive]       ; DH = the strip's colour, DL = its text's attribute
        mov dl, WM_TITLE_COLOUR
        cmp [wm_ws_focus + bx], al
        jne .colours
        mov dh, [wm_col_active]
        mov dl, WM_TITLE_FOCUSED
.colours:
        mov bl, dh
        shl bl, ATTR_BG_SHIFT
        or dl, bl
        push ax
        mov al, dh
        call draw_fill
        pop ax
        push di
        mov di, decor_text
        call wm_title_for               ; its title, cut to the cells the strip has for it
        pop di
        mov bx, bp
        shr bx, DRAW_BYTE_SHIFT
        sub bx, WM_TITLE_SPARE
        jle .mark
        cmp bx, WM_BAR_TITLE_MAX
        jbe .cut
        mov bx, WM_BAR_TITLE_MAX
.cut:   mov byte [decor_text + bx], 0
        mov ax, di
        add ax, GFX_GLYPH_WIDTH         ; the first whole cell inside the border
        mov bx, [decor_strip + rect_t.y]
        add bx, WM_TITLE_TEXT_Y
        mov si, decor_text
        call draw_text
.mark:  mov ax, di
        add ax, bp
        sub ax, WM_TITLE_MARK_BACK
        mov bx, [decor_strip + rect_t.y]
        add bx, WM_TITLE_TEXT_Y
        mov si, decor_mark
        call draw_text
        mov si, decor_clip
        call draw_set_clip
.done:  popa
        ret

; float_title_again: the focused window's title has changed (its terminal's foreground program): when it has a
; title bar, that is drawn again.
;   in:  nothing
;   out: nothing
float_title_again:
        cmp byte [wm_on], 0
        je .done
        push ax
        push dx
        call wm_focused
        jc .none
        call wm_title_of
        test dx, dx
        jz .none
        call vt_freeze
        call wm_paint_border
        call vt_thaw
.none:  pop dx
        pop ax
.done:  ret

; wm_hit: the window at a pixel, and the part of it there: the topmost floating window that holds the pixel, else
; the tile that does (the file's header).
;   in:  AX = x, BX = y
;   out: AL = the window, AH = WM_HIT_INSIDE, WM_HIT_TITLE, WM_HIT_CLOSE or WM_HIT_BORDER; or AL = WM_NONE and AH =
;        WM_HIT_NONE when no window is there (the bar, a gap)
wm_hit:
        push cx
        push dx
        push si
        push di
        mov dx, ax                      ; DX = x, BX = y
        mov cl, [wm_z_count]
        xor ch, ch
        mov di, cx                      ; DI = each place in the order, from the top
.float: test di, di
        jz .tiles
        dec di
        mov al, [wm_z + di]
        call .holds
        jc .float
        jmp .part
.tiles: xor al, al
.tile:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .next
        call .holds
        jnc .part
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .tile
        mov ax, (WM_HIT_NONE << 8) | WM_NONE
        jmp .done
.part:  cmp byte [wm_desk], 0
        je .tiling
        call desk_part                  ; (the desktop session's parts: user/wm/desk_look.inc)
        jmp .done
.tiling:
        call wm_border_of               ; SI = its record: which part?
        xor ch, ch                      ; CX = the border
        mov ah, WM_HIT_BORDER
        mov di, dx
        sub di, [si + wm_win_t.rect + rect_t.x]     ; DI = x in the window
        cmp di, cx
        jb .found
        add di, cx
        cmp di, [si + wm_win_t.rect + rect_t.w]
        jae .found
        mov di, bx
        sub di, [si + wm_win_t.rect + rect_t.y]     ; DI = y in the window
        cmp di, cx
        jb .found
        add di, cx
        cmp di, [si + wm_win_t.rect + rect_t.h]
        jae .found
        sub di, cx
        sub di, cx                      ; DI = y under the top border
        mov ah, WM_HIT_INSIDE
        push dx
        call wm_title_of
        cmp di, dx
        pop dx
        jae .found                      ; under the title bar (or it has none)
        mov ah, WM_HIT_TITLE
        mov di, [si + wm_win_t.rect + rect_t.x]
        add di, [si + wm_win_t.rect + rect_t.w]
        sub di, WM_TITLE_MARK_BACK
        cmp dx, di
        jl .found
        add di, GFX_GLYPH_WIDTH
        cmp dx, di
        jge .found
        mov ah, WM_HIT_CLOSE
.found:
.done:  pop di
        pop si
        pop dx
        pop cx
        ret
.holds:                                 ; is the pixel in window AL, on the screen? CF set when not; SI = its record
        call wm_win
        call wm_visible
        jc .out
        cmp dx, [si + wm_win_t.rect + rect_t.x]
        jl .no
        cmp bx, [si + wm_win_t.rect + rect_t.y]
        jl .no
        push ax
        mov ax, [si + wm_win_t.rect + rect_t.x]
        add ax, [si + wm_win_t.rect + rect_t.w]
        cmp dx, ax
        jge .past
        mov ax, [si + wm_win_t.rect + rect_t.y]
        add ax, [si + wm_win_t.rect + rect_t.h]
        cmp bx, ax
        jge .past
        pop ax
        clc
        ret
.past:  pop ax
.no:    stc
.out:   ret
