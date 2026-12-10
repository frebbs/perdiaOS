; user/wm/vga.inc: the VGA in mode 12h, as the window server drives it: glyphs, fills, boxes, the cursor's XOR.
;
; Job: the window server's graphics driver (docs/GUI.md). The server owns the screen through /dev/fb0
; (kernel/fs/fb.inc): FBIOMAP gave it a selector for the VGA's four planes (A0000h, 64 KB; kept in vga_planes) and
; the right to use the VGA's ports (IOPL 3), so it programs the registers itself, as an X server did. These routines
; are the kernel's own (kernel/drivers/vga_gfx.inc), lifted: in mode 12h every byte of the planes holds 8 pixels of
; one plane (bit 0 of a colour in plane 0, and so on); the SEQUENCER's map mask says which planes a write reaches, and
; the GRAPHICS CONTROLLER how the written byte is combined into them: set/reset (every pixel of the byte from one
; colour), the bit mask (which pixels of the byte change), write mode 1 (copy a byte of all four planes through the
; latches), XOR.
;
; EVERY LAST DROP (docs/GUI.md, "Speed"). On a 286 a write to a VGA register costs about as much as a write to video
; memory, so the registers are programmed as seldom as the picture allows:
;   - FILLS use WRITE MODE 3: every pixel written takes the set/reset colour, and the byte the CPU writes, ANDed with
;     the bit mask register (left at FFh for good), says WHICH pixels of the byte change. So a rectangle's ragged first
;     and last bytes need no register write at all, only their mask as the data (after a read that loads the
;     latches), and the whole bytes between them are one REP STOSW of FFFFh. A line or an ellipse, drawn as hundreds
;     of short runs in one colour, programs the VGA once.
;   - TEXT uses WRITE MODE 0 with set/reset on the planes where the cell's two colours agree: the glyph's byte goes
;     straight to the other planes, so a cell is drawn OPAQUE (ink and paper) in ONE pass of 16 writes for every
;     attribute whose paper has no bit its ink lacks (all the common ones: anything on black, white on anything);
;     the others take a second pass. A run of blank cells in such an attribute is a REP STOSB of zeros a scan line.
;     gfx_draw_cells draws a whole row of cells in one call and programs the VGA only when the attribute changes.
;   - COPIES (a terminal scrolling) use WRITE MODE 1 and REP MOVSB, whole bytes: the latches carry all four planes.
;   - The write mode, the set/reset colour and its enable are CACHED (gfx_cache): a routine asks for the state it
;     needs (gfx_set_mode, gfx_set_colour, gfx_set_enable) and a register is written only when it changes. The other
;     registers have one value for good (bit mask FFh) or are put back by the routine that moves them (the map mask
;     after a two-pass glyph, the function after the cursor's XOR).
; Decided 2026-12-07: no glyph cache in off-screen video memory. A latch copy of a cached glyph costs 16 reads and 16
; writes of video memory a cell; drawing it from the font in the server's own memory costs 16 writes (one pass), so
; the cache would double the bus traffic for every common attribute and only break even on the two-pass ones.
; The kernel puts the VGA in its RESTING state itself when it takes the screen back (kernel/fs/fb.inc, fb_hand_back)
; and before it gives it (fb_activate); gfx_rest does the same here and makes the cache match, when the server gets
; the screen (FB_EV_ACQUIRE).
;
; The measuring server counts the bytes of video memory each routine reads and writes (PROF_VIDEO: user/wm/prof.inc).
; The palette is the theme's (user/wm/theme.inc: the kernel's colours unless a configuration changes them). The font
; is the kernel's, built from fonts/perdia8x16.txt by tools/mkfont.py: 256 glyphs of 16 bytes, included in the server's
; constants.

