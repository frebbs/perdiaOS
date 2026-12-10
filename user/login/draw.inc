; user/login/draw.inc: /bin/login's drawing: the VGA in mode 12h, filled boxes, text, small pictures, the pointer.
;
; Job: the few things the login screen draws, on the screen /dev/fb0 gives it (kernel/fs/fb.inc: FBIOMAP gave a
; selector for the VGA's planes, kept in lg_planes, and the right to use the VGA's ports). In mode 12h each byte of
; the planes holds 8 pixels side by side, one bit of each pixel's colour in each of the four planes. Everything here
; is drawn in the VGA's WRITE MODE 3: the colour comes from the graphics controller's SET/RESET register, and the byte
; the CPU writes says WHICH of the byte's 8 pixels take it; the other pixels keep what the VGA's LATCHES hold, which a
; read of that byte has just loaded. So a box's ragged first and last bytes are "read, then write the mask", its
; whole bytes are a REP STOSB of FFh, and a glyph of the font or a row of a picture is written as its own mask, the
; pixels between its strokes left as they were (text with no background of its own). The window server draws the
; same way (user/wm/vga.inc), with more care for speed; the login screen draws little, once.
; THE POINTER is a picture drawn over the screen; what was under it is kept first (lg_ptr_show: the 3 bytes x 19
; scan lines it covers, of each plane, read through the READ MAP SELECT register) and written back (lg_ptr_hide, in
; write mode 0, one plane at a time through the sequencer's MAP MASK) before anything is drawn and when it moves.
; The font is the kernel's (fonts/perdia8x16.txt through tools/mkfont.py: build/font.bin), carried in the program.

LG_SEQ_INDEX        equ 0x3C4           ; the sequencer: its index at 3C4h, the value at 3C5h (an OUT of AX writes both)
LG_SEQ_MAP_MASK     equ 0x02            ;   the planes a write reaches
LG_GC_INDEX         equ 0x3CE           ; the graphics controller, the same way
LG_GC_SET_RESET     equ 0x00            ;   the colour write mode 3 writes
LG_GC_ENABLE        equ 0x01            ;   set/reset's planes in write mode 0 (none, here)
LG_GC_FUNCTION      equ 0x03            ;   0: replace
LG_GC_READ_MAP      equ 0x04            ;   the plane a read gives
LG_GC_MODE          equ 0x05            ;   the write mode (0 or 3, here)
LG_GC_BIT_MASK      equ 0x08            ;   left at FFh
LG_WRITE_MODE0      equ 0x00
LG_WRITE_MODE3      equ 0x03
LG_ALL_PLANES       equ 0x0F
LG_PLANES           equ 4
LG_LINE_BYTES       equ 80              ; a scan line: 640 pixels, 8 to a byte
LG_WIDTH            equ 640
LG_HEIGHT           equ 480
LG_GLYPH_LINES      equ 16              ; a character is 8 x 16 pixels
LG_SOLID            equ 0xFF            ; a fill's pattern: every pixel
LG_PTR_ROWS         equ 19              ; the pointer's picture: 12 x 19 pixels,
LG_PTR_BYTES        equ 3               ;   which cover 3 bytes of a scan line wherever it is
LG_PTR_SAVE         equ LG_PLANES * LG_PTR_ROWS * LG_PTR_BYTES
LG_ART_END          equ 0xFF            ; the colour that ends a picture's layers

; A box: a rectangle of the screen, in pixels.
struc lg_box_t
    .x          resw 1
    .y          resw 1
    .w          resw 1
    .h          resw 1
endstruc

; A picture's layer: the pixels of one colour, 16 wide, as words (bit 15 the leftmost pixel).
struc lg_layer_t
    .colour     resb 1
    .rows       resb 1
    .dx         resw 1                  ; where the layer is in the picture
    .dy         resw 1
    .bits       resw 1
endstruc
%macro LG_LAYER 5                       ; colour, rows, dx, dy, bits
        db %1, %2
        dw %3, %4, %5
%endmacro

        section .rodata
lg_font:
        incbin "font.bin"               ; (build/font.bin: tools/mkfont.py; 256 glyphs of 16 bytes)

        section .bss
lg_planes           resw 1              ; the planes' selector (FBIOMAP)
lg_set_reset        resb 1              ; the colour the VGA's set/reset holds (lg_colour), FFh: not known
lg_fill_left        resb 1              ; lg_fill's first byte's mask,
lg_fill_right       resb 1              ;   its last byte's,
lg_pattern          resb 1              ;   and the pattern ANDed into every byte
lg_fill_middle      resw 1              ;   the whole bytes between them
lg_piece            resb lg_box_t_size  ; a box worked out by a routine (lg_frame, lg_round_fill)
lg_ptr_x            resw 1              ; the pointer's place
lg_ptr_y            resw 1
lg_ptr_shown        resb 1              ; 1 while it is drawn (and lg_ptr_under holds what it covers)
lg_ptr_at           resw 1              ; the byte of its top-left corner
lg_ptr_under        resb LG_PTR_SAVE    ; what it covers: each plane's 19 rows of 3 bytes

        section .text

; lg_vga_rest: the VGA as these routines want it: write mode 3, set/reset on no planes for write mode 0, the
; function "replace", every bit and every plane written.
;   in:  nothing
;   out: nothing
lg_vga_rest:
        pusha
        mov dx, LG_GC_INDEX
        mov ax, LG_GC_FUNCTION          ; (AH = 0: replace)
        out dx, ax
        mov ax, LG_GC_ENABLE
        out dx, ax
        mov ax, (LG_WRITE_MODE3 << 8) | LG_GC_MODE
        out dx, ax
        mov ax, (0xFF << 8) | LG_GC_BIT_MASK
        out dx, ax
        mov dx, LG_SEQ_INDEX
        mov ax, (LG_ALL_PLANES << 8) | LG_SEQ_MAP_MASK
        out dx, ax
        mov byte [lg_set_reset], 0xFF
        popa
        ret

; lg_colour: the colour write mode 3 draws in, programmed only when it changes.
;   in:  AL = the colour (0-15)
;   out: nothing
lg_colour:
        cmp al, [lg_set_reset]
        je .done
        push ax
        push dx
        mov [lg_set_reset], al
        mov ah, al
        mov al, LG_GC_SET_RESET
        mov dx, LG_GC_INDEX
        out dx, ax
        pop dx
        pop ax
.done:  ret

; lg_fill: fill a box with a colour.
;   in:  SI = the box, AL = the colour
;   out: nothing
lg_fill:
        push ax
        mov ah, LG_SOLID
        call lg_fill_pattern
        pop ax
        ret

; lg_fill_pattern: fill a box with a colour where a byte's pattern has its bits (80h: the leftmost pixel of every
; byte), the other pixels kept.
;   in:  SI = the box, AL = the colour, AH = the pattern
;   out: nothing
lg_fill_pattern:
        pusha
        push es
        mov cx, [si + lg_box_t.w]
        mov bp, [si + lg_box_t.h]
        test cx, cx
        jz .empty
        test bp, bp
        jnz .box
