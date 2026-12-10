; kernel/vt.inc: the console's terminal: its grid of character cells, its cursor, and the text written to it.
;
; Job: the console's TERMINAL ("virtual terminal", vt): a vt_t record holds its GRID of character cells in memory,
; its size in cells, its cursor, the attribute of what is written next, the state of its ANSI reader
; (kernel/ansi.inc), and where on the screen it is drawn. The kernel has one, tty1's: the console and the shell's
; terminal. (The window server's terminal windows are its own, user/wm/vt.inc; the kernel's pseudo-terminals,
; kernel/fs/pty.inc, have no grid.) The routines act on the terminal vt_this names, which is always tty1's.
;
; A GRID is VT_COLS (80) cells a row and VT_ROWS rows, two bytes a cell in the VGA text screen's layout: the
; character, then its attribute (low 4 bits the foreground colour, high 4 bits the background; 07h grey on black).
; The cell at (row, col) is at grid + (row * 80 + col) * 2. Printing writes a cell and draws it; the grid is what the
; terminal shows, so the tests read it (tests/boot_test.py), and the screen can be drawn again from it at any time
; (when the console is given the screen back by /dev/fb0's owner).
;
; Decided 2026-12-07: tty1's grid stays at the fixed address 0800:0000 (physical 8000h-92BFh), below the kernel,
; where the tests read it; the memory map is in kernel/kernel.asm. In the text-mode build (-DPERDIA_TEXT_CONSOLE,
; drivers/vga_text.inc) tty1's grid is the text screen itself (B800:0000, 80 x 25) and the VGA draws it by itself.
;
; WHERE IT IS DRAWN (kernel/vt_draw.inc does the drawing): full screen, in the ring of rows the CRTC scrolls, only
; while VT_SHOWN says it is on the screen (the console's screen, not /dev/fb0's owner's): otherwise writing changes
; its grid alone. Its cursor is drawn, blinking (kernel/vt_draw.inc). Every routine keeps every register; DS is the
; kernel's segment.

VT_COLS             equ 80              ; a grid row's cells, whatever the terminal's width
%ifdef PERDIA_TEXT_CONSOLE
VT_GRID_SEG         equ VGA_TEXT_SEG
VT_ROWS             equ TEXT_ROWS
%else
VT_GRID_SEG         equ SEL_GRID        ; the grid: physical 8000h, SEL_GRID's base (kernel/kernel.asm, "Memory")
VT_ROWS             equ GFX_TEXT_ROWS
%endif
VT_ROW_BYTES        equ VT_COLS * 2
VT_GRID_BYTES       equ VT_ROW_BYTES * VT_ROWS
VT_ANSI_PARAMS      equ 4               ; numbers an escape sequence may carry (kernel/ansi.inc)
VT_USED             equ 0x01            ; flags: the record is a terminal
VT_SHOWN            equ 0x02            ;   it is on the screen: what is written is drawn
ATTR_NORMAL         equ 0x07            ; light grey on black
ATTR_BG_SHIFT       equ 4               ; the background is the attribute's high 4 bits
ASCII_BS            equ 8
ASCII_TAB           equ 9
ASCII_LF            equ 10
ASCII_CR            equ 13
VT_TAB_MASK         equ 7               ; tab stops every 8 columns

; One terminal.
struc vt_t
    .flags      resb 1                  ; VT_USED, VT_SHOWN
    .attr       resb 1                  ; the attribute of what vt_putc writes next (ESC [ ... m changes it)
    .col        resb 1                  ; the cursor: column, then row (read together as one word: DL, DH)
    .row        resb 1
    .cols       resb 1                  ; the size in cells: at most VT_COLS x VT_ROWS
    .rows       resb 1
    .grid_seg   resw 1                  ; where the grid is: its segment (a selector in protected mode)...
    .grid_off   resw 1                  ; ...and its offset there
    .top        resw 1                  ; the ring row shown at the top of the screen
    .ansi_state resb 1                  ; kernel/ansi.inc's reader
    .ansi_count resb 1
    .ansi_params resb VT_ANSI_PARAMS
endstruc

        section .data
vt_this             dw vt_tty1          ; the terminal the routines act on
vt_tty1:                                ; tty1: the console, and the shell's terminal
        istruc vt_t
            at vt_t.flags,    db VT_USED | VT_SHOWN
            at vt_t.attr,     db ATTR_NORMAL
            at vt_t.col,      db 0
            at vt_t.row,      db 0
            at vt_t.cols,     db VT_COLS
            at vt_t.rows,     db VT_ROWS
            at vt_t.grid_seg, dw VT_GRID_SEG
            at vt_t.grid_off, dw 0
        iend

        section .text

; vt_init: start the terminals: graphics mode and an empty tty1 (or, in text mode, take over the screen and the
; BIOS's cursor as they are).
;   in:  nothing
;   out: nothing
vt_init:
%ifdef PERDIA_TEXT_CONSOLE
        push dx
        call text_init
        mov [vt_tty1 + vt_t.col], dx    ; DL = column, DH = row
        pop dx
        call vt_cursor_show
%else
        push bx
        call gfx_init
        call vt_clear
        mov bx, vt_blink_tick
        call pit_add_tick_hook
        pop bx
%endif
        ret

; vt_clear: blank every cell (a space in the current attribute) and put the cursor top left.
;   in:  nothing
;   out: nothing
vt_clear:
        push bx
        mov bx, [vt_this]
        call vt_cursor_hide
        call vt_blank
        mov word [bx + vt_t.col], 0
        call vt_cursor_show
        pop bx
        ret

; vt_clear_keep_cursor: blank every cell, and leave the cursor where it is (what ANSI's ESC [2J does).
;   in:  nothing
;   out: nothing
vt_clear_keep_cursor:
        push bx
        mov bx, [vt_this]
        call vt_cursor_hide
        call vt_blank
        call vt_cursor_show
        pop bx
        ret

; vt_set_cursor: move the cursor; a row or column past the edge is taken as the last one.
;   in:  DH = the row, DL = the column (from 0)
;   out: nothing
vt_set_cursor:
        push bx
        push dx
        mov bx, [vt_this]
        call vt_cursor_hide
        cmp dh, [bx + vt_t.rows]
        jb .row
        mov dh, [bx + vt_t.rows]
        dec dh
.row:   cmp dl, [bx + vt_t.cols]
        jb .col
        mov dl, [bx + vt_t.cols]
        dec dl
.col:   mov [bx + vt_t.col], dx
        call vt_cursor_show
        pop dx
        pop bx
        ret

; vt_putc: AL to the terminal at the cursor. Understands four control characters, as a teletype does:
;   13 (CR) back to column 0;  10 (LF) down one row;  8 (BS) back one cell, to the end of the row above at column 0;
;   9 (Tab) on to the next column that is a multiple of 8.
; Any other byte is written as a character. Past the last column the text wraps; past the last row it scrolls.
;   in:  AL = the character
;   out: nothing
vt_putc:
        push ax
        push bx
        push dx
        push di
        push es
        mov bx, [vt_this]
        call vt_cursor_hide
        mov dx, [bx + vt_t.col]         ; DL = the column, DH = the row
        cmp al, ASCII_CR
        je .cr
        cmp al, ASCII_LF
        je .down
        cmp al, ASCII_BS
        je .bs
        cmp al, ASCII_TAB
        je .tab
        mov ah, [bx + vt_t.attr]
        call vt_cell_offset
        mov es, [bx + vt_t.grid_seg]
        mov [es:di], ax                 ; the character and its attribute, in one word
        call vt_draw_cell
        inc dl
        cmp dl, [bx + vt_t.cols]
        jb .done
        xor dl, dl                      ; wrap to the next row
        jmp .down
.cr:    xor dl, dl
        jmp .done
.tab:   or dl, VT_TAB_MASK              ; on to the next multiple of 8 (wrapping like any character)
        inc dl
        cmp dl, [bx + vt_t.cols]
        jb .done
        xor dl, dl
        jmp .down
.bs:    test dl, dl
        jz .bs_up
        dec dl
        jmp .done
.bs_up: test dh, dh
        jz .done                        ; already at the top left: nowhere to go
        dec dh
        mov dl, [bx + vt_t.cols]
        dec dl
        jmp .done
.down:  inc dh
        cmp dh, [bx + vt_t.rows]
        jb .done
        dec dh
        call vt_scroll
.done:  mov [bx + vt_t.col], dx
        call vt_cursor_show
        pop es
        pop di
        pop dx
        pop bx
        pop ax
        ret

; vt_scroll: move every row of a terminal up one, blank its last row, and show the same on the screen. The cursor
; must be hidden (vt_putc hides it).
;   in:  BX = the terminal
;   out: nothing
vt_scroll:
        call vt_scroll_grid
        jmp vt_scroll_screen

; vt_scroll_grid: move every row of a terminal's grid up one and blank its last row (the grid only).
;   in:  BX = the terminal
;   out: nothing
vt_scroll_grid:
        push ax
        push cx
        push si
        push di
        push ds
        push es
        mov al, [bx + vt_t.rows]
        dec al
        mov ah, VT_COLS
        mul ah
        mov cx, ax                      ; CX = the cells of rows 1 to the last
        mov al, ' '
        mov ah, [bx + vt_t.attr]        ; read before DS moves away from the kernel's data
        mov di, [bx + vt_t.grid_off]    ; to row 0
        mov si, di
        add si, VT_ROW_BYTES            ; from row 1
        mov es, [bx + vt_t.grid_seg]
        mov ds, [bx + vt_t.grid_seg]
        rep movsw                       ; MOVSW copies a word from DS:SI to ES:DI
        mov cx, VT_COLS                 ; DI is now at the last row: blank it
        rep stosw
        pop es
        pop ds
        pop di
        pop si
        pop cx
        pop ax
        ret

; vt_blank: fill a terminal's grid with spaces in its current attribute, and paint the screen to match.
;   in:  BX = the terminal
;   out: nothing
vt_blank:
        call vt_blank_grid
        jmp vt_blank_screen

; vt_blank_grid: fill a terminal's whole grid (VT_ROWS rows of VT_COLS) with spaces in its current attribute.
;   in:  BX = the terminal
;   out: nothing
vt_blank_grid:
        push ax
        push cx
        push di
        push es
        mov es, [bx + vt_t.grid_seg]
        mov di, [bx + vt_t.grid_off]
        mov al, ' '
        mov ah, [bx + vt_t.attr]
        mov cx, VT_COLS * VT_ROWS
        rep stosw                       ; store AX at ES:DI, CX times, DI += 2 each time
        pop es
        pop di
        pop cx
        pop ax
        ret

; vt_cell_offset: a cell's place in a terminal's grid: its offset plus (row * 80 + col) * 2.
;   in:  BX = the terminal, DH = the row, DL = the column
;   out: DI = the offset (in the segment grid_seg)
vt_cell_offset:
        push ax
        mov al, dh
        mov ah, VT_COLS
        mul ah                          ; AX = AL * AH
        add al, dl
        adc ah, 0                       ; carry the addition into the high byte
        shl ax, 1                       ; two bytes a cell (shl by 1 is an 8086 instruction)
        add ax, [bx + vt_t.grid_off]
        mov di, ax
        pop ax
        ret
