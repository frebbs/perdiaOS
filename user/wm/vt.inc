; user/wm/vt.inc: the window server's terminals: grids of character cells, their cursors, and the text written to them.
;
; Job: the terminal emulator's half that keeps the text (user/wm/vt_draw.inc draws it). Each terminal window of the
; window server (docs/GUI.md) is a pseudo-terminal (kernel/fs/pty.inc) whose output the server reads and writes here:
; a vt_t record holds the terminal's GRID of character cells, its size in cells, its cursor, the attribute of what is
; written next, the state of its ANSI reader (user/wm/ansi.inc), where on the screen it is drawn, and its SESSION (the
; master's descriptor, the terminal's number, the first process: user/wm/term.inc). The routines act on the terminal
; vt_this names (vt_select), as the kernel's do (kernel/vt.inc, which these are lifted from).
;
; A GRID is VT_COLS (80) cells a row and up to VT_ROWS rows, two bytes a cell in the VGA text screen's layout: the
; character, then its attribute (low 4 bits the foreground colour, high 4 bits the background; 07h grey on black).
; The cell at (row, col) is at grid + (row * 80 + col) * 2 whatever the terminal's own width: a narrower terminal
; uses the first cols cells of each row, and the cells beyond are kept blank. The grids are in the server's SECOND
; SEGMENT (wm_mem: /dev/fb0's FBIOMEM, kernel/fs/fb.inc), since seven grids of 4800 bytes do not fit beside the
; server's code; it is just their size (VT_SEGMENT_BYTES). It starts with a header the tests read (tests/boot_test.py,
; --tty N, which finds the block through the kernel's fb_mem_unit): the 16 bytes of VT_MAGIC, then a table of words,
; for each N the offset of ttyN's grid (0: none).
;
; WRITING NEVER DRAWS (decided 2026-12-07, docs/GUI.md, "Speed"). vt_putc and the others change the grid and note
; WHAT CHANGED: for each row the span of columns written since the screen last matched (vt_t.spans), how many rows
; the text has scrolled up since then (vt_t.scroll), or "everything" (VT_ALL); VT_TOUCHED says there is something to
; show. vt_flush (user/wm/vt_draw.inc) then makes the screen match in one go: the pixels move up once by all the
; rows scrolled (a JUMP SCROLL: a hundred lines of output are one move, or none when everything has scrolled away)
; and only the changed spans are drawn, a row at a time. The server calls it when it has read all the output that
; was waiting (user/wm/term.inc). Nothing is noted while a terminal is off the screen (VT_SHOWN clear): it is drawn
; whole when it comes back (vt_repaint).
; vt_place moves and sizes a terminal: the grid keeps the text that still fits (its rows go up when the cursor's row
; would fall off the bottom, as a terminal's do when it shrinks), and the cells outside the new size are blanked.
; Every routine keeps every register.

VT_COLS             equ 80              ; a grid row's cells, whatever the terminal's width
VT_ROWS             equ GFX_TEXT_ROWS
VT_ROW_BYTES        equ VT_COLS * 2
VT_GRID_BYTES       equ VT_ROW_BYTES * VT_ROWS
VT_MAX              equ 7               ; terminals at most: the seven units a pseudo-terminal can be, tty2-tty8
VT_TTY_MAX          equ 9               ; the table's entries: tty0 (none) to tty8
VT_MAGIC_SIZE       equ 16
VT_TABLE            equ VT_MAGIC_SIZE   ; the table of grids, after the magic
VT_GRIDS_FIRST      equ 64              ; the first grid
VT_ANSI_PARAMS      equ 4               ; numbers an escape sequence may carry (user/wm/ansi.inc)
VT_USED             equ 0x01            ; flags: the record is a terminal
VT_SHOWN            equ 0x02            ;   it is on the screen: what is written is noted, and drawn by vt_flush
VT_TOUCHED          equ 0x04            ;   the screen no longer matches the grid (or the cursor has moved)
VT_ALL              equ 0x08            ;   ... anywhere: vt_flush draws every cell
VT_SPAN_NONE        equ 0x00FF          ; a row's span when nothing of it changed: first FFh, end 0
ATTR_NORMAL         equ 0x07            ; light grey on black
ATTR_BG_SHIFT       equ 4               ; the background is the attribute's high 4 bits
ASCII_BS            equ 8
ASCII_TAB           equ 9
ASCII_LF            equ 10
ASCII_CR            equ 13
VT_TAB_MASK         equ 7               ; tab stops every 8 columns

VT_SEGMENT_BYTES    equ VT_GRIDS_FIRST + VT_MAX * VT_GRID_BYTES  ; the second segment's size, asked of FBIOMEM
%if VT_SEGMENT_BYTES > 0xFFFF
%error "the grids do not fit the second segment"
%endif

; One terminal, and its session.
struc vt_t
    .flags      resb 1                  ; VT_USED, VT_SHOWN
    .attr       resb 1                  ; the attribute of what vt_putc writes next (ESC [ ... m changes it)
    .col        resb 1                  ; the cursor: column, then row (read together as one word: DL, DH)
    .row        resb 1
    .cols       resb 1                  ; the size in cells: at most VT_COLS x VT_ROWS
    .rows       resb 1
    .grid_seg   resw 1                  ; where the grid is: the second segment's selector...
    .grid_off   resw 1                  ; ...and its offset there
    .origin     resw 1                  ; the offset in the planes of the top-left cell's first byte
    .ansi_state resb 1                  ; user/wm/ansi.inc's reader
    .ansi_count resb 1
    .ansi_params resb VT_ANSI_PARAMS
    .master     resw 1                  ; the session (user/wm/term.inc): the master's descriptor,
    .number     resb 1                  ;   n of /dev/ttyn,
    .session    resb 1                  ;   TERM_* flags,
    .pid        resw 1                  ;   the first process (0 once collected),
    .mouse_group resw 1                 ;   the foreground group when a mouse mode was set (user/wm/term_mouse.inc),
    .command    resw 1                  ;   the command it was opened for (in wm_exec_text), or 0 for a shell,
    .program    resb PROC_NAME_MAX      ;   and the name of the program in its foreground (the title bar's: user/wm/term.inc)
    .scroll     resb 1                  ; rows the grid has scrolled up since the screen matched it (vt_flush)
    .cost       resb 1                  ; the jiffies its last flush took to draw (user/wm/term.inc paces by it)
    .flushed_at resw 1                  ; the jiffy (low word) of its last flush
    .spans      resw VT_ROWS            ; each row's changed cells: the first column, then the column after the last
endstruc

        section .rodata
vt_magic            db "perdiaOS wm vt", 0, 0   ; (VT_MAGIC_SIZE bytes)

        section .data
vt_this             dw 0                ; the terminal the routines act on

        section .bss
vt_table            resb VT_MAX * vt_t_size
vt_table_end:

        section .text

; vt_init: the second segment's header: the magic and an empty table of grids.
;   in:  wm_mem
;   out: nothing
vt_init:
        push cx
        push si
        push di
        push es
        mov es, [wm_mem]
        mov si, vt_magic
        xor di, di
        mov cx, VT_MAGIC_SIZE
        rep movsb
        xor al, al
        mov cx, VT_GRIDS_FIRST - VT_MAGIC_SIZE
        rep stosb
        pop es
        pop di
        pop si
        pop cx
        ret

; vt_publish: say in the second segment's table where ttyN's grid is (for the tests), or that it has none.
;   in:  BX = the terminal, AL = N, AH = 0 to take the entry away (else it names the terminal's grid)
;   out: nothing
vt_publish:
        push ax
        push di
        push es
        mov es, [wm_mem]
        mov di, ax
        and di, 0xFF
        shl di, 1
        add di, VT_TABLE
        test ah, ah
        mov ax, 0                       ; (the flags kept)
        jz .store
        mov ax, [bx + vt_t.grid_off]
.store: mov [es:di], ax
        pop es
        pop di
        pop ax
        ret

; vt_select: make another terminal the one the routines act on.
;   in:  BX = the terminal (a vt_t)
;   out: BX = the terminal that was selected before
vt_select:
        xchg bx, [vt_this]
        ret

; vt_open: open a terminal, with an empty grid of its own, not yet on the screen and not yet placed (80 x VT_ROWS).
; Terminal n's grid is always at VT_GRIDS_FIRST + n * VT_GRID_BYTES of the server's second segment.
;   in:  nothing
;   out: CF clear and BX = the terminal (a free one); or CF set when all VT_MAX are in use
vt_open:
        push ax
        push cx
        push di
        mov bx, vt_table
        mov ax, VT_GRIDS_FIRST          ; AX = its grid's offset
.find:  test byte [bx + vt_t.flags], VT_USED
        jz .found
        add bx, vt_t_size
        add ax, VT_GRID_BYTES
        cmp bx, vt_table_end
        jb .find
        stc
        jmp .done
.found: mov di, bx                      ; the record from zero...
        mov cx, vt_t_size
        push ax
        xor al, al
        rep stosb
        pop ax
        mov byte [bx + vt_t.flags], VT_USED
        mov byte [bx + vt_t.attr], ATTR_NORMAL
        mov byte [bx + vt_t.cols], VT_COLS
        mov byte [bx + vt_t.rows], VT_ROWS
        mov cx, [wm_mem]
        mov [bx + vt_t.grid_seg], cx
        mov [bx + vt_t.grid_off], ax
        call vt_blank_grid
        call vt_spans_clear
        clc
.done:  pop di
        pop cx
        pop ax
        ret

; vt_close: give a terminal's record and grid back. It must not be on the screen, nor the one selected.
;   in:  BX = the terminal
;   out: nothing
vt_close:
        cmp bx, [vt_focus]
        jne .free
        push bx
        xor bx, bx
        call vt_set_focus               ; its cursor goes with it
        pop bx
.free:  mov byte [bx + vt_t.flags], 0
        ret

; vt_place: move and size a terminal: its top-left cell's place on the screen and its size. The grid keeps what fits
; (see the file's header); nothing is drawn: the caller repaints (vt_repaint) once the terminal is shown.
;   in:  BX = the terminal, AL = 0, DI = the plane offset of its top-left cell, CL = its columns (1 to VT_COLS), CH =
;        its rows (1 to VT_ROWS)
;   out: nothing
vt_place:
        call vt_cursor_hide
        mov [bx + vt_t.origin], di
        call vt_resize
        call vt_cursor_show
        ret

; vt_resize: give a terminal a new size in cells: scroll its grid up while the cursor's row would be past the new
; last row, keep the cursor inside, and blank every cell outside the new size.
;   in:  BX = the terminal, CL = the columns, CH = the rows
;   out: nothing
vt_resize:
        push ax
        push cx
        push dx
        push di
        push es
.fit:   cmp [bx + vt_t.row], ch
        jb .fits
        call vt_scroll_grid
        dec byte [bx + vt_t.row]
        jmp .fit
.fits:  mov [bx + vt_t.cols], cl
        mov [bx + vt_t.rows], ch
        cmp [bx + vt_t.col], cl
        jb .blank
        mov [bx + vt_t.col], cl
        dec byte [bx + vt_t.col]
.blank: mov es, [bx + vt_t.grid_seg]
        mov al, ' '
        mov ah, ATTR_NORMAL             ; (the default, not vt_t.attr: bands of ESC[44m must not appear)
        xor dx, dx                      ; DH = the row
.row:   push cx
        mov dl, cl                      ; from the first column past the width...
        cmp dh, ch
        jb .tail
        xor dl, dl                      ; ...or, below the last row, the whole row
.tail:  push dx
        call vt_cell_offset
        pop dx
        mov cl, VT_COLS
        sub cl, dl
        xor ch, ch
        rep stosw
        pop cx
        inc dh
        cmp dh, VT_ROWS
        jb .row
        pop es
        pop di
        pop dx
        pop cx
        pop ax
        ret

; vt_clear: blank every cell (a space in the current attribute) and put the cursor top left.
;   in:  nothing
;   out: nothing
vt_clear:
        push bx
        mov bx, [vt_this]
        call vt_blank
        mov word [bx + vt_t.col], 0
        pop bx
        ret

; vt_clear_keep_cursor: blank every cell, and leave the cursor where it is (what ANSI's ESC [2J does).
;   in:  nothing
;   out: nothing
vt_clear_keep_cursor:
        push bx
        mov bx, [vt_this]
        call vt_blank
        pop bx
        ret

; vt_set_cursor: move the cursor; a row or column past the edge is taken as the last one.
;   in:  DH = the row, DL = the column (from 0)
;   out: nothing
vt_set_cursor:
        push bx
        push dx
        mov bx, [vt_this]
        cmp dh, [bx + vt_t.rows]
        jb .row
        mov dh, [bx + vt_t.rows]
        dec dh
.row:   cmp dl, [bx + vt_t.cols]
        jb .col
        mov dl, [bx + vt_t.cols]
        dec dl
.col:   mov [bx + vt_t.col], dx
        or byte [bx + vt_t.flags], VT_TOUCHED   ; (the cursor is drawn at its new place by vt_flush)
        pop dx
        pop bx
        ret

; vt_putc: AL to the terminal at the cursor. Understands four control characters, as a teletype does:
;   13 (CR) back to column 0;  10 (LF) down one row;  8 (BS) back one cell, to the end of the row above at column 0;
;   9 (Tab) on to the next column that is a multiple of 8.
; Any other byte is written as a character. Past the last column the text wraps; past the last row it scrolls.
; Only the grid changes, and the notes of what changed (the file's header): vt_flush draws.
;   in:  AL = the character
;   out: nothing
vt_putc:
        push ax
        push bx
        push dx
        push di
        push es
        mov bx, [vt_this]
        or byte [bx + vt_t.flags], VT_TOUCHED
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
        mov al, dh
        xor ah, ah
        shl ax, 1
        mov di, ax
        lea di, [bx + di + vt_t.spans]  ; DI = the row's span: it grows to hold this column
        cmp dl, [di]
        jae .first
        mov [di], dl
.first: inc dl
        cmp dl, [di + 1]
        jbe .last
        mov [di + 1], dl
.last:  cmp dl, [bx + vt_t.cols]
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
        pop es
        pop di
        pop dx
        pop bx
        pop ax
        ret

; vt_put_run: the fast way for what a terminal mostly gets, plain text: write the printable characters at the start
; of some bytes to the selected terminal's row, as vt_putc would one by one, up to the row's last column but one (the
; character that fills a row wraps, which vt_putc does).
;   in:  SI = the bytes, CX = how many (1 or more)
;   out: AX = how many were written (0: the first is not plain text, or the cursor is in the last column: vt_putc's)
vt_put_run:
        push bx
        push cx
        push dx
        push si
        push di
        push es
        mov bx, [vt_this]
        mov dx, [bx + vt_t.col]         ; DL = the column, DH = the row
        mov al, [bx + vt_t.cols]
        dec al
        sub al, dl                      ; AL = the cells before the row's last
        jbe .none
        xor ah, ah
        cmp cx, ax
        jbe .room
        mov cx, ax                      ; CX = the most that may be written
.room:  call vt_cell_offset
        mov es, [bx + vt_t.grid_seg]
        mov ah, [bx + vt_t.attr]
        push si
.char:  lodsb
        cmp al, ' '
        jb .end                         ; a control character or ESC: the run's end
        stosw                           ; the character and its attribute
        loop .char
        inc si
.end:   dec si
        pop ax
        sub si, ax
        mov ax, si                      ; AX = the characters written
        test ax, ax
        jz .done
        or byte [bx + vt_t.flags], VT_TOUCHED
        mov cl, dh
        xor ch, ch
        shl cx, 1
        mov di, cx
        lea di, [bx + di + vt_t.spans]  ; the row's span grows to hold them
        cmp dl, [di]
        jae .first
        mov [di], dl
.first: add dl, al
        cmp dl, [di + 1]
        jbe .last
        mov [di + 1], dl
.last:  mov [bx + vt_t.col], dl
        jmp .done
.none:  xor ax, ax
.done:  pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; vt_scroll: move every row of a terminal up one and blank its last row, in the grid; for the screen, note one more
; row scrolled, move the rows' spans up with their rows, and take the new last row as changed. Once half the rows
; have scrolled away since the screen matched, moving the others' pixels (a read and a write of video memory a
; byte) saves nothing over drawing them (a write a byte): the terminal is drawn whole (VT_ALL).
;   in:  BX = the terminal
;   out: nothing
vt_scroll:
        call vt_scroll_grid
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        test byte [bx + vt_t.flags], VT_ALL
        jnz .done
        push ax
        push cx
        push si
        push di
        inc byte [bx + vt_t.scroll]
        mov al, [bx + vt_t.scroll]
        shl al, 1
        cmp al, [bx + vt_t.rows]
        jb .spans                       ; (less than half the rows are new: the others' pixels are worth moving)
        or byte [bx + vt_t.flags], VT_ALL
        jmp .noted
.spans: push es
        push ds
        pop es                          ; ES = DS: the spans are in the server's data. The caller may hold a grid's
        lea di, [bx + vt_t.spans]       ;   segment in ES (vt_putc does): a copy through it wrote into that segment,
        lea si, [di + 2]                ;   past its limit on a 286 (#GP) or over a grid's cells where the limit is not
        xor ch, ch                      ;   checked (QEMU)
        mov cl, [bx + vt_t.rows]
        dec cx
        rep movsw
        mov ah, [bx + vt_t.cols]
        xor al, al
        mov [di], ax                    ; the last row: all of it
        pop es
.noted: pop di
        pop si
        pop cx
        pop ax
.done:  ret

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

; vt_blank: fill a terminal's grid with spaces in its current attribute; the screen is to be drawn whole.
;   in:  BX = the terminal
;   out: nothing
vt_blank:
        call vt_blank_grid
; vt_touch_all: note that every cell of a terminal on the screen is to be drawn again (vt_flush does it).
;   in:  BX = the terminal
;   out: nothing
vt_touch_all:
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .done
        or byte [bx + vt_t.flags], VT_TOUCHED | VT_ALL
.done:  ret

; vt_spans_clear: note that the screen matches a terminal's grid: no span, no row scrolled, nothing to flush.
;   in:  BX = the terminal
;   out: nothing
vt_spans_clear:
        push ax
        push cx
        push di
        and byte [bx + vt_t.flags], ~(VT_TOUCHED | VT_ALL) & 0xFF
        mov byte [bx + vt_t.scroll], 0
        lea di, [bx + vt_t.spans]
        mov ax, VT_SPAN_NONE
        mov cx, VT_ROWS
        rep stosw
        pop di
        pop cx
        pop ax
        ret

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