.empty: jmp .done
.box:   call lg_colour
        mov [lg_pattern], ah
        mov bx, [si + lg_box_t.x]
        add cx, bx
        dec cx                          ; CX = the last pixel's x
        mov dl, 0xFF
        push cx
        mov cl, bl
        and cl, 7
        shr dl, cl
        mov [lg_fill_left], dl          ; the first byte: from x's pixel on
        pop cx
        mov dl, 0xFF
        push cx
        and cl, 7
        xor cl, 7
        shl dl, cl
        mov [lg_fill_right], dl         ; the last byte: up to the last pixel
        pop cx
        shr bx, 3                       ; BX = the first byte's column
        shr cx, 3                       ; CX = the last's
        sub cx, bx
        jnz .wide
        mov al, [lg_fill_left]          ; one byte: both masks
        and [lg_fill_right], al
        mov byte [lg_fill_left], 0
        inc cx                          ; (the last byte is the first)
.wide:  dec cx
        mov [lg_fill_middle], cx
        mov ax, [si + lg_box_t.y]
        mov dx, LG_LINE_BYTES
        mul dx
        add ax, bx
        mov di, ax                      ; DI = the box's first byte
        mov es, [lg_planes]
.row:   push di
        mov al, [lg_fill_left]
        cmp byte [lg_fill_left], 0      ; (a box of one byte has only its "last")
        je .middle
        and al, [lg_pattern]
        mov ah, [es:di]                 ; (loads the latches: the pixels left out keep their colour)
        stosb
.middle:
        mov cx, [lg_fill_middle]
        jcxz .last
        mov al, [lg_pattern]
        cmp al, LG_SOLID
        jne .some
        rep stosb                       ; whole bytes: no latches needed
        jmp .last
.some:  mov ah, [es:di]
        stosb
        loop .some
.last:  mov al, [lg_fill_right]
        and al, [lg_pattern]
        mov ah, [es:di]
        stosb
        pop di
        add di, LG_LINE_BYTES
        dec bp
        jnz .row
.done:  pop es
        popa
        ret

; lg_fill_at: fill a box given in registers.
;   in:  AX = x, BX = y, CX = the width, DX = the height, BP = the colour (its low byte)
;   out: nothing
lg_fill_at:
        push si
        mov si, lg_piece
        mov [si + lg_box_t.x], ax
        mov [si + lg_box_t.y], bx
        mov [si + lg_box_t.w], cx
        mov [si + lg_box_t.h], dx
        push ax
        mov ax, bp
        call lg_fill
        pop ax
        pop si
        ret

