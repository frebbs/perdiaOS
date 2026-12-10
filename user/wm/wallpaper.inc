; user/wm/wallpaper.inc: the wallpaper behind the windows: two colours dithered into a gradient, painted fast.
;
; Job: paint what is behind the windows and the bar. The screen has 16 colours, so a smooth change from one colour to
; another is made by DITHERING: mixing pixels of the two, more of the second as the share grows, in a pattern fine
; enough that the eye sees a shade between them. The pattern is Bayer's ORDERED DITHER (1973): an 8 x 8 matrix holds
; the numbers 0-63, arranged so that any run of them is spread as evenly as can be; a pixel at (x, y) takes the
; second colour when the matrix's number at (x MOD 8, y MOD 8) is below the LEVEL wanted there (0: none of the second
; colour, 64: all of it). The level depends only on the scan line:
;       solid       the first colour alone (misc:background_color);
;       gradient    from wallpaper:top per cent of the second colour (wallpaper:color) on the first scan line to
;                   wallpaper:bottom per cent on the last;
;       pattern     wallpaper:top per cent everywhere.
;
; WHY IT IS AS FAST AS ONE COLOUR. The matrix is 8 pixels wide and a byte of a plane is 8 pixels, so a whole scan
; line of wallpaper is ONE BYTE repeated: wp_rows keeps that byte for each of the 480 lines (worked out once, when the
; settings change). And the two colours differ only in some planes: with the default colours, 0 and 8, in plane 3
; alone. So the VGA does the rest (user/wm/vga.inc explains the registers): SET/RESET fills the planes where the two
; colours agree with their common bit, whatever is written, and the byte written goes to the planes where the
; second colour has a 1 and the first a 0: REP STOSW paints all four planes of 16 pixels with each write, exactly
; what a fill in one colour costs. Only a pair of colours where the first has a 1 and the second a 0 in some plane
; needs a second pass, for those planes, with the pattern inverted (as a glyph does). A rectangle's first and last
; bytes, where it does not start or end on a byte, go through the BIT MASK, a column each, so the register is
; written twice a rectangle and not twice a line. The write mode, the set/reset colour and its enable go through
; the driver's cache (user/wm/vga.inc: gfx_set_mode and the others), as every drawing routine's do, and the bit mask
; and the map mask are left as the driver keeps them (FFh, every plane): so wallpaper painted piece by piece (the
; gaps between windows, a pill's corners) programs the VGA once, not once a piece.
;
; Decided 2026-12-07 (measured in QEMU with -icount shift=8, about a 286's speed): painting with set/reset beats
; keeping a period of the pattern in video memory off the screen and copying it through the latches (write mode 1):
; a latch copy reads and writes each byte (two bus cycles), a set/reset fill only writes it, and the pattern here is
; one byte a line, so there is nothing a copy would save. docs/GUI.md, "The wallpaper", has the numbers.
;
; The wallpaper is anchored to the screen: a pixel's colour depends on where it is, never on the rectangle asked
; for, so any part can be painted again and fits what is round it. THE HOOK: the drawing library's draw_fill
; (user/wm/draw.inc) paints the wallpaper, clipped, when it is given the colour DRAW_WALLPAPER, which is what
; wm_background holds unless the wallpaper is solid: so "fill this rectangle with the background" and "round these
; corners with the background" (user/wm/paint.inc) paint the wallpaper with no code of their own, and
; wallpaper_paint is the same thing by its name.

DRAW_WALLPAPER      equ 0x80            ; a "colour" for draw_fill and draw_corners: the wallpaper
WP_MATRIX           equ 8               ; the dither matrix is 8 x 8
WP_LEVELS           equ 64              ; its numbers: a level of 64 is all the second colour
WP_PERCENT          equ 100
WP_LAST_LINE        equ GFX_HEIGHT - 1

        section .rodata
; Bayer's 8 x 8 matrix: each quarter is the 4 x 4 matrix times 4, plus 0, 2, 3, 1; and so on down to 2 x 2.
wp_bayer            db  0, 32,  8, 40,  2, 34, 10, 42
                    db 48, 16, 56, 24, 50, 18, 58, 26
                    db 12, 44,  4, 36, 14, 46,  6, 38
                    db 60, 28, 52, 20, 62, 30, 54, 22
                    db  3, 35, 11, 43,  1, 33,  9, 41
                    db 51, 19, 59, 27, 49, 17, 57, 25
                    db 15, 47,  7, 39, 13, 45,  5, 37
                    db 63, 31, 55, 23, 61, 29, 53, 21

        section .bss
wm_background       resb 1              ; what is behind the windows: a colour (solid), or DRAW_WALLPAPER
wp_stale            resb 1              ; 1: wp_rows must be worked out again before the next paint
wp_same             resb 1              ; the planes where the two colours have the same bit (set/reset fills them),
wp_inverted         resb 1              ;   and those where the first has a 1 and the second a 0 (the second pass)
wp_xor              resb 1              ; the pass: 0, or FFh to write the pattern inverted
wp_masked           resb 1              ; 1 while the bit mask register is not FFh (a column is being painted)
wp_mask_first       resb 1              ; the rectangle being painted: the masks of each line's first and last byte,
wp_mask_last        resb 1
wp_start            resw 1              ;   its top-left byte in the planes,
wp_bytes            resw 1              ;   its width in bytes and its height in scan lines,
wp_lines            resw 1
wp_row              resw 1              ;   and its first line's place in wp_rows
wp_rows             resb GFX_HEIGHT     ; each scan line's 8 pixels: a 1 is the second colour

        section .text

; wallpaper_setup: take the wallpaper's settings (user/wm/config.inc: wm_wp_base, wm_wp_colour, wm_wp_top,
; wm_wp_bottom; conf_wm_wallpaper, its kind): say what wm_background is and which planes the two colours share;
; the lines' patterns are worked out before the next paint.
;   in:  nothing
;   out: nothing
wallpaper_setup:
        push ax
        mov al, [wm_wp_base]
        cmp byte [conf_wm_wallpaper], CONF_WM_WP_SOLID
        je .set
        mov ah, [wm_wp_colour]
        cmp al, ah
        je .set                         ; the same colour twice: solid
        xor ah, al
        not ah
        and ah, ALL_PLANES
        mov [wp_same], ah
        mov ah, [wm_wp_colour]
        not ah
        and ah, al
        mov [wp_inverted], ah
        mov byte [wp_stale], 1
        mov al, DRAW_WALLPAPER
.set:   mov [wm_background], al
        pop ax
        ret

; wallpaper_build: work out wp_rows: for each scan line its level (the file's header) and, from the matrix's row for
; that line, the byte of its 8 pixels.
;   in:  nothing
;   out: nothing
wallpaper_build:
        pusha
        mov al, [wm_wp_top]
        call .level
        mov si, ax                      ; SI = the level on the first line
        mov di, ax                      ; DI = the level on the last
        cmp byte [conf_wm_wallpaper], CONF_WM_WP_PATTERN
        je .levels
        mov al, [wm_wp_bottom]
        call .level
        mov di, ax
.levels:
        sub di, si                      ; DI = how much the level changes down the screen (signed)
        xor cx, cx                      ; CX = the scan line
.line:  mov ax, di
        imul cx                         ; (at most 64 x 479: it fits AX)
        cwd
        mov bx, WP_LAST_LINE
        idiv bx
        add ax, si                      ; AL = this line's level, 0-64
        mov bx, cx
        and bx, WP_MATRIX - 1
        shl bx, 3                       ; BX = the matrix's row for this line
        mov dx, WP_MATRIX               ; DL = the pixels to go, DH = the byte so far
.pixel: cmp [wp_bayer + bx], al         ; carry: the matrix's number is below the level
        rcl dh, 1                       ; the leftmost pixel first: it ends in bit 7
        inc bx
        dec dl
        jnz .pixel
        mov bx, cx
        mov [wp_rows + bx], dh
        inc cx
        cmp cx, GFX_HEIGHT
        jb .line
        mov byte [wp_stale], 0
        popa
        ret
.level:                                 ; AL = a share in per cent -> AX = the level, 0-64
        mov ah, WP_LEVELS
        mul ah
        mov bl, WP_PERCENT
        div bl
        xor ah, ah
        ret

; wallpaper_paint: paint the wallpaper inside a rectangle (clipped to the clip rectangle, as everything drawn is).
;   in:  SI = a rect_t
;   out: nothing
wallpaper_paint:
        PROF_BEGIN PROF_WALL
        push ax
        mov al, [wm_background]
        call draw_fill
        pop ax
        PROF_END PROF_WALL
        ret

; wallpaper_fill: draw_fill's work when the colour is DRAW_WALLPAPER: the dithered pattern in a clipped rectangle
; (the file's header).
;   in:  draw_x0, draw_x1, draw_y0, draw_y1 = the rectangle (clipped, not empty)
;   out: nothing
wallpaper_fill:
        pusha
        push es
        cmp byte [wp_stale], 0
        je .built
        call wallpaper_build
.built: mov byte [wp_masked], 0
        mov es, [vga_planes]
        mov ax, [draw_y0]
        mov bx, ax
        add bx, wp_rows
        mov [wp_row], bx
        mov dx, [draw_y1]
        sub dx, ax
        mov [wp_lines], dx
        mov cx, GFX_LINE_BYTES
        mul cx                          ; AX = the first scan line's offset
        mov di, [draw_x0]
        mov cx, di
        and cl, 7
        mov bl, 0xFF
        shr bl, cl
        mov [wp_mask_first], bl         ; the first byte: that pixel's bit and those after it
        mov bx, [draw_x1]
        dec bx                          ; the last pixel
        mov cl, bl
        and cl, 7
        mov ch, 0x80
        sar ch, cl
        mov [wp_mask_last], ch          ; the last byte: bit 7 down to that pixel's bit
        mov cl, DRAW_BYTE_SHIFT
        shr di, cl
        shr bx, cl
        sub bx, di
        inc bx
        mov [wp_bytes], bx
        add di, ax
        mov [wp_start], di
        mov ah, GC_MODE_WRITE0          ; (the driver's cached registers: written only when they change)
        call gfx_set_mode
        mov ah, [wm_wp_base]
        call gfx_set_colour             ; where the two colours agree: their common bit, whatever is written
        mov ah, [wp_same]
        call gfx_set_enable
        cmp byte [wp_inverted], 0
        je .first                       ; (one pass: every plane, as the map mask is left)
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, [wp_inverted]
        not ah
        and ah, ALL_PLANES
        out dx, ax                      ; the first pass: every plane but those of the second
.first: mov byte [wp_xor], 0
        call .pass
        cmp byte [wp_inverted], 0
        je .done
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, [wp_inverted]
        out dx, ax                      ; the second: only those, with the pattern inverted
        xor ah, ah
        call gfx_set_enable             ; (no set/reset)
        mov byte [wp_xor], 0xFF
        call .pass
        mov dx, VGA_SEQ_INDEX
        mov ax, (ALL_PLANES << 8) | SEQ_MAP_MASK
        out dx, ax                      ; every plane again, as the driver's routines expect
.done:  cmp byte [wp_masked], 0
        je .rested
        mov al, 0xFF
        call .bit_mask                  ; and every bit (user/wm/vga.inc: the bit mask is FFh between routines)
.rested:
        pop es
        popa
        ret
.pass:                                  ; the rectangle's bytes, each line's pattern XORed with wp_xor
        mov di, [wp_start]
        mov cx, [wp_bytes]
        mov al, [wp_mask_first]
        cmp cx, 1
        jne .wide
        and al, [wp_mask_last]          ; one byte wide: both masks at once
        jmp .column
.wide:  cmp al, 0xFF
        je .last
        call .column                    ; a first byte that is not whole: a column through the bit mask
        inc di
        dec cx
.last:  mov al, [wp_mask_last]
        cmp al, 0xFF
        je .whole
        push di
        add di, cx
        dec di
        call .column                    ; and a last byte
        pop di
        dec cx
.whole: jcxz .passed
        cmp byte [wp_masked], 0
        je .run
        mov al, 0xFF
        call .bit_mask
.run:   PROF_VIDEO PROF_WRITES, cx, word [wp_lines]
        mov si, [wp_row]
        mov dx, [wp_lines]
        mov bx, GFX_LINE_BYTES
        sub bx, cx                      ; from the end of one line's run to the start of the next
.line:  lodsb
        xor al, [wp_xor]
        mov ah, al
        push cx
        shr cx, 1
        rep stosw                       ; 16 pixels of all four planes a write
        adc cx, cx
        rep stosb                       ; (and an odd byte)
        pop cx
        add di, bx
        dec dx
        jnz .line
.passed:
        ret
.column:                                ; one byte on each line from DI, through the mask AL; DI and CX kept
        push cx
        push di
        call .bit_mask
        PROF_VIDEO PROF_COPIES, word [wp_lines], 1
        mov si, [wp_row]
        mov cx, [wp_lines]
.byte:  lodsb
        xor al, [wp_xor]
        mov ah, [es:di]                 ; the read loads the latches...
        mov [es:di], al                 ; ...and the write changes only the pixels the mask lets through
        add di, GFX_LINE_BYTES
        loop .byte
        pop di
        pop cx
        ret
.bit_mask:                              ; the bit mask register := AL (wp_masked: 1 while it is not FFh)
        push ax
        push dx
        mov byte [wp_masked], 0
        cmp al, 0xFF
        je .set
        mov byte [wp_masked], 1
.set:   mov ah, al
        mov al, GC_BIT_MASK
        mov dx, VGA_GC_INDEX
        out dx, ax
        pop dx
        pop ax
        ret