VGA_SEQ_INDEX       equ 0x3C4           ; sequencer: index at 3C4h, value at 3C5h (an OUT of AX writes both)
VGA_GC_INDEX        equ 0x3CE           ; graphics controller, the same way
SEQ_MAP_MASK        equ 0x02
GC_SET_RESET        equ 0x00            ; graphics controller registers
GC_ENABLE_SET_RESET equ 0x01
GC_FUNCTION         equ 0x03
GC_FUNCTION_XOR     equ 0x18            ; register 03h: XOR with the latches (bits 3-4 = 11b), no rotation
GC_MODE             equ 0x05            ; bits 0-1: the write mode
GC_MODE_WRITE0      equ 0x00            ; write mode 0: the CPU's byte, or set/reset where it is enabled
GC_MODE_WRITE1      equ 0x01            ; write mode 1: each write stores the latches (a copy of what a read loaded)
GC_MODE_WRITE3      equ 0x03            ; write mode 3: the set/reset colour, where the CPU's byte AND the bit mask has a 1
GC_BIT_MASK         equ 0x08            ; a 0 bit keeps that pixel as the latches hold it
ALL_PLANES          equ 0x0F
GFX_LINE_BYTES      equ 80              ; one scan line: 640 pixels, 8 to a byte
GFX_GLYPH_LINES     equ 16              ; a character cell is 8 x 16 pixels
GFX_ROW_BYTES       equ GFX_LINE_BYTES * GFX_GLYPH_LINES     ; 1280: one text row
GFX_TEXT_ROWS       equ 30              ; 480 / 16
GFX_WIDTH           equ GFX_LINE_BYTES * 8               ; 640 pixels
GFX_HEIGHT          equ GFX_TEXT_ROWS * GFX_GLYPH_LINES  ; 480 scan lines
GFX_UNDERLINE       equ 14              ; the cursor is scan lines 14 and 15 of its cell
GFX_PALETTE_SIZE    equ 16

        section .rodata
gfx_font:
        incbin "font.bin"               ; (build/font.bin: tools/mkfont.py)

        section .bss
vga_planes          resw 1              ; the planes' selector (FBIOMAP)
gfx_cells           resb GFX_LINE_BYTES * 2 ; a row of cells on its way to gfx_draw_cells (the terminals, draw_text)

        section .data
; What the VGA's registers hold now, so that a routine programs only what must change.
gfx_cache:
gfx_c_mode          db 0                ; the write mode (graphics controller register 05h)
gfx_c_colour        db 0                ; set/reset (00h)
gfx_c_enable        db 0                ; enable set/reset (01h)

        section .text

; gfx_rest: put the graphics controller and the map mask in their resting state (replace, no set/reset, write mode
; 0, all bits and planes) and the cache with them: when the server gets the screen, and before it gives it back.
;   in:  nothing
;   out: nothing
gfx_rest:
        push ax
        push dx
        mov dx, VGA_GC_INDEX
        mov ax, GC_FUNCTION             ; (AH = 0: replace)
        out dx, ax
        mov ax, GC_SET_RESET
        out dx, ax
        mov ax, GC_ENABLE_SET_RESET
        out dx, ax
        mov ax, GC_MODE                 ; (AH = 0: write mode 0)
        out dx, ax
        mov ax, (0xFF << 8) | GC_BIT_MASK
        out dx, ax
        mov dx, VGA_SEQ_INDEX
        mov ax, (ALL_PLANES << 8) | SEQ_MAP_MASK
        out dx, ax
        xor ax, ax
        mov [gfx_c_mode], ax            ; (and gfx_c_colour)
        mov [gfx_c_enable], al
        pop dx
        pop ax
        ret

; gfx_set_mode: the write mode, programmed only when it is another than the VGA has.
;   in:  AH = the mode (GC_MODE_WRITE*); DS = the server's data
;   out: nothing; AL and DX changed
gfx_set_mode:
        cmp ah, [gfx_c_mode]
        je .done
        mov [gfx_c_mode], ah
        mov al, GC_MODE
        mov dx, VGA_GC_INDEX
        out dx, ax
.done:  ret

; gfx_set_colour: the set/reset colour, programmed only when it changes.
;   in:  AH = the colour (0-15)
;   out: nothing; AL and DX changed
gfx_set_colour:
        cmp ah, [gfx_c_colour]
        je .done
        mov [gfx_c_colour], ah
        mov al, GC_SET_RESET
        mov dx, VGA_GC_INDEX
        out dx, ax
.done:  ret

; gfx_set_enable: the planes that take the set/reset colour in write mode 0, programmed only when they change.
;   in:  AH = the planes (bit n for plane n)
;   out: nothing; AL and DX changed
gfx_set_enable:
        cmp ah, [gfx_c_enable]
        je .done
        mov [gfx_c_enable], ah
        mov al, GC_ENABLE_SET_RESET
        mov dx, VGA_GC_INDEX
        out dx, ax