; lg_round_fill: fill a box with its corners rounded (two pixels cut at each, as a radius of about 2).
;   in:  SI = the box, AL = the colour
;   out: nothing
lg_round_fill:
        pusha
        xor ah, ah
        mov bp, ax                      ; BP = the colour
        mov ax, [si + lg_box_t.x]
        mov bx, [si + lg_box_t.y]
        mov cx, [si + lg_box_t.w]
        mov dx, [si + lg_box_t.h]
        push dx
        add bx, 2
        sub dx, 4
        call lg_fill_at                 ; the middle rows, whole
        pop dx
        mov bx, [si + lg_box_t.y]
        add bx, dx
        sub bx, 2                       ; BX = the next to last row
        mov dx, 1
        inc ax
        sub cx, 2
        call lg_fill_at                 ; the next to last row less a pixel each side,
        mov bx, [si + lg_box_t.y]
        inc bx
        call lg_fill_at                 ; the second row,
        inc ax
        sub cx, 2
        dec bx
        call lg_fill_at                 ; the first row less two each side,
        add bx, [si + lg_box_t.h]
        dec bx
        call lg_fill_at                 ; and the last
        popa
        ret

; lg_round_frame: a box's outline one pixel wide, its corners rounded as lg_round_fill's are.
;   in:  SI = the box, AL = the colour
;   out: nothing
lg_round_frame:
        pusha
        xor ah, ah
        mov bp, ax
        mov ax, [si + lg_box_t.x]
        mov bx, [si + lg_box_t.y]
        mov cx, [si + lg_box_t.w]
        mov dx, [si + lg_box_t.h]
        mov di, ax
        add di, cx
        dec di                          ; DI = the right edge's x
        push dx
        add bx, 2
        sub dx, 4
        mov cx, 1
        call lg_fill_at                 ; the left edge,
        mov ax, di
        call lg_fill_at                 ; the right edge
        pop dx
        mov ax, [si + lg_box_t.x]
        add ax, 2
        mov cx, [si + lg_box_t.w]
        sub cx, 4
        mov bx, [si + lg_box_t.y]
        mov dx, 1
        call lg_fill_at                 ; the top,
        add bx, [si + lg_box_t.h]
        dec bx
        call lg_fill_at                 ; the bottom,
        mov cx, 1                       ; and a pixel at each corner, between the edges
        dec bx
        dec ax
        call lg_fill_at
        mov ax, di
        dec ax
        call lg_fill_at
        mov bx, [si + lg_box_t.y]
        inc bx
        call lg_fill_at
        mov ax, [si + lg_box_t.x]
        inc ax
        call lg_fill_at
        popa
        ret

; lg_text: a zero-terminated string in the font, its pixels in one colour, the others kept; cut at the screen's
; right edge.
;   in:  SI = the string, AX = x (a multiple of 8: a glyph is one byte of each scan line), BX = y, DL = the colour
;   out: nothing
lg_text:
        pusha
        push es
        mov cx, ax
        shr cx, 3                       ; CX = the column
        mov al, dl
        call lg_colour
        mov ax, LG_LINE_BYTES
        mul bx
        add ax, cx
        mov di, ax                      ; DI = the first glyph's top byte
        mov es, [lg_planes]
.char:  lodsb
        test al, al
        jz .done
        cmp cx, LG_LINE_BYTES
        jae .done
        xor ah, ah
        shl ax, 4
        add ax, lg_font
        mov bx, ax                      ; BX = the glyph's 16 bytes
        push di
        mov dx, LG_GLYPH_LINES
.line:  mov al, [es:di]                 ; (the latches)
        mov al, [bx]
        stosb
        inc bx
        add di, LG_LINE_BYTES - 1
        dec dx
        jnz .line
        pop di
        inc di
        inc cx
        jmp .char
.done:  pop es
        popa
        ret

; lg_art: a picture of layers (lg_layer_t records, LG_ART_END after the last), each drawn by lg_bitmap.
;   in:  SI = the picture, AX = x, BX = y
;   out: nothing
lg_art:
        pusha
.layer: mov dl, [si + lg_layer_t.colour]
        cmp dl, LG_ART_END
        je .done
        push ax
        push bx
        push si
        add ax, [si + lg_layer_t.dx]
        add bx, [si + lg_layer_t.dy]
        mov cl, [si + lg_layer_t.rows]
        xor ch, ch
        mov si, [si + lg_layer_t.bits]
        call lg_bitmap
        pop si
        pop bx
        pop ax
        add si, lg_layer_t_size
        jmp .layer
.done:  popa
        ret

