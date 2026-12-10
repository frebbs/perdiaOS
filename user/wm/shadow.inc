; user/wm/shadow.inc: the drop shadow under floating windows.
;
; Job: make a floating window stand off what is under it (docs/GUI.md, "Floating windows"). On 16 colours nothing
; is see-through, so the shadow is a DITHER: every other pixel of two strips beside the window, one down its right
; side and one along its bottom, both moved wm_shadow_now pixels right and down, is painted in the theme's
; background colour (0), in a checkerboard anchored to the screen; the pixels between keep what is under the
; window, so the wallpaper or a tile's text shows through at half its light. It costs two narrow fills: in write
; mode 3 the byte written says which pixels take the colour (AAh on even scan lines, 55h on odd ones), after a read
; that loads the latches with the pixels that stay.
;
; Laying the pattern twice changes nothing (the same pixels get the same colour), which is what keeps the shadow
; right with no memory of what is under it:
;   - shadow_paint lays a window's shadow when the window is drawn whole;
;   - whatever a LOWER window then draws under the shadow goes over it; occ_end (user/wm/occlude.inc) calls
;     shadow_again, which lays the shadow of every floating window above the one that drew over the rectangle the
;     drawing was noted in, cut by the windows above the shadow's own;
;   - when the window moves or closes, the shadow's place is repaired with the window's (user/wm/float.inc: the
;     damage is the window's rectangle and its shadow's), or put back from the save-under copy, which holds both.
; draw_fill paints the pattern for the "colour" DRAW_SHADE (as it paints the wallpaper for DRAW_WALLPAPER), so the
; shadow is clipped and cut by the windows above like everything else.

DRAW_SHADE          equ 0x40            ; a "colour" for draw_fill: the shadow's checkerboard of the background colour
SHADE_COLOUR        equ 0               ; the theme's background
SHADE_EVEN          equ 0xAA            ; the pixels painted on an even scan line,
SHADE_ODD           equ 0x55            ;   and on an odd one

        section .bss
        alignb 2
wm_shadow_now       resw 1              ; how far right and down shadows lie, in pixels (0: no shadows)
shadow_part         resb rect_t_size    ; a strip
shade_masks         resb 2              ; shade_box: the pixels painted on an even scan line, and on an odd one
shadow_clip         resb rect_t_size    ; shadow_again: the clip rectangle it found
shadow_edges        resb occ_t_size     ; shadow_paint: the window's rectangle as edges

        section .text

; shadow_strips: lay the two strips of a shadow (the file's header), clipped and cut as draw_fill does.
;   in:  SI = the window's rectangle as edges (an occ_t), wm_shadow_now (not 0)
;   out: nothing
shadow_strips:
        push ax
        push bx
        push si
        mov bx, si
        mov si, shadow_part
        mov ax, [bx + occ_t.x1]         ; down the right side, to the bottom strip's end
        mov [si + rect_t.x], ax
        mov ax, [bx + occ_t.y0]
        add ax, [wm_shadow_now]
        mov [si + rect_t.y], ax
        mov ax, [wm_shadow_now]
        mov [si + rect_t.w], ax
        mov ax, [bx + occ_t.y1]
        sub ax, [bx + occ_t.y0]
        mov [si + rect_t.h], ax
        mov al, DRAW_SHADE
        call draw_fill
        mov ax, [bx + occ_t.x0]         ; along the bottom
        add ax, [wm_shadow_now]
        mov [si + rect_t.x], ax
        mov ax, [bx + occ_t.y1]
        mov [si + rect_t.y], ax
        mov ax, [bx + occ_t.x1]
        sub ax, [bx + occ_t.x0]
        sub ax, [wm_shadow_now]
        mov [si + rect_t.w], ax
        mov ax, [wm_shadow_now]
        mov [si + rect_t.h], ax
        mov al, DRAW_SHADE
        call draw_fill
        pop si
        pop bx
        pop ax
        ret

; shadow_paint: lay a floating window's shadow (it has just been drawn whole). A fullscreen window has none.
;   in:  AL = the window; between occ_begin for it and occ_end
;   out: nothing
shadow_paint:
        cmp word [wm_shadow_now], 0
        je .done
        push ax
        push cx
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .none
        call wm_border_of
        test cl, cl
        jz .none                        ; (fullscreen)
        mov ax, [si + wm_win_t.rect + rect_t.x]
        mov [shadow_edges + occ_t.x0], ax
        add ax, [si + wm_win_t.rect + rect_t.w]
        mov [shadow_edges + occ_t.x1], ax
        mov ax, [si + wm_win_t.rect + rect_t.y]
        mov [shadow_edges + occ_t.y0], ax
        add ax, [si + wm_win_t.rect + rect_t.h]
        mov [shadow_edges + occ_t.y1], ax
        mov si, shadow_edges
        call shadow_strips
.none:  pop si
        pop cx
        pop ax
.done:  ret

; shadow_again: occ_end's part: lay again the shadows the drawing just ended went through (the file's header).
;   in:  occ_list, occ_dirty (the occluders of what was drawn, and where it was drawn)
;   out: nothing
shadow_again:
        cmp word [wm_shadow_now], 0
        je .done
        push ax
        mov ax, [occ_dirty + occ_t.x0]
        cmp ax, [occ_dirty + occ_t.x1]
        pop ax
        jge .done                       ; nothing was drawn
        pusha
        mov si, draw_clip
        mov di, shadow_clip
        mov cx, rect_t_size / 2
        rep movsw
        mov ax, [occ_dirty + occ_t.x0]  ; only where something was drawn
        mov [draw_clip + rect_t.x], ax
        neg ax
        add ax, [occ_dirty + occ_t.x1]
        mov [draw_clip + rect_t.w], ax
        mov ax, [occ_dirty + occ_t.y0]
        mov [draw_clip + rect_t.y], ax
        neg ax
        add ax, [occ_dirty + occ_t.y1]
        mov [draw_clip + rect_t.h], ax
        mov byte [occ_quiet], 1
        mov si, occ_list
