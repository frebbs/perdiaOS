; kernel/drivers/vga_gfx.inc: the VGA in graphics mode 12h (640 x 480, 16 colours), set and drawn without the BIOS.
;
; Job: the hardware half of the drawn terminal (kernel/vt.inc is the other half). It sets mode 12h from register
; tables of our own, loads perdiaOS's palette, draws 8 x 16 glyphs from perdiaOS's own font, fills rows with a
; colour, XORs the cursor's underline, and scrolls by telling the CRT controller where the screen starts.
;
; HOW MODE 12h KEEPS ITS PIXELS. The 640 x 480 screen is 480 SCAN LINES of 80 bytes each; one byte is 8 pixels side by
; side, the leftmost in bit 7. A pixel's colour is 4 bits, and each bit lives in its own PLANE: four 64 KB memories
; that all answer at the same address, A000:0000 onwards. Which planes a CPU write reaches is set by the
; sequencer's MAP MASK; how the written byte is combined into them is set by the GRAPHICS CONTROLLER (GC). Write
; mode 0 is used throughout: for each plane whose bit is on in ENABLE SET/RESET, the plane gets the matching bit of
; SET/RESET repeated over all 8 pixels, whatever byte the CPU wrote; every other enabled plane gets the CPU's byte.
; The GC's function register can AND, OR or XOR that with the LATCHES, the four bytes the last read loaded.
;
; DRAWING A GLYPH in one colour on another (fg on bg) without reading anything back: a plane where fg's and bg's
; bits agree is all ones or all zeros under the glyph, so set/reset fills it; a plane where fg has a 1 and bg a 0
; gets the glyph's bytes as they are; a plane where fg has a 0 and bg a 1 gets them inverted, in a second pass.
; Each of the 16 rows of the glyph is one byte, 80 bytes below the one above.
;
; THE SCREEN AS A RING. A text row (16 scan lines) is 1280 bytes. Each plane holds 51 such rows (65,280 bytes),
; 30 of them on screen. The CRTC's START ADDRESS (registers 0Ch/0Dh) says which byte is drawn top left, so the
; screen scrolls a whole row by adding 1280 to it: nothing is copied. When the 30 rows shown run past row 50, the
; LINE COMPARE register (18h, with its bit 8 in register 07h and bit 9 in 09h) names the scan line after which the
; CRTC starts again from address 0, so the ring's row 0 follows its row 50 on the screen. Line compare 3FFh means
; never.
;
; WHEN TO WRITE THEM. The CRTC copies the start address into its own counter once a frame, as the vertical retrace
; (the beam's flight back to the top) begins, while it compares line compare with the scan line it is drawing all
; through the frame. So gfx_show writes the start address while the frame is still being drawn (it takes effect
; from the next frame), then waits for the retrace to begin (input status 1, 3DAh, bit 3) and writes line compare
; while nothing is drawn: both change between the same two frames, and no frame is shown half with the old
; numbers and half with the new. Decided 2026-12-07: each wait gives up after VGA_RETRACE_TRIES reads of the
; status (about 100 ms on the PS/2, several frames), so a card or an emulator without a retrace bit only shows a
; torn frame, never hangs. Scrolling therefore costs up to one frame (1/60 s) a row on a real VGA.
;
; The registers and the palette are in docs/HARDWARE.md ("VGA graphics"). Every routine keeps every register and
; leaves the VGA in its resting state: write mode 0, function "replace", no set/reset, all planes, bit mask FFh.
; Whole text rows and cells are as far as this driver goes: the console needs no more. Drawing anything else is the
; window server's (user/wm/vga.inc and draw.inc, its own copy of the driver, which owns the VGA through /dev/fb0).

VGA_GFX_SEG         equ SEL_VGA         ; the planes, as the CPU sees them (physical A0000h; kernel/pm/gdt.inc)
VGA_MISC_WRITE      equ 0x3C2           ; miscellaneous output: clocks, sync polarity, CRTC at 3Dxh
VGA_SEQ_INDEX       equ 0x3C4           ; sequencer: index at 3C4h, value at 3C5h (an OUT of AX writes both)
VGA_GC_INDEX        equ 0x3CE           ; graphics controller, the same way
VGA_CRTC_INDEX      equ 0x3D4           ; CRT controller, the same way
VGA_AC_PORT         equ 0x3C0           ; attribute controller: index, then value, both to 3C0h
VGA_INPUT_STATUS    equ 0x3DA           ; reading it sets the attribute controller back to "index next"
VGA_STATUS_VRETRACE equ 0x08            ; input status 1, bit 3: the vertical retrace is under way
VGA_RETRACE_TRIES   equ 0xFFFF          ; reads of the status before a wait for the retrace gives up
VGA_DAC_WRITE       equ 0x3C8           ; the first palette entry to write; then red, green, blue to 3C9h
VGA_DAC_DATA        equ 0x3C9

SEQ_RESET           equ 0x00            ; sequencer registers
SEQ_MAP_MASK        equ 0x02
SEQ_RESET_SYNC      equ 0x01            ; register 00h: stop the sequencer while the clocks change
SEQ_RESET_RUN       equ 0x03            ; register 00h: run
GC_SET_RESET        equ 0x00            ; graphics controller registers
GC_ENABLE_SET_RESET equ 0x01
GC_FUNCTION         equ 0x03
GC_FUNCTION_XOR     equ 0x18            ; register 03h: XOR with the latches (bits 3-4 = 11b), no rotation
GC_MODE             equ 0x05            ; bits 0-1: the write mode (0 in mode 12h's table)
GC_BIT_MASK         equ 0x08            ; a 0 bit keeps that pixel as the latches hold it (FFh in the table)
CRTC_OVERFLOW       equ 0x07            ; CRTC registers
CRTC_MAX_SCAN       equ 0x09
CRTC_START_HIGH     equ 0x0C
CRTC_START_LOW      equ 0x0D
CRTC_VRETRACE_END   equ 0x11            ; bit 7: registers 0-7 are write-protected
CRTC_PROTECT        equ 0x80
CRTC_LINE_COMPARE   equ 0x18
CRTC_OVERFLOW_LC8   equ 0x10            ; register 07h bit 4: line compare's bit 8
CRTC_MAX_SCAN_LC9   equ 0x40            ; register 09h bit 6: line compare's bit 9
AC_DISPLAY_ON       equ 0x20            ; an index with bit 5 set hands the palette back to the display
ALL_PLANES          equ 0x0F

GFX_LINE_BYTES      equ 80              ; one scan line: 640 pixels, 8 to a byte
GFX_GLYPH_LINES     equ 16              ; a character cell is 8 x 16 pixels
GFX_ROW_BYTES       equ GFX_LINE_BYTES * GFX_GLYPH_LINES     ; 1280: one text row
GFX_TEXT_COLS       equ 80              ; 640 / 8
GFX_TEXT_ROWS       equ 30              ; 480 / 16
GFX_WIDTH           equ GFX_LINE_BYTES * 8               ; 640 pixels
GFX_HEIGHT          equ GFX_TEXT_ROWS * GFX_GLYPH_LINES  ; 480 scan lines
GFX_RING_ROWS       equ 51              ; text rows that fit in a 64 KB plane: 51 * 1280 = 65,280
GFX_UNDERLINE       equ 14              ; the cursor is scan lines 14 and 15 of its cell
GFX_LINE_COMPARE_OFF equ 0x3FF
GFX_PALETTE_SIZE    equ 16

%include "lib/palette.inc"              ; PERDIA_PALETTE: the 16 colours, shared with the window server

        section .rodata
; The mode 12h registers, in index order (docs/HARDWARE.md, "VGA graphics"). Decided 2026-12-07: the mode is set
; from these tables, not by int 10h, so it can be set again once the BIOS is retired (PLAN.md, step 8).
GFX_MISC            equ 0xE3            ; 25 MHz clock, CRTC at 3Dxh, negative syncs for 480 lines
gfx_seq_regs        db 0x01, 0x0F, 0x00, 0x06           ; 1-4: 8-dot characters, all planes, no character map, planar
GFX_SEQ_FIRST       equ 1
GFX_SEQ_COUNT       equ 4
gfx_crtc_regs       db 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0x0B, 0x3E   ; 00-07: horizontal timing, overflow
                    db 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00   ; 08-0F: one scan line a row, start 0
                    db 0xEA, 0x8C, 0xDF, 0x28, 0x00, 0xE7, 0x04, 0xE3   ; 10-17: vertical timing, 80 bytes a line
                    db 0xFF                                             ; 18: line compare (with 07h, 09h: 3FFh)
GFX_CRTC_COUNT      equ 0x19
gfx_gc_regs         db 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x0F, 0xFF  ; 0-8: write mode 0, A000h 64 KB, graphics
GFX_GC_COUNT        equ 9
gfx_ac_regs         db 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15   ; 00-0F: colour n is palette entry n
                    db 0x01, 0x00, 0x0F, 0x00, 0x00                     ; 10-14: graphics, black border, 4 planes
GFX_AC_COUNT        equ 0x15
; perdiaOS's 16 colours (lib/palette.inc: "perdia night"), red, green, blue from 0 to 63 (the DAC's 6 bits). Mode 12h's
; attribute controller is set above so that colour n is DAC entry n; the numbers follow ANSI's order, so a
; terminal's colour needs no translation (kernel/ansi.inc).
gfx_palette:
        PERDIA_PALETTE

; The font: 256 glyphs of 16 bytes, made at build time by tools/mkfont.py from fonts/perdia8x16.txt. Decided
; 2026-12-07: it lives in the kernel's tables (gfx_font, KTAB_SEG: kernel/kernel.asm), not in the kernel's 64 KB.
; The file carries it after .data, in .fontimg, where .bss will be; kernel_move_font copies it to the tables first
; thing, before .bss is cleared over it.
        section .fontimg
gfx_font_image      incbin "font.bin"
gfx_font_image_end:
GFX_FONT_SIZE       equ gfx_font_image_end - gfx_font_image

        section .text

; gfx_init: switch the VGA to mode 12h, load the palette, make every pixel of every plane black, and show the ring
; from its row 0.
;   in:  nothing
;   out: nothing
gfx_init:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push es
        mov dx, VGA_SEQ_INDEX
        mov ax, (SEQ_RESET_SYNC << 8) | SEQ_RESET
        out dx, ax                      ; hold the sequencer while the clock changes
        mov dx, VGA_MISC_WRITE
        mov al, GFX_MISC
        out dx, al
        mov dx, VGA_SEQ_INDEX
        mov bl, GFX_SEQ_FIRST
        mov si, gfx_seq_regs
        mov cx, GFX_SEQ_COUNT
        call gfx_write_regs
        mov ax, (SEQ_RESET_RUN << 8) | SEQ_RESET
        out dx, ax
        mov dx, VGA_CRTC_INDEX          ; registers 0-7 are locked while 11h's bit 7 is set: unlock them first
        mov al, CRTC_VRETRACE_END
        mov ah, [gfx_crtc_regs + CRTC_VRETRACE_END]
        and ah, ~CRTC_PROTECT & 0xFF
        out dx, ax
        xor bl, bl
        mov si, gfx_crtc_regs
        mov cx, GFX_CRTC_COUNT
        call gfx_write_regs             ; 11h's own value locks them again (line compare's bit 8 stays writable)
        mov dx, VGA_GC_INDEX
        xor bl, bl
        mov si, gfx_gc_regs
        mov cx, GFX_GC_COUNT
        call gfx_write_regs
        mov dx, VGA_INPUT_STATUS
        in al, dx                       ; the attribute controller now expects an index
        mov dx, VGA_AC_PORT
        xor bl, bl
        mov si, gfx_ac_regs