; lg_bitmap: rows 16 pixels wide in one colour, at any x (each row shifted across the 3 bytes it may touch); bytes
; past the right edge and rows past the bottom are left out.
;   in:  SI = the rows (words, bit 15 the leftmost pixel), CX = how many, AX = x, BX = y, DL = the colour
;   out: nothing
lg_bitmap:
        pusha
        push es
        push ax
        mov al, dl
        call lg_colour
        pop ax
        mov bp, ax
        and bp, 7                       ; BP = the shift
        shr ax, 3
        mov dx, ax                      ; DX = the first byte's column
        push dx
        mov ax, LG_LINE_BYTES
        mul bx
        pop dx
        add ax, dx
        mov di, ax
        mov es, [lg_planes]
.row:   cmp bx, LG_HEIGHT
        jae .done
        push cx
        lodsw                           ; AX = the row
        mov cx, bp                      ; CL = the shift, CH = the row's third byte once shifted
        jcxz .shifted
.shift: shr ax, 1
        rcr ch, 1
        dec cl
        jnz .shift
.shifted:
        push di
        push dx
        xchg al, ah                     ; AL = the first byte, AH = the second
        call .put
        mov al, ah
        call .put
        mov al, ch
        call .put
        pop dx
        pop di
        add di, LG_LINE_BYTES
        inc bx
        pop cx
        loop .row
.done:  pop es
        popa
        ret
.put:                                   ; AL to [ES:DI] as a mask, unless empty or past the edge; DI, DX on
        cmp dx, LG_LINE_BYTES
        jae .next
        test al, al
        jz .next
        push ax
        mov ah, [es:di]                 ; (the latches)
        mov [es:di], al
        pop ax
.next:  inc di
        inc dx
        ret

; lg_ptr_show: draw the pointer at lg_ptr_x, lg_ptr_y, keeping what it covers (nothing when it is shown already).
; Rows below the screen's last are kept and drawn too: they are video memory past the picture (the planes' 64 KB
; hold 480 lines of 80 bytes and more), never shown; bytes past the right edge would be the next line's, and are not.
;   in:  nothing
;   out: nothing
lg_ptr_show:
        cmp byte [lg_ptr_shown], 0
        jne .done
        pusha
        push es
        mov ax, LG_LINE_BYTES
        mul word [lg_ptr_y]
        mov bx, [lg_ptr_x]
        shr bx, 3
        add ax, bx
        mov [lg_ptr_at], ax
        mov es, [lg_planes]
        mov di, lg_ptr_under
        xor ah, ah                      ; AH = the plane
.plane: mov al, LG_GC_READ_MAP
        mov dx, LG_GC_INDEX
        out dx, ax                      ; a read gives this plane's byte
        mov si, [lg_ptr_at]
        mov bx, LG_PTR_ROWS
.row:   push si
        mov cx, LG_PTR_BYTES
.byte:  mov al, [es:si]
        mov [di], al
        inc si
        inc di
        loop .byte
        pop si
        add si, LG_LINE_BYTES
        dec bx
        jnz .row
        inc ah
        cmp ah, LG_PLANES
        jb .plane
        pop es
        mov ax, [lg_ptr_x]
        mov bx, [lg_ptr_y]
        mov si, lg_arrow
        call lg_art
        mov byte [lg_ptr_shown], 1
        popa
.done:  ret

; lg_ptr_hide: put back what the pointer covers (nothing when it is not shown).
;   in:  nothing
;   out: nothing
lg_ptr_hide:
        cmp byte [lg_ptr_shown], 0
        je .done
        pusha
        push es
        mov byte [lg_ptr_shown], 0
        mov dx, LG_GC_INDEX
        mov ax, (LG_WRITE_MODE0 << 8) | LG_GC_MODE
        out dx, ax                      ; write mode 0: the CPU's byte, to the planes the map mask names
        mov es, [lg_planes]
        mov si, lg_ptr_under
        mov ah, 1                       ; AH = the plane's bit in the map mask
.plane: mov al, LG_SEQ_MAP_MASK
        mov dx, LG_SEQ_INDEX
        out dx, ax
        mov di, [lg_ptr_at]
        mov bx, LG_PTR_ROWS
.row:   push di
        mov cx, [lg_ptr_x]
        shr cx, 3                       ; CX = the byte's column
        mov dx, LG_PTR_BYTES
.byte:  cmp cx, LG_LINE_BYTES
        jae .skip
        mov al, [si]
        mov [es:di], al
.skip:  inc si
        inc di
        inc cx
        dec dx
        jnz .byte
        pop di
        add di, LG_LINE_BYTES
        dec bx
        jnz .row
        shl ah, 1
        cmp ah, 1 << LG_PLANES
        jb .plane
        pop es
        call lg_vga_rest                ; (write mode 3 and every plane again)
        popa
.done:  ret