.next:  cmp si, [occ_end_at]
        jae .laid
        lea ax, [si + occ_t_size]
        mov [occ_from], ax              ; a shadow lies under the windows above its own
        call shadow_strips
        mov si, ax
        jmp .next
.laid:  mov word [occ_from], occ_list
        mov byte [occ_quiet], 0
        mov si, shadow_clip
        call draw_set_clip
        popa
.done:  ret

; shade_fill: draw_fill's work when the colour is DRAW_SHADE: the checkerboard of the background colour in a
; clipped rectangle (the file's header).
;   in:  draw_x0, draw_x1, draw_y0, draw_y1 = the rectangle (clipped, not empty)
;   out: nothing
shade_fill:
        push ax
        mov word [shade_masks], (SHADE_ODD << 8) | SHADE_EVEN
        mov ah, SHADE_COLOUR
        call shade_box
        pop ax
        ret

; shade_box: give some pixels of a clipped rectangle a colour: those a mask names, one mask for the even scan
; lines and one for the odd ones (a shadow's checkerboard; FFh and FFh for every pixel). Every byte is read before
; it is written, so the pixels the mask leaves out stay, and so that with the VGA's function set to XOR the
; colour is XORed into what is there (user/wm/anim.inc's outlines).
;   in:  AH = the colour, shade_masks (the even lines' mask, then the odd lines'), draw_x0, draw_x1, draw_y0,
;        draw_y1 = the rectangle (clipped, not empty)
;   out: nothing
shade_box:
        call cur_guard_draw             ; (an outline is not drawn through draw_fill: the pointer's arrow off here too)
        pusha
        push es
        mov es, [vga_planes]
        push ax
        mov ah, GC_MODE_WRITE3
        call gfx_set_mode
        pop ax
        call gfx_set_colour
        mov si, [draw_y0]               ; SI = each scan line
        mov ax, GFX_LINE_BYTES
        mul si
        mov di, [draw_x0]
        mov cx, di
        and cl, 7
        mov bh, 0xFF
        shr bh, cl                      ; BH = the first byte's mask
        shr di, DRAW_BYTE_SHIFT
        mov dx, [draw_x1]
        dec dx
        mov cl, dl
        and cl, 7
        mov bl, 0x80
        sar bl, cl                      ; BL = the last byte's
        shr dx, DRAW_BYTE_SHIFT
        sub dx, di
        inc dx
        mov cx, dx                      ; CX = the bytes a line
        add di, ax                      ; DI = the top-left byte
        mov bp, [draw_y1]
        sub bp, si                      ; BP = the lines
        PROF_VIDEO PROF_COPIES, cx, bp  ; (each byte read, then written)
.line:  mov al, [shade_masks]
        test si, 1
        jz .even
        mov al, [shade_masks + 1]
.even:  push cx
        push di
        mov ah, al
        and ah, bh                      ; the first byte: its own pixels only
        dec cx
        jz .last                        ; (one byte wide: it is the last too)
        mov dl, [es:di]                 ; the read loads the latches with the pixels as they are...
        mov [es:di], ah                 ; ...and the write gives the mask's pixels the colour
        inc di
        mov ah, al
        dec cx
        jz .last
.byte:  mov dl, [es:di]                 ; the whole bytes between
        mov [es:di], al
        inc di
        loop .byte
.last:  and ah, bl
        mov dl, [es:di]
        mov [es:di], ah
        pop di
        pop cx
        add di, GFX_LINE_BYTES
        inc si
        dec bp
        jnz .line
        pop es
        popa
        ret