.ac:    mov al, bl
        out dx, al                      ; index...
        lodsb
        out dx, al                      ; ...then its value, to the same port
        inc bl
        cmp bl, GFX_AC_COUNT
        jb .ac
        mov al, AC_DISPLAY_ON
        out dx, al
        call gfx_load_palette
        xor di, di                      ; black, in all 64 KB of each plane
        xor cx, cx                      ; 0 here means 65,536 bytes to gfx_fill's REP
        xor bl, bl
        call gfx_fill
        xor ax, ax
        call gfx_show
        pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; gfx_load_palette: load perdiaOS's 16 colours into the DAC (at gfx_init, and when the screen comes back from a
; program that owned it: kernel/fs/fb.inc).
;   in:  nothing
;   out: nothing
gfx_load_palette:
        push ax
        push cx
        push dx
        push si
        mov dx, VGA_DAC_WRITE
        xor al, al
        out dx, al
        inc dx                          ; VGA_DAC_DATA: red, green, blue, and on to the next entry
        mov si, gfx_palette
        mov cx, GFX_PALETTE_SIZE * 3
.dac:   lodsb
        out dx, al
        loop .dac
        pop si
        pop dx
        pop cx
        pop ax
        ret

; gfx_write_regs: write a table of values into consecutive registers of an index/data pair (sequencer, CRTC, GC).
;   in:  DX = the index port, BL = the first register, DS:SI = the values, CX = how many
;   out: nothing
gfx_write_regs:
        push ax
        push bx
        push cx
        push si
