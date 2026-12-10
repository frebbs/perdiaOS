; kernel/drivers/vga_text.inc: VGA text mode 3, the fallback screen.
;
; Job: the hardware of the text screen, for a kernel built with -DPERDIA_TEXT_CONSOLE (cmake -DPERDIA_TEXT_CONSOLE=ON);
; the normal kernel draws its terminal in graphics (drivers/vga_gfx.inc). In text mode 3 the screen is 80 columns x
; 25 rows, and each cell is two bytes in memory at segment B800h: the character's code, then its ATTRIBUTE (colours:
; low 4 bits the foreground, high 4 bits the background; 07h is light grey on black). The cell at (row, col) is at
; offset (row * 80 + col) * 2. Writing those bytes is all it takes: the VGA card reads the same memory to draw the
; screen. That is also the layout of kernel/vt.inc's cell grid, so in text mode the grid simply IS this memory.
;
; The blinking cursor is not a character: the VGA's CRT controller (CRTC) draws it at a cell number we give it,
; through two I/O ports: 3D4h selects a CRTC register, 3D5h reads or writes it. Registers 0Eh and 0Fh hold the
; cursor's cell number (row * 80 + col), high byte and low byte.
;
; The BIOS keeps the video mode at 0040:0049 and its cursor at 0040:0050 (column, then row, for page 0) in its data
; area. text_init starts from there, so what the boot sector printed stays on screen.
;
; Every routine keeps every register it does not return a value in.

VGA_TEXT_SEG        equ SEL_TEXT        ; physical B8000h (kernel/pm/gdt.inc)
TEXT_COLS           equ 80
TEXT_ROWS           equ 25
TEXT_CRTC_INDEX     equ 0x3D4
TEXT_CRTC_CURSOR_HI equ 0x0E
TEXT_CRTC_CURSOR_LO equ 0x0F
TEXT_MODE           equ 0x03            ; 80 x 25, 16 colours
BIOS_SET_MODE       equ 0x00            ; int 10h AH=00h: set the video mode in AL (and clear the screen)
BDA_VIDEO_MODE      equ 0x0049          ; in the BIOS data area (segment 0040h)
BDA_CURSOR          equ 0x0050

        section .text

; text_init: say where the BIOS left its cursor. The screen is in 80x25 colour text (mode 3): the BIOS leaves it so
; at boot, and in protected mode it could not be asked to set it (the graphics kernel sets its mode from its own
; register tables instead).
;   in:  nothing
;   out: DH = the cursor's row, DL = its column
text_init:
        push ax
        push es
        mov ax, BDA_SEGMENT
        mov es, ax
        mov dx, [es:BDA_CURSOR]         ; DL = the BIOS's cursor column, DH = its row
        pop es
        pop ax
        ret

; text_set_cursor: tell the CRTC where to draw the blinking cursor, and tell the BIOS too (0040:0050), so that a
; BIOS routine that prints (or the next program) starts where we are.
;   in:  DH = the row, DL = the column
;   out: nothing
text_set_cursor:
        push ax
        push bx
        push dx
        push es
        mov al, dh
        mov ah, TEXT_COLS
        mul ah
        add al, dl
        adc ah, 0
        mov bx, ax                      ; BX = the cell number, row * 80 + col
        mov ax, BDA_SEGMENT
        mov es, ax
        mov [es:BDA_CURSOR], dx
        mov dx, TEXT_CRTC_INDEX
        mov al, TEXT_CRTC_CURSOR_HI
        mov ah, bh
        out dx, ax                      ; register number to 3D4h, value to 3D5h, in one OUT
        mov al, TEXT_CRTC_CURSOR_LO
        mov ah, bl
        out dx, ax
        pop es
        pop dx
        pop bx
        pop ax
        ret
