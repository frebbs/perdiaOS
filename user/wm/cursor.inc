; user/wm/cursor.inc: the pointer on the screen: an arrow drawn over the picture, and taken off before anything draws there.
;
; Job: show where the mouse points (user/wm/pointer.inc moves it and says what its buttons do). The server keeps no
; window's pixels, so the arrow is drawn with SAVE-UNDER, as a hardware sprite's software stand-in always was: the
; bytes it is about to cover (3 bytes on each of 16 scan lines, all four planes) are copied through the latches to
; the 256 bytes a plane kept for it off the screen (CUR_SAVE: docs/GUI.md, "Off-screen video memory"), the arrow is
; drawn, and to take it off the bytes are copied back.
;
; THE ARROW is 12 pixels wide and 16 tall: an outline in the theme's background colour round a fill in its
; brightest (cur_outline, cur_fill: a word a row, the leftmost pixel in bit 15), so it shows on any picture. It
; may start at any pixel: its rows are shifted to the pointer's place in its byte (cur_build, again only when
; that place changes: 96 bytes of masks) and written in write mode 3, where the byte written says which pixels
; take the colour: two passes of at most 48 reads and writes, and two colour changes. A move so costs about 290
; accesses to video memory (back: 96; under: 96; the arrow: up to 192, the empty bytes skipped) and a handful of
; register writes.
;
; NOTHING DRAWS OVER IT. What is under the arrow is only in its copy; a routine that drew there would be undone when
; the arrow moves, and one that copied from there (a terminal's scroll, a save-under) would copy the arrow. So
; every routine that touches video memory first says where (cur_guard_box: a box of bytes; cur_guard_draw: the
; drawing library's clipped rectangle), and when that touches the arrow, the arrow is taken off (cur_hide) before
; the routine goes on. With the arrow elsewhere a guard is a few comparisons (and one division for a box). The
; server's loop puts the arrow back before it sleeps (cur_show, from wm_pass), so it is off only while the server
; is busy drawing under it.
; Without a mouse cur_on stays 0 and none of this does anything.

CUR_ROWS            equ 16              ; the arrow's scan lines
CUR_COLS            equ 3               ; and the bytes of each it may touch: 12 pixels from any place in a byte
CUR_SAVE            equ 0xFF00          ; where what it covers is kept, in each plane (48 of the 256 bytes there)
CUR_DARK            equ 0               ; its outline: the theme's background
CUR_BRIGHT          equ 15              ; its fill: bright text
CUR_ROW_MASKS       equ CUR_COLS * 2    ; a row's masks: the outline's bytes, then the fill's
CUR_NO_SHIFT        equ 0xFF            ; cur_shift before the masks are first built

        section .rodata
cur_outline         dw 0x8000, 0xC000, 0xA000, 0x9000, 0x8800, 0x8400, 0x8200, 0x8100
                    dw 0x8080, 0x8040, 0x83E0, 0x9200, 0xA900, 0xC900, 0x8480, 0x0600
cur_fill            dw 0x0000, 0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00
                    dw 0x7F00, 0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0000

        section .data
cur_shift           db CUR_NO_SHIFT     ; the pointer's place in its byte the masks are built for
cur_x               dw GFX_WIDTH / 2    ; the pointer: its tip, in pixels
cur_y               dw GFX_HEIGHT / 2

        section .bss
cur_on              resb 1              ; 1 while there is a pointer to show (a mouse, and the screen the server's)
cur_drawn           resb 1              ; 1 while the arrow is in the pixels
        alignb 2
cur_at              resw 1              ; the offset in the planes of the arrow's top-left byte,
cur_row             resw 1              ;   its first scan line and the one after its last,
cur_row_end         resw 1
cur_col             resw 1              ;   its first byte in a line and the one after its last,
cur_col_end         resw 1
cur_rows            resw 1              ;   and how many of each (fewer at the screen's right and bottom edges)
cur_cols            resw 1
cur_masks           resb CUR_ROWS * CUR_ROW_MASKS

        section .text

; cur_show: draw the arrow where the pointer is, when there is a pointer and the arrow is not in the pixels (the
; file's header): what it covers is copied away first.
;   in:  cur_x, cur_y
;   out: nothing
cur_show:
        cmp byte [cur_on], 0
        je .none
        cmp byte [cur_drawn], 0
        jne .none
        pusha
        push es
        mov ax, [cur_x]
        mov cx, ax
        and cl, 7                       ; CL = its place in its byte
        shr ax, DRAW_BYTE_SHIFT
        mov [cur_col], ax
        mov bx, GFX_LINE_BYTES
        sub bx, ax
        cmp bx, CUR_COLS
        jbe .cols
        mov bx, CUR_COLS
.cols:  mov [cur_cols], bx
        add bx, ax
        mov [cur_col_end], bx
        mov ax, [cur_y]
        mov [cur_row], ax
        mov bx, GFX_HEIGHT
        sub bx, ax
        cmp bx, CUR_ROWS
        jbe .rows
        mov bx, CUR_ROWS
.rows:  mov [cur_rows], bx
        add bx, ax
        mov [cur_row_end], bx
        mov dx, GFX_LINE_BYTES
        mul dx
        add ax, [cur_col]
        mov [cur_at], ax
        cmp cl, [cur_shift]
        je .built
        mov [cur_shift], cl
        call cur_build
.built: mov si, [cur_at]                ; what it is about to cover, kept
        mov di, CUR_SAVE
        mov cx, [cur_cols]
        mov dx, [cur_rows]
        mov ax, GFX_LINE_BYTES
        mov bx, cx
        call su_copy
        mov es, [vga_planes]
        mov ah, GC_MODE_WRITE3
        call gfx_set_mode
        mov ah, CUR_DARK
        call gfx_set_colour
        xor bx, bx                      ; the outline's masks,
        call .pass
        mov ah, CUR_BRIGHT
        call gfx_set_colour
        mov bx, CUR_COLS                ; then the fill's
        call .pass
        mov byte [cur_drawn], 1
        pop es
        popa
.none:  ret
.pass:                                  ; each row's masks from BX on, in the colour set
        PROF_VIDEO PROF_COPIES, word [cur_cols], word [cur_rows]    ; (at most: an empty mask is passed by)
        lea si, [cur_masks + bx]
        mov di, [cur_at]
        mov dx, [cur_rows]
.row:   mov cx, [cur_cols]
        push si
        push di
.byte:  lodsb
        test al, al
        jz .empty
        mov ah, [es:di]                 ; the read loads the latches: the pixels the mask leaves out stay
        mov [es:di], al
.empty: inc di
        loop .byte
        pop di
        pop si
        add si, CUR_ROW_MASKS
        add di, GFX_LINE_BYTES
        dec dx
        jnz .row
        ret

; cur_build: the arrow's masks for a place in a byte: each row's outline and fill, shifted right by so many pixels
; into three bytes: the row's 16 pixels shifted right give the first two, and its low byte shifted left by the
; rest of a byte gives the third, the pixels the first shift pushed out.
;   in:  cur_shift (0-7)
;   out: nothing (cur_masks)
cur_build:
        pusha
        mov si, cur_outline
        mov di, cur_masks
        mov bx, CUR_ROWS
        mov cl, [cur_shift]
        mov ch, 8
        sub ch, cl                      ; CH = the rest of a byte (8: a shift that leaves nothing, on a 286)
.row:   mov dx, [si]
        call .put
        mov dx, [si + cur_fill - cur_outline]
        call .put
        add si, 2
        dec bx
        jnz .row
        popa
        ret
.put:   mov al, dl
        shr dx, cl
        xchg cl, ch
        shl al, cl
        xchg cl, ch
        mov [di], dh
        mov [di + 1], dl
        mov [di + 2], al
        add di, CUR_COLS
        ret

; cur_hide: take the arrow off the screen, when it is on: what it covered is copied back.
;   in:  nothing
;   out: nothing
cur_hide:
        cmp byte [cur_drawn], 0
        je .none
        pusha
        mov si, CUR_SAVE
        mov di, [cur_at]
        mov cx, [cur_cols]
        mov dx, [cur_rows]
        mov ax, cx
        mov bx, GFX_LINE_BYTES
        call su_copy
        mov byte [cur_drawn], 0
        popa
.none:  ret

; cur_guard_box: a routine is about to read or write a box of the planes: the arrow is taken off first when the
; box touches it (the file's header, NOTHING DRAWS OVER IT).
;   in:  DI = the offset of the box's top-left byte, CX = its width in bytes, DX = its scan lines
;   out: nothing
cur_guard_box:
        cmp byte [cur_drawn], 0
        je .none
        push ax
        push bx
        push dx
        mov bx, dx                      ; BX = its lines
        mov ax, di
        xor dx, dx
        push cx
        mov cx, GFX_LINE_BYTES
        div cx                          ; AX = its first scan line, DX = its first byte in it
        pop cx
        cmp ax, [cur_row_end]
        jae .apart
        add ax, bx
        cmp ax, [cur_row]
        jbe .apart
        cmp dx, [cur_col_end]
        jae .apart
        add dx, cx
        cmp dx, [cur_col]
        jbe .apart
        call cur_hide
.apart: pop dx
        pop bx
        pop ax
.none:  ret

; cur_guard_cells: cur_guard_box for a run of character cells (16 scan lines).
;   in:  DI = the offset of the first cell's top-left byte, CX = the cells
;   out: nothing
cur_guard_cells:
        cmp byte [cur_drawn], 0
        je .none
        push dx
        mov dx, GFX_GLYPH_LINES
        call cur_guard_box
        pop dx
.none:  ret

; cur_guard_draw: cur_guard_box for the drawing library's clipped rectangle, in pixels.
;   in:  draw_x0, draw_x1, draw_y0, draw_y1
;   out: nothing
cur_guard_draw:
        cmp byte [cur_drawn], 0
        je .none
        push ax
        mov ax, [draw_y0]
        cmp ax, [cur_row_end]
        jae .apart
        mov ax, [draw_y1]
        cmp ax, [cur_row]
        jbe .apart
        mov ax, [draw_x0]
        shr ax, DRAW_BYTE_SHIFT
        cmp ax, [cur_col_end]
        jae .apart
        mov ax, [draw_x1]
        add ax, GFX_GLYPH_WIDTH - 1
        shr ax, DRAW_BYTE_SHIFT
        cmp ax, [cur_col]
        jbe .apart
        call cur_hide
.apart: pop ax
.none:  ret