.next:  mov al, bl
        mov ah, [si]
        out dx, ax                      ; AL to the index port, AH to the data port just above it
        inc si
        inc bl
        loop .next
        pop si
        pop cx
        pop bx
        pop ax
        ret

; gfx_draw_glyph: draw one character cell: a glyph of the font in one colour on another.
;   in:  AL = the character, BL = its attribute (low 4 bits the foreground, high 4 bits the background),
;        DI = the offset of the cell's top-left byte in the planes
;   out: nothing
gfx_draw_glyph:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push es
        mov cx, VGA_GFX_SEG
        mov es, cx
        xor ah, ah
        mov si, ax
        mov cl, 4
        shl si, cl
        add si, gfx_font                ; SI = the glyph's 16 bytes, in the kernel's tables
        mov bh, bl
        shr bh, cl                      ; BH = the background
        and bl, ALL_PLANES              ; BL = the foreground
        mov dx, VGA_GC_INDEX
        mov al, GC_SET_RESET
        mov ah, bl
        out dx, ax                      ; where the colours agree, the planes are filled with the foreground's bits
        mov al, GC_ENABLE_SET_RESET
        mov ah, bl
        xor ah, bh
        not ah
        and ah, ALL_PLANES
        out dx, ax
        not bl
        and bh, bl                      ; BH = the planes where the foreground has a 0 and the background a 1
        mov dx, VGA_SEQ_INDEX
        mov al, SEQ_MAP_MASK
        mov ah, bh
        not ah
        and ah, ALL_PLANES
        out dx, ax                      ; first pass: every plane but those
        push ds
        push KTAB_SEG
        pop ds                          ; (DS = the font's segment until .done; the rest is OUT and registers)
        push si
        push di
        xor ah, ah                      ; the glyph as it is
        call .rows
        pop di
        pop si
        test bh, bh
        jz .done
        mov al, SEQ_MAP_MASK
        mov ah, bh
        out dx, ax                      ; second pass: only those, with the glyph inverted
        mov dx, VGA_GC_INDEX
        mov ax, GC_ENABLE_SET_RESET     ; (AH = 0: no set/reset)
        out dx, ax
        mov ah, 0xFF
        call .rows
.done:  pop ds
        call gfx_rest
        pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.rows:                                  ; 16 bytes from DS:SI, each XORed with AH, to ES:DI, a scan line apart
        mov cx, GFX_GLYPH_LINES
.row:   lodsb
        xor al, ah
        stosb
        add di, GFX_LINE_BYTES - 1
        loop .row
        ret

; gfx_fill: paint bytes of the planes in one colour (8 pixels a byte).
;   in:  DI = the first byte, CX = how many (0 means 65,536), BL = the colour
;   out: nothing
gfx_fill:
        push ax
        push cx
        push dx
        push di
        push es
        mov ax, VGA_GFX_SEG
        mov es, ax
        mov dx, VGA_GC_INDEX
        mov al, GC_SET_RESET
        mov ah, bl
        out dx, ax
        mov ax, (ALL_PLANES << 8) | GC_ENABLE_SET_RESET
        out dx, ax                      ; every plane from set/reset: the byte written does not matter
        test cx, cx
        jnz .fill
        dec cx                          ; 65,536: 65,535 bytes, then the last one
        stosb
.fill:  rep stosb
        call gfx_rest
        pop es
        pop di
        pop dx
        pop cx
        pop ax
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
        mov ax, VGA_GFX_SEG
        mov es, ax
        mov dx, VGA_GC_INDEX
        mov ax, (GC_FUNCTION_XOR << 8) | GC_FUNCTION
        out dx, ax
        mov al, GC_SET_RESET
        mov ah, bl
        out dx, ax
        mov ax, (ALL_PLANES << 8) | GC_ENABLE_SET_RESET
        out dx, ax
        add di, GFX_UNDERLINE * GFX_LINE_BYTES
        mov al, [es:di]                 ; a read loads the four planes' bytes into the latches...
        mov [es:di], al                 ; ...and the write puts back latches XOR colour
        mov al, [es:di + GFX_LINE_BYTES]
        mov [es:di + GFX_LINE_BYTES], al
        call gfx_rest
        pop es
        pop di
        pop dx
        pop ax
        ret

; gfx_rest: put the graphics controller and the map mask back in their resting state (see the file's header).
;   in:  nothing
;   out: nothing
gfx_rest:
        push ax
        push dx
        mov dx, VGA_GC_INDEX
        mov ax, GC_FUNCTION             ; (AH = 0: replace)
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
        pop dx
        pop ax
        ret

; gfx_show: show the screen starting at a row of the ring: set the start address to that row, and line compare so
; that the ring's row 0 follows its last row; the start address before a vertical retrace, line compare during it
; (see the file's header).
;   in:  AX = the ring row to show at the top (0 to GFX_RING_ROWS - 1)
;   out: nothing
gfx_show:
        push ax
        push bx
        push dx
        push ax
        call gfx_wait_display           ; out of any retrace now under way, so the next one latches the start
        pop ax
        mov bx, ax
        mov dx, GFX_ROW_BYTES
        mul dx                          ; AX = the row's first byte (DX = 0: it fits)
        mov dx, VGA_CRTC_INDEX
        push ax
        mov al, CRTC_START_HIGH
        out dx, ax                      ; AH = the start's high byte
        pop ax
        mov ah, al
        mov al, CRTC_START_LOW
        out dx, ax
        mov ax, GFX_LINE_COMPARE_OFF
        cmp bx, GFX_RING_ROWS - GFX_TEXT_ROWS
        jbe .compare                    ; all 30 rows lie before the ring's end
        mov ax, GFX_RING_ROWS
        sub ax, bx                      ; the rows shown before the wrap...
        mov bx, ax
        mov ax, GFX_GLYPH_LINES
        mul bx
        dec ax                          ; ...end on this scan line
.compare:
        mov bx, ax
        call gfx_wait_retrace           ; the start address is latched; no scan line is being compared
        mov dx, VGA_CRTC_INDEX          ; again: MUL above sets DX
        mov al, CRTC_LINE_COMPARE
        mov ah, bl
        out dx, ax
        mov al, CRTC_OVERFLOW
        mov ah, CRTC_OVERFLOW_LC8
        mov bl, bh
        and bl, 1                       ; line compare's bit 8
        call gfx_crtc_bit
        mov al, CRTC_MAX_SCAN
        mov ah, CRTC_MAX_SCAN_LC9
        mov bl, bh
        and bl, 2                       ; and its bit 9
        call gfx_crtc_bit
        pop dx
        pop bx
        pop ax
        ret

; gfx_wait_display: wait until no vertical retrace is under way (the frame is being drawn), or VGA_RETRACE_TRIES
; reads of the status.
;   in:  nothing
;   out: nothing
gfx_wait_display:
        push ax
        push cx
        push dx
        mov dx, VGA_INPUT_STATUS
        mov cx, VGA_RETRACE_TRIES
.wait:  in al, dx
        test al, VGA_STATUS_VRETRACE
        loopnz .wait                    ; while in the retrace, and tries are left
        pop dx
        pop cx
        pop ax
        ret

; gfx_wait_retrace: wait until a vertical retrace begins: first out of one under way, then into the next (or
; VGA_RETRACE_TRIES reads of the status, each time).
;   in:  nothing
;   out: nothing
gfx_wait_retrace:
        push ax
        push cx
        push dx
        call gfx_wait_display
        mov dx, VGA_INPUT_STATUS
        mov cx, VGA_RETRACE_TRIES
.wait:  in al, dx
        test al, VGA_STATUS_VRETRACE
        loopz .wait                     ; until the retrace starts, while tries are left
        pop dx
        pop cx
        pop ax
        ret

; gfx_crtc_bit: set or clear one bit of a CRTC register, keeping its other bits.
;   in:  AL = the register, AH = the bit, BL = non-zero to set it, zero to clear it
;   out: nothing
gfx_crtc_bit:
        push ax
        push dx
        mov dx, VGA_CRTC_INDEX
        out dx, al
        inc dx
        in al, dx
        or al, ah
        test bl, bl
        jnz .write
        xor al, ah                      ; the bit was just set: clear it
.write: out dx, al
        pop dx
        pop ax
        ret
