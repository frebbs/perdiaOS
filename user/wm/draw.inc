; user/wm/draw.inc: drawing in mode 12h: rectangles, lines, frames, rounded corners and text, clipped.
;
; Job: the drawing library the window server (user/bin/wm.asm) draws with, above its graphics driver
; (user/wm/vga.inc, which knows the VGA's registers and fills or copies boxes of whole bytes). It is the kernel's
; former kernel/gfx/draw.inc, lifted into the server unchanged but for the driver it calls (docs/GUI.md). Here the
; shapes are in PIXELS: a rectangle is a rect_t (x, y, width, height, signed 16-bit numbers, so a rectangle may
; start off the screen while it slides in), and everything drawn is CLIPPED to the clip rectangle (draw_clip, the
; whole screen unless draw_set_clip says otherwise): what falls outside it is simply not drawn.
;
; A RECTANGLE AT ANY PIXEL. Mode 12h keeps 8 pixels in a byte, the leftmost in bit 7. A rectangle from x0 to x1 (x1
; not included) covers the bytes x0 / 8 to (x1 - 1) / 8 of each scan line; in the first byte only the pixels from
; x0 MOD 8 on are its own (the mask FFh >> (x0 MOD 8)), in the last only those up to (x1 - 1) MOD 8 (the mask 80h
; shifted right arithmetically by that much, which copies bit 7 down). The driver's gfx_fill_box writes those two
; bytes through the graphics controller's bit mask register, so the pixels beside the rectangle keep their colour,
; and the bytes between whole.
;
; FRAMES AND ROUNDED CORNERS. A frame (a window's border) is four rectangles of a thickness. Hyprland rounds its
; windows' corners ("rounding", a radius in pixels); here a corner of radius 1 to DRAW_MAX_RADIUS is made by painting
; the pixels outside a quarter circle in the colour behind the window (or the wallpaper: DRAW_WALLPAPER, which
; draw_fill hands to user/wm/wallpaper.inc): draw_corner_cut says, for each radius, how
; many pixels each of the corner's first rows loses. Only the outside of the frame is rounded; the inside corner stays
; square (cheap, and invisible at a border of 2 pixels).
;
; TEXT is perdiaOS's 8 x 16 font, drawn by the driver's gfx_draw_cells, which writes whole bytes: so a string starts
; at an x that is a multiple of 8 (decided 2026-12-07: text is drawn where the bar and the terminals' cells put it,
; on byte boundaries, and one glyph costs a few dozen writes instead of a few hundred). A character is drawn only
; when its whole cell is inside the clip rectangle.
;
; Every routine keeps every register (but the result it names). The terminal's cursor is XORed into the pixels, so
; whoever draws where it may be holds it off first (user/wm/vt_draw.inc, vt_freeze).

DRAW_MAX_RADIUS     equ 4               ; the largest rounding draw_corners knows
DRAW_RADII          equ DRAW_MAX_RADIUS + 1
GFX_GLYPH_WIDTH     equ 8               ; a character cell's width in pixels (the font is 8 x 16)
DRAW_BYTE_SHIFT     equ 3               ; x / 8: a pixel's byte in its scan line
DRAW_DAC_SHIFT      equ 2               ; 8 bits of a colour to the DAC's 6
DRAW_RGB_SIZE       equ 3               ; a palette entry: red, green, blue

; A rectangle: its top-left pixel and its size, in pixels. A width or height of 0 or less is empty.
struc rect_t
    .x          resw 1
    .y          resw 1
    .w          resw 1
    .h          resw 1
endstruc

        section .rodata
; For each radius 0-4, the pixels cut from each of a corner's first rows (the first row loses the most): an eighth
; of a circle drawn by hand, as a pixel artist rounds a small corner.
draw_corner_cut     db 0, 0, 0, 0       ; radius 0: square
                    db 1, 0, 0, 0       ; 1
                    db 2, 1, 0, 0       ; 2
                    db 3, 1, 1, 0       ; 3
                    db 4, 2, 1, 1       ; 4
DRAW_CUT_ROW        equ 4               ; bytes per radius in draw_corner_cut

        section .data
draw_clip           dw 0, 0, GFX_WIDTH, GFX_HEIGHT      ; a rect_t: what may be drawn on

        section .bss
draw_x0             resw 1              ; the rectangle being drawn, clipped: x0 <= x < x1, y0 <= y < y1
draw_x1             resw 1
draw_y0             resw 1
draw_y1             resw 1
draw_part           resb rect_t_size    ; a frame's side, a corner's row, a line: built here, then filled
draw_text_line      resw 1              ; draw_text: the offset in the planes of the text's first scan line

        section .text

; draw_set_clip: draw only inside a rectangle from now on.
;   in:  SI = a rect_t
;   out: nothing
draw_set_clip:
        push ax
        mov ax, [si + rect_t.x]
        mov [draw_clip + rect_t.x], ax
        mov ax, [si + rect_t.y]
        mov [draw_clip + rect_t.y], ax
        mov ax, [si + rect_t.w]
        mov [draw_clip + rect_t.w], ax
        mov ax, [si + rect_t.h]
        mov [draw_clip + rect_t.h], ax
        pop ax
        ret

; draw_clip_screen: draw anywhere on the screen from now on.
;   in:  nothing
;   out: nothing
draw_clip_screen:
        mov word [draw_clip + rect_t.x], 0
        mov word [draw_clip + rect_t.y], 0
        mov word [draw_clip + rect_t.w], GFX_WIDTH
        mov word [draw_clip + rect_t.h], GFX_HEIGHT
        ret

; draw_clipped: a rectangle cut to the clip rectangle, into draw_x0, draw_x1, draw_y0, draw_y1.
;   in:  SI = a rect_t
;   out: CF clear when something of it is left; CF set when nothing is
draw_clipped:
        push ax
        push bx
        push cx
        mov bx, rect_t.x                ; first the x axis (x, w), then the y axis (y, h): the same steps
        mov cx, draw_x0
        call .axis
        jc .done
        mov bx, rect_t.y
        mov cx, draw_y0
        call .axis
.done:  pop cx
        pop bx
        pop ax
        ret
.axis:                                  ; BX = the field (x or y; its size is 4 bytes on), CX = draw_x0 or draw_y0
        push di
        mov di, cx
        mov ax, [si + bx]               ; the start: the larger of the rectangle's and the clip's
        cmp ax, [draw_clip + bx]
        jge .start
        mov ax, [draw_clip + bx]
.start: mov [di], ax
        mov ax, [si + bx]               ; the end: the smaller of the two ends
        add ax, [si + bx + rect_t.w - rect_t.x]
        mov cx, [draw_clip + bx]
        add cx, [draw_clip + bx + rect_t.w - rect_t.x]
        cmp ax, cx
        jle .end
        mov ax, cx
.end:   mov [di + 2], ax                ; draw_x1 follows draw_x0, draw_y1 follows draw_y0
        cmp [di], ax                    ; CF set (signed: start >= end) when empty
        jl .some
        stc
        pop di
        ret
.some:  clc
        pop di
        ret

; draw_fill: fill a rectangle with a colour, clipped; under floating windows, only the part of it in sight
; (occ_fill, user/wm/occlude.inc).
;   in:  SI = a rect_t, AL = the colour (0-15), or DRAW_WALLPAPER: the wallpaper's pixels for that place, or
;        DRAW_SHADE: a shadow's checkerboard (user/wm/shadow.inc)
;   out: nothing
draw_fill:
        push ax
        push bx
        push cx
        push dx
        push di
        call draw_clipped
        jc .done
        cmp byte [occ_count], 0
        jne .under
        call draw_fill_part
        jmp .done
.under: call occ_fill
.done:  pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; draw_fill_part: fill a clipped rectangle: draw_fill's work once the rectangle is cut to what may be drawn on.
;   in:  AL = the colour (as draw_fill's), draw_x0, draw_x1, draw_y0, draw_y1 = the rectangle (not empty)
;   out: nothing; AX, BX, CX, DX, DI changed
draw_fill_part:
        call cur_guard_draw             ; (the pointer's arrow off, when the rectangle is under it: user/wm/cursor.inc)
        test al, DRAW_WALLPAPER
        jz .shade
        jmp wallpaper_fill              ; not a colour: the wallpaper (user/wm/wallpaper.inc)
.shade: test al, DRAW_SHADE
        jz .colour
        jmp shade_fill
.colour:
        mov bl, al                      ; BL = the colour, for gfx_fill_box
        mov ax, [draw_y0]
        mov cx, GFX_LINE_BYTES
        mul cx                          ; AX = the first scan line's offset (DX = 0)
        mov di, [draw_x0]
        mov cl, DRAW_BYTE_SHIFT
        shr di, cl                      ; DI = the first byte's place in its line
        mov dx, [draw_x1]
        dec dx                          ; the last pixel
        mov ch, dl
        and ch, 7                       ; CH = its place in its byte
        shr dx, cl                      ; DX = the last byte's place in its line
        sub dx, di
        inc dx                          ; DX = the width in bytes
        add di, ax                      ; DI = the top-left byte
        mov cl, ch
        mov al, 0x80
        sar al, cl                      ; AL = the last byte's mask: bit 7 down to the last pixel's bit
        mov cx, [draw_x0]
        and cl, 7
        mov ah, 0xFF
        shr ah, cl                      ; AH = the first byte's mask: that pixel's bit and those after it
        mov cx, dx
        mov dx, [draw_y1]
        sub dx, [draw_y0]
        jmp gfx_fill_box

; draw_hline: a horizontal line, one pixel high, clipped.
;   in:  AX = x, BX = y, CX = the length in pixels, DL = the colour
;   out: nothing
draw_hline:
        push dx
        mov dh, 1                       ; (DH: the height, below)
        call draw_line
        pop dx
        ret

; draw_vline: a vertical line, one pixel wide, clipped.
;   in:  AX = x, BX = y, CX = the length in pixels, DL = the colour
;   out: nothing
draw_vline:
        push dx
        xor dh, dh
        call draw_line
        pop dx
        ret

; draw_line: the work of draw_hline and draw_vline.
;   in:  AX = x, BX = y, CX = the length, DL = the colour, DH = 1 for a horizontal line, 0 for a vertical one
;   out: nothing
draw_line:
        push ax
        push si
        mov [draw_part + rect_t.x], ax
        mov [draw_part + rect_t.y], bx
        mov word [draw_part + rect_t.w], 1
        mov word [draw_part + rect_t.h], 1
        mov si, draw_part + rect_t.w
        test dh, dh
        jnz .set
        mov si, draw_part + rect_t.h
.set:   mov [si], cx
        mov si, draw_part
        mov al, dl
        call draw_fill
        pop si
        pop ax
        ret

; draw_frame: the outline of a rectangle, a number of pixels thick, inside the rectangle (a window's border), clipped.
;   in:  SI = a rect_t (not draw_part), AL = the colour, CL = the thickness (0: nothing is drawn)
;   out: nothing
draw_frame:
        push bx
        push cx
        push dx
        push di
        xor ch, ch
        jcxz .done
        mov di, draw_part
        mov bx, [si + rect_t.x]         ; top: x, y, w, thickness
        mov dx, [si + rect_t.y]
        mov [di + rect_t.x], bx
        mov [di + rect_t.y], dx
        mov bx, [si + rect_t.w]
        mov [di + rect_t.w], bx
        mov [di + rect_t.h], cx
        call .fill
        add dx, [si + rect_t.h]         ; bottom: y + h - thickness
        sub dx, cx
        mov [di + rect_t.y], dx
        call .fill
        mov dx, [si + rect_t.y]         ; left: x, y + thickness, thickness, h - 2 thickness
        add dx, cx
        mov [di + rect_t.y], dx
        mov [di + rect_t.w], cx
        mov dx, [si + rect_t.h]
        sub dx, cx
        sub dx, cx
        mov [di + rect_t.h], dx
        call .fill
        mov bx, [si + rect_t.x]         ; right: x + w - thickness
        add bx, [si + rect_t.w]
        sub bx, cx
        mov [di + rect_t.x], bx
        call .fill
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret
.fill:  push si
        mov si, di
        call draw_fill
        pop si
        ret

; draw_corners: round a rectangle's four corners: paint the pixels outside each quarter circle in the colour behind
; it (draw_corner_cut), clipped.
;   in:  SI = a rect_t (not draw_part), CL = the radius (0 to DRAW_MAX_RADIUS; more counts as DRAW_MAX_RADIUS),
;        AL = the colour behind the rectangle
;   out: nothing
draw_corners:
        push bx
        push cx
        push dx
        push di
        cmp cl, DRAW_MAX_RADIUS
        jbe .radius
        mov cl, DRAW_MAX_RADIUS
.radius:
        xor ch, ch
        mov di, cx
        shl di, 1
        shl di, 1                       ; DRAW_CUT_ROW = 4 bytes a radius
        add di, draw_corner_cut         ; DI = this radius's row of cuts
        mov word [draw_part + rect_t.h], 1
        xor bx, bx                      ; BX = the row from the top (and from the bottom)
.row:   cmp bx, cx
        jae .done
        mov dl, [di + bx]
        xor dh, dh                      ; DX = the pixels this row loses at each end
        test dx, dx
        jz .done
        mov [draw_part + rect_t.w], dx
        push ax
        mov ax, [si + rect_t.y]
        add ax, bx
        mov [draw_part + rect_t.y], ax  ; the top corners' row
        pop ax
        call .ends
        push ax
        mov ax, [si + rect_t.y]
        add ax, [si + rect_t.h]
        dec ax
        sub ax, bx
        mov [draw_part + rect_t.y], ax  ; the bottom corners' row
        pop ax
        call .ends
        inc bx
        jmp .row
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret
.ends:                                  ; the row's DX pixels at the left end and at the right end
        push bx
        push si
        mov bx, [si + rect_t.x]
        mov [draw_part + rect_t.x], bx
        add bx, [si + rect_t.w]
        sub bx, dx
        mov si, draw_part
        call draw_fill
        mov [draw_part + rect_t.x], bx
        call draw_fill
        pop si
        pop bx
        ret

; draw_text: a string in perdiaOS's font, one colour on another, from a pixel position; characters whose cell is
; not wholly inside the clip rectangle are left out. The characters that follow each other inside it are handed to
; the driver as one run of cells (gfx_draw_cells), which programs the VGA once for the run.
;   in:  AX = x (a multiple of 8), BX = y, DS:SI = the string (zero-terminated), DL = the attribute (low 4 bits the
;        foreground, high 4 bits the background, as a terminal cell's)
;   out: AX = the x after the last character
draw_text:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov di, ax                      ; DI = x as the string goes on
        mov cx, 0x7FFF                  ; CX, BP = the first and last x a cell may start at: none when the row of
        xor bp, bp                      ; cells is not wholly inside the clip rectangle's lines
        mov ax, [draw_clip + rect_t.y]
        cmp bx, ax
        jl .rows
        add ax, [draw_clip + rect_t.h]
        sub ax, GFX_GLYPH_LINES
        cmp bx, ax
        jg .rows
        mov cx, [draw_clip + rect_t.x]
        mov bp, cx
        add bp, [draw_clip + rect_t.w]
        sub bp, GFX_GLYPH_WIDTH
.rows:  push dx
        mov ax, GFX_LINE_BYTES
        mul bx
        pop dx
        mov [draw_text_line], ax        ; the offset of scan line y
        xor bx, bx                      ; BX = the bytes of the run gathered in gfx_cells
.char:  lodsb
        test al, al
        jz .end
        cmp di, cx
        jl .outside
        cmp di, bp
        jg .outside
        mov ah, dl
        mov [gfx_cells + bx], ax        ; the character and its attribute: a cell
        inc bx
        inc bx
        add di, GFX_GLYPH_WIDTH
        jmp .char
.outside:
        call .run
        add di, GFX_GLYPH_WIDTH
        jmp .char
.end:   call .run
        mov ax, di
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
.run:                                   ; draw the BX / 2 cells gathered, the last of which ends at x = DI
        test bx, bx
        jz .none
        push cx
        push si
        push di
        mov cx, bx
        shr cx, 1                       ; CX = the cells
        mov ax, bx
        shl ax, 2                       ; their pixels: 8 a cell
        sub di, ax                      ; the first one's x
        shr di, DRAW_BYTE_SHIFT
        add di, [draw_text_line]        ; DI = its top-left byte
        mov si, gfx_cells
        call occ_draw_cells             ; (gfx_draw_cells, less what floating windows above cover)
        pop di
        pop si
        pop cx
        xor bx, bx
.none:  ret

; draw_nearest_colour: the palette colour (0-15) nearest to a 24-bit colour, for configuration files that name
; colours as Hyprland does (rgb(rrggbb)) on a screen of 16. "Nearest" is the smallest sum of the squares of the
; differences of red, green and blue, compared at the DAC's 6 bits (user/wm/theme.inc, theme_palette); a
; colour of the palette itself, as rgb() writes it, comes back as its own number.
;   in:  DL = red, AH = green, AL = blue (0-255 each: DX:AX = 00RRGGBBh, as lib/conf_values.inc gives a colour)
;   out: AL = the colour's palette number
draw_nearest_colour:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov cl, DRAW_DAC_SHIFT
        shr dl, cl                      ; DL = red,
        shr ah, cl
        mov bh, ah                      ; BH = green,
        shr al, cl
        mov bl, al                      ; BL = blue, at 6 bits
        mov si, theme_palette
        xor cx, cx                      ; CL = each colour, CH = the nearest so far
        mov di, 0xFFFF                  ; DI = its distance
.colour:
        mov al, [si]
        sub al, dl
        imul al                         ; AX = the red difference squared (at most 63 x 63)
        mov bp, ax
        mov al, [si + 1]
        sub al, bh
        imul al
        add bp, ax
        mov al, [si + 2]
        sub al, bl
        imul al
        add bp, ax                      ; BP = the distance (at most 3 x 3969)
        cmp bp, di
        jae .next
        mov di, bp
        mov ch, cl
.next:  add si, DRAW_RGB_SIZE
        inc cl
        cmp cl, GFX_PALETTE_SIZE
        jb .colour
        mov al, ch
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
