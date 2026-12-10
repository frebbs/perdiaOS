; user/bin/life.asm: /apps/bin/life, John Conway's Game of Life in a window of its own.
;
; Job: a grid of cells, each alive or dead, that changes a GENERATION at a time by Conway's rules (1970): a live cell
; with two or three live neighbours (of the eight round it) lives on, a dead cell with exactly three comes alive, and
; every other cell is dead in the next generation. From a few cells come gliders that travel, guns that make them,
; and patterns that grow, settle or die. The program shows how a graphical program animates cheaply:
;   - the grid is sized from the window's inside (cells of LIFE_CELL pixels, at most LIFE_COLS_MAX x LIFE_ROWS_MAX), so
;     it fills a tile of any size; a new size keeps the cells that still fit (a half screen holds 50 x 70 cells);
;   - each generation is worked out from the grid into a second grid, then copied back: a cell is a byte (0 or 1),
;     and both grids have a GHOST border of one cell, filled before each generation with the cells of the opposite
;     edge, so the edges wrap round (a glider leaving on the right comes back on the left) and the loop that counts
;     neighbours never has to test for an edge;
;   - only the cells that changed are drawn, each a small filled square, in batches of requests (libgfx), with the
;     generation's number in the top-left corner; an expose draws everything again;
;   - a timer event every LIFE_TICKS jiffies (four a second) runs the next generation; the window manager drops
;     timer events a slow machine cannot keep up with, so it never falls behind.
; It starts with three classic patterns (Gosper's glider gun, the R-pentomino and a pulsar), those that fit.
; Keys: space pauses and goes on, n runs one generation while paused, r fills the grid with a random soup, c clears
; it and puts the patterns back; q, Esc or the window's close (Alt+Q) end it.
; "life N" ends by itself after N generations (the demonstration's tour starts it so). Memory: two grids of
; (104 + 2) x (76 + 2) bytes, 16 KB of the program's 64 KB.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC time, puts, complain, str_parse_uint
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event

LIFE_CELL           equ 6               ; a cell's pitch in pixels (life_pixels multiplies by it),
LIFE_DOT            equ 5               ; and the square drawn in it (a pixel of gap between cells)
LIFE_COLS_MAX       equ 104             ; the largest grid (a whole 640 x 480 screen holds no more)
LIFE_ROWS_MAX       equ 76
LIFE_MIN            equ 3               ; a grid narrower or lower than this is not run
LIFE_STRIDE_MAX     equ LIFE_COLS_MAX + 2
LIFE_GRID_SIZE      equ LIFE_STRIDE_MAX * (LIFE_ROWS_MAX + 2)
LIFE_TOP            equ GFX_TEXT_HEIGHT ; the line of the counter, above the grid
LIFE_TICKS          equ 25              ; jiffies between two generations: four a second
LIFE_SOUP           equ 80              ; a random cell is alive when a random byte is below this (31 %)
LIFE_RANDOM_MUL     equ 25173           ; the random numbers' recurrence: x = x * 25173 + 13849 (mod 65536)
LIFE_RANDOM_ADD     equ 13849
LIFE_STATUS_LEN     equ 16              ; "Gen 12345 paused"
LIFE_PAUSED_AT      equ 10              ; where "paused" goes in it
LIFE_HELP_X         equ 18 * 8          ; the keys' help, right of the counter
COLOUR_LIVE         equ 10              ; lime
KEY_ESC             equ 27
EXIT_USAGE          equ 1

        section .rodata
life_title          db "Life", 0
life_class          db "life", 0
life_device         db "/dev/win", 0
life_name           db "life", 0
life_usage          db "usage: life [generations]", 13, 10, 0
life_gen_text       db "Gen ", 0
life_paused_text    db "paused", 0
life_help           db "space pause  n step  r random  c patterns  q quit", 0
LIFE_HELP_LEN       equ $ - life_help - 1
; The patterns: their width and height, their live cells' count, then each cell's column and row in the pattern.
life_gun            db 36, 9, 36    ; Bill Gosper's glider gun (1970): a glider every 30 generations
                    db 24,0, 22,1, 24,1, 12,2, 13,2, 20,2, 21,2, 34,2, 35,2, 11,3, 15,3, 20,3, 21,3, 34,3, 35,3
                    db 0,4, 1,4, 10,4, 16,4, 20,4, 21,4, 0,5, 1,5, 10,5, 14,5, 16,5, 17,5, 22,5, 24,5
                    db 10,6, 16,6, 24,6, 11,7, 15,7, 12,8, 13,8
life_rpent          db 3, 3, 5      ; the R-pentomino: five cells that take 1103 generations to settle
                    db 1,0, 2,0, 0,1, 1,1, 1,2
life_pulsar         db 13, 13, 48   ; the pulsar: an oscillator of period 3
                    db 2,0, 3,0, 4,0, 8,0, 9,0, 10,0, 2,5, 3,5, 4,5, 8,5, 9,5, 10,5
                    db 2,7, 3,7, 4,7, 8,7, 9,7, 10,7, 2,12, 3,12, 4,12, 8,12, 9,12, 10,12
                    db 0,2, 0,3, 0,4, 5,2, 5,3, 5,4, 7,2, 7,3, 7,4, 12,2, 12,3, 12,4
                    db 0,8, 0,9, 0,10, 5,8, 5,9, 5,10, 7,8, 7,9, 7,10, 12,8, 12,9, 12,10

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
life_grid           resb LIFE_GRID_SIZE ; this generation: row r, column c at r * stride + c (1-based; 0 and the
life_next           resb LIFE_GRID_SIZE ; last + 1 are the ghosts); the next generation, the same way
LIFE_DELTA          equ life_next - life_grid
cols                resw 1              ; the grid's size (0: none yet, or the window is too small)
rows                resw 1
stride              resw 1              ; cols + 2: a row's bytes
origin_x            resw 1              ; the first cell's top-left corner in the window
origin_y            resw 1
generation          resw 1
limit               resw 1              ; the generations to run, 0: no end
seed                resw 1              ; the random numbers' state
paused              resb 1
seeded              resb 1              ; the patterns have been put in a grid once
status              resb LIFE_STATUS_LEN + 1

        section .text

; main: read the argument, open the window and run its event loop until it is closed or the generations are done.
;   in:  CX = argc, SI = argv
;   out: AX = 0; 1 when the argument is not a number or the window cannot be opened
main:
        cmp cx, 2
        jb .open
        ja .usage
        mov si, [si + 2]                ; argv[1]: the generations
        call str_parse_uint
        jc .usage
        cmp byte [si], 0
        jne .usage
        mov [limit], ax
.open:  xor bx, bx
        call time                       ; the random numbers start from the time
        xor ax, dx
        mov [seed], ax
        mov bx, window
        mov si, life_title
        mov di, life_class
        call win_open
        jnc .opened
        mov si, life_device
        mov di, life_name
        call complain
        mov ax, EXIT_USAGE
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
        mov bx, window
        mov cx, LIFE_TICKS
        call win_timer
.loop:  mov bx, window
        call win_next_event             ; AL = what happened, CL = a key's character
        jc .quit
        cmp al, WIN_EV_EXPOSE
        je .expose
        cmp al, WIN_EV_TIMER
        je .tick
        cmp al, WIN_EV_CLOSE
        je .quit
        cmp al, WIN_EV_KEY
        jne .loop
        call life_key                   ; CF set: quit
        jnc .loop
        jmp .quit
.expose:
        call life_layout
        call life_paint
        jmp .loop
.tick:  cmp byte [paused], 0
        jne .loop
        call life_generation            ; CF set: the last generation is done
        jnc .loop
.quit:  mov bx, window
        call win_close
        xor ax, ax
        ret
.usage: mov si, life_usage
        call puts
        mov ax, EXIT_USAGE
        ret

; life_key: answer a key: space pauses or goes on, n steps, r a random soup, c the patterns, q and Esc end.
;   in:  CL = the key's character
;   out: CF set when the program should end (q, Esc, or the last generation done by n); AX, BX, CX, DX, SI, DI changed
life_key:
        call char_lower_cl
        cmp cl, 'q'
        je .quit
        cmp cl, KEY_ESC
        je .quit
        cmp cl, ' '
        je .pause
        cmp cl, 'n'
        je .step
        cmp cl, 'r'
        je .soup
        cmp cl, 'c'
        je .patterns
        clc
        ret
.quit:  stc
        ret
.pause: xor byte [paused], 1
        call life_status
        clc
        ret
.step:  cmp byte [paused], 0
        je .none
        jmp life_generation
.soup:  call life_soup
        jmp .paint
.patterns:
        call life_patterns
.paint: call life_paint
.none:  clc
        ret

; char_lower_cl: a capital letter in CL made small (the shift key does not matter to the keys).
;   in:  CL = a character
;   out: CL = the same, small when it was a capital
char_lower_cl:
        cmp cl, 'A'
        jb .done
        cmp cl, 'Z'
        ja .done
        add cl, 'a' - 'A'
.done:  ret

; life_layout: size the grid from the window's inside: as many cells as fit under the counter's line (at most
; LIFE_COLS_MAX x LIFE_ROWS_MAX), centred; keep the cells that still fit when the size changes, and put the patterns
; in the first grid.
;   in:  nothing (win_t.w and .h: the inside's size)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_layout:
        mov bx, LIFE_CELL
        mov ax, [window + win_t.w]
        xor dx, dx
        div bx                          ; AX = the columns that fit
        cmp ax, LIFE_COLS_MAX
        jbe .rows
        mov ax, LIFE_COLS_MAX
.rows:  mov cx, ax
        mov ax, [window + win_t.h]
        sub ax, LIFE_TOP
        jns .fit
        xor ax, ax
.fit:   xor dx, dx
        div bx                          ; AX = the rows that fit
        cmp ax, LIFE_ROWS_MAX
        jbe .small
        mov ax, LIFE_ROWS_MAX
.small: mov dx, ax                      ; DX = the rows, CX = the columns
        cmp cx, LIFE_MIN
        jb .none
        cmp dx, LIFE_MIN
        jae .place
.none:  xor cx, cx
        xor dx, dx
.place: mov ax, cx                      ; the grid centred: origin_x = (w - cols * LIFE_CELL) / 2
        call life_pixels
        neg ax
        add ax, [window + win_t.w]
        sar ax, 1
        mov [origin_x], ax
        mov ax, dx                      ; origin_y = LIFE_TOP + (h - LIFE_TOP - rows * LIFE_CELL) / 2
        call life_pixels
        neg ax
        add ax, [window + win_t.h]
        sub ax, LIFE_TOP
        sar ax, 1
        add ax, LIFE_TOP
        mov [origin_y], ax
        mov ax, cx
        cmp ax, [cols]
        jne .regrid
        cmp dx, [rows]
        je .done
.regrid:
        call life_regrid
        cmp word [cols], 0
        je .done
        cmp byte [seeded], 0
        jne .done
        mov byte [seeded], 1
        call life_patterns
.done:  ret

; life_pixels: cells to pixels: a count of cells times LIFE_CELL (6: twice, then three times that).
;   in:  AX = the cells
;   out: AX = the pixels
life_pixels:
        shl ax, 1
        push bx
        mov bx, ax
        shl ax, 1
        add ax, bx
        pop bx
        ret

; life_regrid: give the grid a new size, keeping the cells of the old one that are in both (the top-left part).
;   in:  AX = the new columns, DX = the new rows (0 and 0: no grid)
;   out: nothing; cols, rows and stride set; AX, BX, CX, DX, SI, DI changed
life_regrid:
        push ax
        push dx
        mov di, life_next
        mov cx, LIFE_GRID_SIZE
        xor al, al
        rep stosb
        pop dx
        pop ax
        mov bx, [cols]                  ; BX = the columns to keep, the smaller count
        cmp bx, ax
        jbe .rows
        mov bx, ax
.rows:  mov cx, [rows]                  ; CX = the rows to keep
        cmp cx, dx
        jbe .keep
        mov cx, dx
.keep:  mov [cols], ax
        mov [rows], dx
        inc ax
        inc ax                          ; AX = the new stride
        mov dx, [stride]                ; DX = the old one
        mov [stride], ax
        jcxz .copy
        push ax
        push dx
        mov si, life_grid
        mov di, life_next
.row:   add si, dx                      ; the next row in each (row 0 is a ghost)
        add di, ax
        push cx
        push si
        push di
        inc si                          ; column 1
        inc di
        mov cx, bx
        rep movsb
        pop di
        pop si
        pop cx
        loop .row
        pop dx
        pop ax
.copy:  mov si, life_next
        mov di, life_grid
        mov cx, LIFE_GRID_SIZE / 2
        rep movsw
        ret

; life_clear: an empty grid, at generation 0.
;   in:  nothing
;   out: nothing; AX, CX, DI changed
life_clear:
        mov di, life_grid
        mov cx, LIFE_GRID_SIZE / 2
        xor ax, ax
        rep stosw
        mov [generation], ax
        ret

; life_patterns: an empty grid with the glider gun at the top left, a pulsar at the bottom right and the
; R-pentomino at the bottom left, each where it fits.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_patterns:
        call life_clear
        mov si, life_gun
        mov cx, 2
        mov dx, cx
        call life_place
        mov si, life_pulsar
        mov cx, [cols]
        sub cx, 14
        mov dx, [rows]
        sub dx, 14
        call life_place
        mov si, life_rpent
        mov cx, [cols]
        shr cx, 1
        shr cx, 1
        mov dx, [rows]
        sub dx, 6
        jmp life_place

; life_place: put a pattern in the grid, its top-left cell at a column and row, when it fits there whole with an
; empty column and row after it (so that it does not touch the opposite edge, where the grid wraps).
;   in:  SI = the pattern (width, height, count, then the cells' column and row), CX = the column, DX = the row
;        (1-based; signed: a place left of or above the grid does not fit)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_place:
        cmp cx, 1
        jl .done
        cmp dx, 1
        jl .done
        mov al, [si]                    ; the last column: CX + width - 1 must be in the grid
        xor ah, ah
        add ax, cx                      ; (AX = the column after the last)
        cmp ax, [cols]
        jg .done
        mov al, [si + 1]
        xor ah, ah
        add ax, dx
        cmp ax, [rows]
        jg .done
        mov ax, dx                      ; DI = the top-left cell's byte: row * stride + column
        mul word [stride]
        add ax, cx
        add ax, life_grid
        mov di, ax
        mov cl, [si + 2]
        xor ch, ch
        add si, 3
.cell:  lodsb                           ; the cell's column in the pattern,
        xor ah, ah
        mov bx, ax
        lodsb                           ; and its row
        mul byte [stride]               ; (a stride is under 256)
        add bx, ax
        mov byte [di + bx], 1
        loop .cell
.done:  ret

; life_soup: a grid of random cells, about LIFE_SOUP in 256 of them alive, at generation 0.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_soup:
        call life_clear
        mov dx, [rows]
        mov di, life_grid
.row:   test dx, dx
        jz .done
        add di, [stride]
        mov cx, [cols]
        mov bx, 1
.cell:  call life_random                ; AL = a random byte
        cmp al, LIFE_SOUP
        jae .next
        mov byte [di + bx], 1
.next:  inc bx
        loop .cell
        dec dx
        jmp .row
.done:  ret

; life_random: the next of a series of pseudo-random numbers (a linear congruential generator; its high byte is
; the most random part).
;   in:  nothing
;   out: AL = a random byte
life_random:
        push dx
        mov ax, [seed]
        mov dx, LIFE_RANDOM_MUL
        mul dx
        add ax, LIFE_RANDOM_ADD
        mov [seed], ax
        mov al, ah
        pop dx
        ret

; life_generation: the next generation: the ghost border filled, every cell's neighbours counted into life_next,
; each cell that changed drawn, the new grid copied back, and the counter drawn; all sent.
;   in:  nothing
;   out: CF set when the generations asked for ("life N") are done; AX, BX, CX, DX, SI, DI changed
life_generation:
        cmp word [cols], 0
        je .counted
        call life_wrap
        mov bx, [stride]                ; BX = a row's bytes: [SI + BX] is the cell under [SI]
        mov si, life_grid + 1           ; SI = the cell above the one worked out (row 0 for row 1)
        mov dx, 1                       ; DX = the row
.row:   push si
        mov di, si                      ; DI = the cell below: two rows under SI
        add di, bx
        add di, bx
        mov cx, 1                       ; CX = the column
.cell:  mov al, [si - 1]                ; the eight neighbours, each 0 or 1
        add al, [si]
        add al, [si + 1]
        add al, [si + bx - 1]
        add al, [si + bx + 1]
        add al, [di - 1]
        add al, [di]
        add al, [di + 1]
        mov ah, [si + bx]               ; AH = the cell now
        cmp al, 3
        je .alive                       ; three: alive, whatever it was
        cmp al, 2
        jne .dead
        mov al, ah                      ; two: as it was
        jmp .store
.alive: mov al, 1
        jmp .store
.dead:  xor al, al
.store: mov [si + bx + LIFE_DELTA], al
        cmp al, ah
        je .same
        call life_draw_cell
.same:  inc si
        inc di
        inc cx
        cmp cx, [cols]
        jbe .cell
        pop si
        add si, bx
        inc dx
        cmp dx, [rows]
        jbe .row
        mov si, life_next
        mov di, life_grid
        mov cx, LIFE_GRID_SIZE / 2
        rep movsw
.counted:
        inc word [generation]
        call life_status
        mov ax, [limit]
        test ax, ax
        jz .go_on
        cmp [generation], ax
        jae .last
.go_on: clc
        ret
.last:  stc
        ret

; life_wrap: fill the ghost border with the opposite edges' cells: column 0 gets the last column, the column after
; the last gets column 1, then row 0 gets the last row and the row after the last gets row 1 (with their ghosts, so
; the corners are the opposite corners).
;   in:  nothing
;   out: nothing; AX, CX, DX, SI, DI changed
life_wrap:
        mov dx, [rows]
        mov si, life_grid
.row:   add si, [stride]
        mov di, si
        add di, [cols]                  ; DI = the last column's cell
        mov al, [di]
        mov [si], al
        mov al, [si + 1]
        mov [di + 1], al
        dec dx
        jnz .row
        mov di, life_grid               ; row 0 = the last row
        mov ax, [rows]
        mul word [stride]
        mov si, ax
        add si, life_grid
        mov cx, [stride]
        rep movsb
        mov di, si                      ; the row after the last = row 1
        mov si, life_grid
        add si, [stride]
        mov cx, [stride]
        rep movsb
        ret

; life_draw_cell: one cell drawn, alive (a square in COLOUR_LIVE) or dead (the background).
;   in:  AL = 1 alive, 0 dead; CX = its column, DX = its row (1-based)
;   out: nothing
life_draw_cell:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        test al, al
        mov al, COLOUR_LIVE
        jnz .colour
        mov al, WIN_COLOUR_BACKGROUND
.colour:
        push ax
        mov ax, cx                      ; x = origin_x + (column - 1) * LIFE_CELL
        dec ax
        call life_pixels
        add ax, [origin_x]
        mov cx, ax
        mov ax, dx                      ; y = origin_y + (row - 1) * LIFE_CELL
        dec ax
        call life_pixels
        add ax, [origin_y]
        mov dx, ax
        pop ax
        mov bx, batch
        mov si, LIFE_DOT
        mov di, si
        call gfx_fill
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; life_paint: draw the whole window: the background, the keys' help when there is room for it, every live cell and
; the counter; all sent.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_paint:
        mov bx, batch
        mov al, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, [window + win_t.w]
        mov di, [window + win_t.h]
        call gfx_fill
        cmp word [window + win_t.w], LIFE_HELP_X + LIFE_HELP_LEN * 8
        jb .cells
        mov al, WIN_COLOUR_BORDER
        mov ah, WIN_COLOUR_BACKGROUND
        mov cx, LIFE_HELP_X
        xor dx, dx
        mov si, life_help
        call gfx_text
.cells: cmp word [cols], 0
        je .status
        mov si, life_grid
        mov dx, 1
.row:   add si, [stride]
        mov cx, 1
.cell:  mov bx, cx
        mov al, [si + bx]
        test al, al
        jz .next
        call life_draw_cell
.next:  inc cx
        cmp cx, [cols]
        jbe .cell
        inc dx
        cmp dx, [rows]
        jbe .row
.status:
        jmp life_status

; life_status: the counter, "Gen 123", and "paused" while paused, in the top-left corner; the batch sent.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
life_status:
        mov di, status                  ; the line, blank
        mov cx, LIFE_STATUS_LEN
        mov al, ' '
        rep stosb
        mov byte [di], 0
        mov si, life_gen_text
        mov di, status
.gen:   lodsb
        test al, al
        jz .number
        stosb
        jmp .gen
.number:
        mov ax, [generation]
        call life_decimal
        cmp byte [paused], 0
        je .draw
        mov si, life_paused_text
        mov di, status + LIFE_PAUSED_AT
.word:  lodsb
        test al, al
        jz .draw
        stosb
        jmp .word
.draw:  mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, status
        call gfx_text
        jmp gfx_flush

; life_decimal: a number in decimal, as few digits as it needs.
;   in:  AX = the number, DI = where the digits go
;   out: DI = past them; AX, CX, DX changed
life_decimal:
        push bx
        mov bx, 10
        xor cx, cx
.split: xor dx, dx
        div bx
        push dx                         ; the digits come out last first
        inc cx
        test ax, ax
        jnz .split
.put:   pop ax
        add al, '0'
        stosb
        loop .put
        pop bx
        ret

%include "user/libc/libc_shared.inc"