.done:  ret

; gfx_draw_cells: draw a run of character cells side by side, each a glyph of the font in one colour on another,
; opaque (the file's header, "TEXT"). The VGA is programmed when the attribute changes, not for every cell; a run
; of blanks is filled a scan line at a time.
;   in:  SI = the cells (two bytes each: the character, then its attribute: low 4 bits the foreground, high 4 bits
;        the background), CX = how many (1 or more), DI = the offset in the planes of the first cell's top-left byte
;   out: nothing
gfx_draw_cells:
        call cur_guard_cells            ; (the pointer's arrow off, when the cells are under it: user/wm/cursor.inc)
        PROF_VIDEO PROF_WRITES, cx, GFX_GLYPH_LINES     ; (the measuring server: user/wm/prof.inc)
        pusha
        push es
        mov es, [vga_planes]
        mov bp, cx                      ; BP = the cells left
        mov ah, GC_MODE_WRITE0
        call gfx_set_mode
        mov bh, [si + 1]
        call gfx_program                ; BH = the attribute programmed, BL = its second pass's planes (0: none)
.cell:  lodsw                           ; AL = the character, AH = its attribute
        cmp ah, bh
        je .same
        mov bh, ah
        push ax
        call gfx_program
        pop ax
.same:  test bl, bl
        jnz .two
        cmp al, ' '
        je .blank
        xor ah, ah
        shl ax, 4
        add ax, gfx_font
        xchg ax, si                     ; SI = the glyph's 16 bytes, AX = the cells
%rep GFX_GLYPH_LINES - 1
        movsb                           ; a scan line of the glyph: the font's byte to the planes
        add di, GFX_LINE_BYTES - 1
%endrep
        movsb
        sub di, (GFX_GLYPH_LINES - 1) * GFX_LINE_BYTES  ; the next cell's top
        mov si, ax
        dec bp
        jnz .cell
        jmp .done
.blank: mov cx, 1                       ; CX = the blanks in this attribute that follow each other
.more:  cmp cx, bp
        je .run
        mov ax, [si]
        cmp al, ' '
        jne .run
        cmp ah, bh
        jne .run
        inc si
        inc si
        inc cx
        jmp .more
.run:   sub bp, cx
        push bx
        mov bx, GFX_LINE_BYTES
        sub bx, cx                      ; BX = from the run's end on one scan line to its start on the next
        mov dx, cx
        xor al, al                      ; no ink: the planes where the colours differ get the paper's 0
        mov ah, GFX_GLYPH_LINES
.line:  mov cx, dx
        rep stosb
        add di, bx
        dec ah
        jnz .line
        pop bx
        sub di, GFX_ROW_BYTES
        add di, dx                      ; the cell after the run
        test bp, bp
        jnz .cell
        jmp .done
.two:   PROF_VIDEO PROF_WRITES, GFX_GLYPH_LINES, 1
        push si                         ; an attribute whose paper has a bit its ink lacks: two passes
        xor ah, ah
        shl ax, 4
        add ax, gfx_font
        mov si, ax
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, bl
        not ah
        and ah, ALL_PLANES
        out dx, ax                      ; first every plane but those, as in one pass
        push si
        push di
        mov cx, GFX_GLYPH_LINES
.pass1: movsb
        add di, GFX_LINE_BYTES - 1
        loop .pass1
        pop di
        pop si
        mov al, SEQ_MAP_MASK
        mov ah, bl
        out dx, ax                      ; then only those, with the glyph inverted and no set/reset
        xor ah, ah
        call gfx_set_enable
        mov cx, GFX_GLYPH_LINES
.pass2: lodsb
        not al
        stosb
        add di, GFX_LINE_BYTES - 1
        loop .pass2
        mov dx, VGA_SEQ_INDEX
        mov ax, (ALL_PLANES << 8) | SEQ_MAP_MASK
        out dx, ax
        sub di, GFX_ROW_BYTES - 1       ; the next cell's top
        call gfx_program                ; (the set/reset planes again, for the next cell)
        pop si
        dec bp
        jnz .cell
.done:  pop es
        popa
        ret

; gfx_program: program the VGA (in write mode 0) to draw glyph bytes in an attribute's two colours: set/reset the
; foreground on the planes where the two colours agree (the file's header, "TEXT").
;   in:  BH = the attribute (low 4 bits the foreground, high 4 bits the background)
;   out: BL = the planes a second pass must write, with the bytes inverted and no set/reset (0: one pass is all);
;        AX and DX changed
gfx_program:
        mov al, bh
        shr al, 4                       ; AL = the background
        mov ah, bh
        and ah, ALL_PLANES              ; AH = the foreground
        mov bl, ah
        not bl
        and bl, al                      ; BL = the planes where the foreground has a 0 and the background a 1
        push ax
        call gfx_set_colour             ; where the colours agree, the planes are filled with the foreground's bits
        pop ax
        xor ah, al
        not ah
        and ah, ALL_PLANES
        jmp gfx_set_enable

; gfx_draw_bitmap: draw a picture of one bit a pixel (rows of whole bytes, the leftmost pixel in bit 7), its 1s in
; one colour and its 0s in another, opaque, as a glyph is drawn: an icon, a pattern, a larger font's letter.
;   in:  SI = the rows (CX bytes each, one after the other), DI = the offset in the planes of the top-left byte,
;        CX = a row's bytes (1 or more), DX = the rows (1 or more), BH = the attribute (low 4 bits the 1s' colour,
;        high 4 bits the 0s')
;   out: nothing
gfx_draw_bitmap:
        call cur_guard_box
        PROF_VIDEO PROF_WRITES, cx, dx
        pusha
        push es
        mov es, [vga_planes]
        push dx
        mov ah, GC_MODE_WRITE0
        call gfx_set_mode
        call gfx_program                ; BL = a second pass's planes
        pop dx
        mov bp, GFX_LINE_BYTES
        sub bp, cx                      ; BP = from a row's end to the next row's start
        xor ah, ah                      ; (the rows as they are)
        test bl, bl
        jnz .two
        call .rows
        jmp .done
.two:   PROF_VIDEO PROF_WRITES, cx, dx
        push dx
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, bl
        not ah
        and ah, ALL_PLANES
        out dx, ax                      ; first every plane but those of the second pass,
        pop dx
        xor ah, ah
        call .rows
        push dx
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, bl
        out dx, ax                      ; then those alone, the rows inverted, no set/reset
        xor ah, ah
        call gfx_set_enable
        pop dx
        mov ah, 0xFF
        call .rows
        mov dx, VGA_SEQ_INDEX
        mov ax, (ALL_PLANES << 8) | SEQ_MAP_MASK
        out dx, ax
.done:  pop es
        popa
        ret
.rows:                                  ; DX rows of CX bytes from DS:SI, each byte XORed with AH; SI, DI, DX kept
        push bx
        push dx
        push si
        push di
        mov bx, cx
.row:   mov cx, bx
.byte:  lodsb
        xor al, ah
        stosb
        loop .byte
        add di, bp
        dec dx
        jnz .row
        mov cx, bx
        pop di
        pop si
        pop dx
        pop bx
        ret

; gfx_xor_underline: XOR a colour into the bottom two scan lines of a cell: the terminal's cursor. Doing it again
; takes it away.
;   in:  DI = the offset of the cell's top-left byte, BL = the colour to XOR with
;   out: nothing
gfx_xor_underline:
        push ax
        push dx
        push di
        push es
        push cx
        add di, GFX_UNDERLINE * GFX_LINE_BYTES
        mov cx, 1
        mov dx, GFX_GLYPH_LINES - GFX_UNDERLINE
        call cur_guard_box              ; (the pointer's arrow off the two scan lines, when it is on them)
        sub di, GFX_UNDERLINE * GFX_LINE_BYTES
        pop cx
        PROF_VIDEO PROF_COPIES, 2, 1
        mov es, [vga_planes]
        mov ah, GC_MODE_WRITE3
        call gfx_set_mode
        mov ah, bl
        call gfx_set_colour
        mov dx, VGA_GC_INDEX
        mov ax, (GC_FUNCTION_XOR << 8) | GC_FUNCTION
        out dx, ax
        add di, GFX_UNDERLINE * GFX_LINE_BYTES
        mov al, [es:di]                 ; a read loads the four planes' bytes into the latches...
        mov byte [es:di], 0xFF          ; ...and the write puts back latches XOR colour, in all 8 pixels
        mov al, [es:di + GFX_LINE_BYTES]
        mov byte [es:di + GFX_LINE_BYTES], 0xFF
        mov ax, GC_FUNCTION             ; (AH = 0: replace again)
        out dx, ax
        pop es
        pop di
        pop dx
        pop ax
        ret

; gfx_fill_box: paint a box of the planes in one colour: the same run of bytes on each of several scan lines, the
; first and the last byte of each line only where their mask has a 1 (so a box may start and end at any pixel;
; user/wm/draw.inc works the masks out). In write mode 3 (the file's header, "FILLS") the mask is the byte written:
; the ragged bytes cost a read (it loads the latches, which keep the other pixels) and a write each, the whole
; bytes one REP STOSW a scan line, and no register is touched while the colour stays the same.
;   in:  DI = the offset of the box's top-left byte, CX = its width in bytes (1 or more), DX = its height in scan
;        lines (1 or more), BL = the colour, AH = the mask of each line's first byte, AL = the mask of its last
;        (when CX is 1, the one byte gets AH AND AL)
;   out: nothing
gfx_fill_box:
        PROF_VIDEO PROF_WRITES, cx, dx
        pusha
        push es
        mov es, [vga_planes]
        mov si, ax                      ; (the masks, while AX and DX program the VGA)
        push dx
        mov ah, GC_MODE_WRITE3
        call gfx_set_mode
        mov ah, bl
        call gfx_set_colour
        pop dx
        mov bx, si                      ; BH = the first byte's mask, BL = the last's
        cmp cx, 1
        jne .wide
        and bh, bl
        mov ah, bh
        call .column
        jmp .done
.wide:  cmp bh, 0xFF
        je .last                        ; a whole first byte: one of the run's
        mov ah, bh
        call .column
        inc di
        dec cx
.last:  cmp bl, 0xFF
        je .whole
        push di
        add di, cx
        dec di
        mov ah, bl
        call .column
        pop di
        dec cx
.whole: jcxz .done
        mov bx, GFX_LINE_BYTES
        sub bx, cx                      ; from the end of one line's run to the start of the next
        mov si, cx
        mov ax, 0xFFFF                  ; every pixel of every byte
.line:  mov cx, si
        shr cx, 1
        rep stosw
        adc cx, cx
        rep stosb
        add di, bx
        dec dx
        jnz .line
.done:  pop es
        popa
        ret
.column:                                ; one byte on each of DX lines from DI, its pixels of mask AH; DI kept
        PROF_VIDEO PROF_READS, dx, 1
        push cx
        push di
        mov cx, dx
.byte:  mov al, [es:di]                 ; the read loads the latches...
        mov [es:di], ah                 ; ...and the write changes only the pixels the mask names
        add di, GFX_LINE_BYTES
        loop .byte
        pop di
        pop cx
        ret

; gfx_copy_box: copy a box of the planes to another place, all four planes at once, through the latches: in write
; mode 1 each read loads the latches with the four planes' bytes at its address, and each write stores the latches,
; whatever byte the CPU writes. Lines are copied from the top, so a box can be moved up over itself (a window's
; terminal scrolling). Decided 2026-12-07: whole bytes only; the terminal windows' cells start on a byte.
;   in:  SI = the offset of the source's top-left byte, DI = the destination's, CX = the width in bytes, DX = the
;        height in scan lines (1 or more)
;   out: nothing
gfx_copy_box:
        call cur_guard_box              ; (the pointer's arrow off both boxes: it must be neither copied nor
        xchg si, di                     ; drawn over)
        call cur_guard_box
        xchg si, di
        PROF_VIDEO PROF_COPIES, cx, dx
        pusha
        push ds
        push es
        push dx
        mov ah, GC_MODE_WRITE1
        call gfx_set_mode
        pop dx
        mov es, [vga_planes]
        mov ax, es
        mov ds, ax
        mov bx, GFX_LINE_BYTES
        sub bx, cx
        mov ax, cx
.line:  mov cx, ax
        rep movsb                       ; DS:SI to ES:DI, both in the planes: latches in, latches out
        add si, bx
        add di, bx
        dec dx
        jnz .line
        pop es
        pop ds
        popa
        ret
