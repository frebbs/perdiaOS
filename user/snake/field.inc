; user/snake/field.inc: /bin/snake's field: its cells sized to the window, the snake's body, the food, drawing a cell.
;
; Job: the playing field of user/bin/snake.asm, kept apart from the game's rules and keys. The field is a grid of
; COLS x ROWS square cells of CELL pixels: field_layout sizes it from the window's inside (CELL a twentieth of the
; smaller side, from SNAKE_CELL_MIN to SNAKE_CELL_MAX pixels; as many cells as fit, up to SNAKE_COLS_MAX x
; SNAKE_ROWS_MAX), centred under the text line, in a frame of the theme's accent colour.
; A CELL is named by a word: its column in the low byte, its row in the high one (DL = x, DH = y), so it fits one
; register and compares with one instruction. Two structures follow the snake:
;   - the BODY, a ring of cells from the tail to the head (field_push adds a head, field_pop_tail takes the tail),
;     so a step costs the same however long the snake is;
;   - the GRID, a byte per cell (1: the snake is on it), so "is this cell free" is one look, not a walk of the body.
; A cell is drawn as a square one pixel smaller than the cell (from SNAKE_GAP_MIN pixels on), so the snake's
; segments show apart; a cell is rubbed out by drawing it in the background's colour.
; The food is placed by snake_random's next number, at that cell or the first free one after it.

SNAKE_CELLS_ACROSS  equ 20              ; the smaller side holds about this many cells
SNAKE_CELL_MIN      equ 5               ; a cell's side in pixels
SNAKE_CELL_MAX      equ 16
SNAKE_GAP_MIN       equ 6               ; cells from this size on are drawn a pixel smaller
SNAKE_COLS_MAX      equ 64
SNAKE_ROWS_MAX      equ 48
SNAKE_FIELD_MIN     equ 6               ; fewer columns or rows than this: no game ("Window too small")
SNAKE_GRID_MAX      equ SNAKE_COLS_MAX * SNAKE_ROWS_MAX
SNAKE_LENGTH        equ 3               ; the snake at the start
SNAKE_GROW          equ 1               ; cells grown by a meal
SNAKE_COLOUR_HEAD   equ 11              ; yellow
SNAKE_COLOUR_BODY   equ 10              ; lime
SNAKE_COLOUR_FOOD   equ 9               ; rose
SNAKE_NO_FOOD       equ 0xFFFF          ; food's value when there is none (the field is full)
SNAKE_RANDOM_A      equ 25173           ; the generator: seed = seed * A + C (mod 65536), a full period
SNAKE_RANDOM_C      equ 13849
DIR_RIGHT           equ 0               ; directions, clockwise: a right turn is +1, a left turn +3 (mod 4)
DIR_DOWN            equ 1
DIR_LEFT            equ 2
DIR_UP              equ 3
DIR_MASK            equ 3
DIR_BACK            equ 2               ; XOR-ed into a direction: the opposite one

        section .rodata
; A step in each direction (DIR_*): what it adds to the column and to the row.
field_steps         db 1, 0,  0, 1,  -1, 0,  0, -1

        section .bss
win_w               resw 1              ; the window's inside the field was sized for
win_h               resw 1
fits                resb 1              ; 1: the field fits the window
dir                 resb 1              ; the way the snake goes (DIR_*)
cell                resw 1              ; a cell's side in pixels
cols                resw 1
rows                resw 1
cells               resw 1              ; cols * rows
field_x             resw 1              ; the field's top-left pixel in the window,
field_y             resw 1
field_w             resw 1              ;   and its size in pixels
field_h             resw 1
grow                resw 1              ; cells the snake has still to grow
head                resw 1              ; the body ring's head and tail, as indexes in body
tail                resw 1
food                resw 1              ; the food's cell, or SNAKE_NO_FOOD
food_on             resb 1              ; 1: there is food
seed                resw 1              ; snake_random's state
body                resw SNAKE_GRID_MAX ; the ring of cells (never longer than the field)
grid                resb SNAKE_GRID_MAX ; a byte per cell: 1 under the snake

        section .text

; field_layout: size the field from the window's inside (win_t.w and .h): the cells, their number, the field's place.
;   in:  nothing
;   out: nothing (fits = 0 when the window is too small); AX, BX, CX, DX changed
field_layout:
        mov ax, [window + win_t.w]
        mov [win_w], ax
        mov dx, [window + win_t.h]
        mov [win_h], dx
        mov byte [fits], 0
        sub ax, 2 * SNAKE_FRAME         ; AX = the width for the cells
        jle .done
        sub dx, SNAKE_TOP + 2 * SNAKE_FRAME     ; DX = the height for them
        jle .done
        push dx
        push ax
        cmp ax, dx                      ; the cell: the smaller side over SNAKE_CELLS_ACROSS
        jle .smaller
        mov ax, dx
.smaller:
        xor dx, dx
        mov bx, SNAKE_CELLS_ACROSS
        div bx
        cmp ax, SNAKE_CELL_MIN
        jae .min
        mov ax, SNAKE_CELL_MIN
.min:   cmp ax, SNAKE_CELL_MAX
        jbe .max
        mov ax, SNAKE_CELL_MAX
.max:   mov [cell], ax
        mov bx, ax
        pop ax                          ; the columns: the width over the cell
        xor dx, dx
        div bx
        cmp ax, SNAKE_COLS_MAX
        jbe .cols
        mov ax, SNAKE_COLS_MAX
.cols:  mov [cols], ax
        pop ax                          ; the rows
        xor dx, dx
        div bx
        cmp ax, SNAKE_ROWS_MAX
        jbe .rows
        mov ax, SNAKE_ROWS_MAX
.rows:  mov [rows], ax
        cmp ax, SNAKE_FIELD_MIN
        jb .done
        cmp word [cols], SNAKE_FIELD_MIN
        jb .done
        mul word [cols]
        mov [cells], ax
        mov ax, [cols]                  ; the field centred across,
        mul word [cell]
        mov [field_w], ax
        mov cx, [win_w]
        sub cx, ax
        shr cx, 1
        mov [field_x], cx
        mov ax, [rows]                  ; and down, under the text line
        mul word [cell]
        mov [field_h], ax
        mov cx, [win_h]
        sub cx, SNAKE_TOP + 2 * SNAKE_FRAME
        sub cx, ax
        shr cx, 1
        add cx, SNAKE_TOP + SNAKE_FRAME
        mov [field_y], cx
        mov byte [fits], 1
.done:  ret

; field_start: the field of a new game: the grid empty, the snake SNAKE_LENGTH cells long in the middle row from a
; quarter of the way across, going right, and the first food three quarters of the way across in its row.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, DI changed
field_start:
        mov di, grid
        mov cx, [cells]
        xor al, al
        rep stosb
        mov word [head], SNAKE_GRID_MAX - 1     ; (the first field_push wraps it round to 0)
        mov word [tail], 0
        mov word [grow], 0
        mov byte [dir], DIR_RIGHT
        mov ax, [rows]
        shr ax, 1
        mov dh, al                      ; the middle row
        mov ax, [cols]
        shr ax, 1
        shr ax, 1
        mov dl, al                      ; a quarter across
        mov cx, SNAKE_LENGTH
.body:  call field_push
        inc dl
        loop .body
        mov ax, [cols]                  ; the food: three quarters across
        mov bx, ax
        shr ax, 1
        shr bx, 1
        shr bx, 1
        add ax, bx
        mov dl, al
        call field_free
        jc .random
        mov [food], dx
        mov byte [food_on], 1
        ret
.random:
        jmp field_place_food

; field_head: the head's cell.
;   in:  nothing
;   out: DX = the cell
field_head:
        push bx
        mov bx, [head]
        shl bx, 1
        mov dx, [body + bx]
        pop bx
        ret

; field_next: the cell next to a cell in a direction.
;   in:  DX = the cell, AL = the direction (DIR_*)
;   out: CF clear and DX = the next cell; or CF set when that is outside the field (DX changed)
field_next:
        push bx
        mov bl, al
        xor bh, bh
        shl bx, 1
        add dl, [field_steps + bx]
        add dh, [field_steps + bx + 1]
        cmp dl, [cols]                  ; (a column of -1 is 255: past the field too)
        jae .out
        cmp dh, [rows]
        jae .out
        clc
        jmp .done
.out:   stc
.done:  pop bx
        ret

; field_index: a cell's index in the grid: row * cols + column.
;   in:  DX = the cell
;   out: BX = the index
field_index:
        push ax
        mov al, dh
        mul byte [cols]                 ; AX = the row's first index (at most 47 * 64)
        add al, dl
        adc ah, 0
        mov bx, ax
        pop ax
        ret

; field_free: whether a cell is free of the snake.
;   in:  DX = the cell (in the field)
;   out: CF clear when it is free; CF set when the snake is on it
field_free:
        push bx
        call field_index
        cmp byte [grid + bx], 1         ; (CF set when below 1: free; turned round below)
        cmc
        pop bx
        ret

; field_push: a new head for the snake (the ring's next place; the grid marked).
;   in:  DX = its cell
;   out: nothing
field_push:
        push bx
        mov bx, [head]
        inc bx
        cmp bx, SNAKE_GRID_MAX
        jb .place
        xor bx, bx
.place: mov [head], bx
        shl bx, 1
        mov [body + bx], dx
        call field_index
        mov byte [grid + bx], 1
        pop bx
        ret

; field_pop_tail: the snake's tail leaves its cell (the ring's tail moves on; the grid cleared).
;   in:  nothing
;   out: DX = the cell it left
field_pop_tail:
        push bx
        mov bx, [tail]
        shl bx, 1
        mov dx, [body + bx]
        shr bx, 1
        inc bx
        cmp bx, SNAKE_GRID_MAX
        jb .moved
        xor bx, bx
.moved: mov [tail], bx
        call field_index
        mov byte [grid + bx], 0
        pop bx
        ret

; field_cell: draw a cell, in the batch.
;   in:  DX = the cell, AL = the colour
;   out: nothing
field_cell:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, dx
        push ax
        mov al, bl                      ; x = field_x + column * cell
        mul byte [cell]
        add ax, [field_x]
        mov cx, ax
        mov al, bh                      ; y = field_y + row * cell
        mul byte [cell]
        add ax, [field_y]
        mov dx, ax
        mov si, [cell]
        cmp si, SNAKE_GAP_MIN
        jb .whole
        dec si
.whole: mov di, si
        pop ax
        mov bx, batch
        call gfx_fill
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; field_place_food: food on a free cell: the generator's next number's cell, or the first free one after it; none
; when the snake fills the field.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX changed
field_place_food:
        call snake_random
        xor dx, dx
        div word [cells]                ; DX = a cell's index
        mov bx, dx
        mov cx, [cells]
.try:   cmp byte [grid + bx], 0
        je .found
        inc bx
        cmp bx, [cells]
        jb .next
        xor bx, bx
.next:  loop .try
        mov word [food], SNAKE_NO_FOOD
        mov byte [food_on], 0
        ret
.found: mov ax, bx                      ; the index back to a cell: AL = the row, AH = the column
        div byte [cols]
        mov dl, ah
        mov dh, al
        mov [food], dx
        mov byte [food_on], 1
        ret

; field_draw_food: draw the food (when there is some), in the batch.
;   in:  nothing
;   out: nothing
field_draw_food:
        cmp byte [food_on], 0
        je .done
        push ax
        push dx
        mov al, SNAKE_COLOUR_FOOD
        mov dx, [food]
        call field_cell
        pop dx
        pop ax
.done:  ret

; field_paint: draw the whole field: the frame, the inside, the snake from tail to head, the food.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
field_paint:
        mov bx, batch
        mov al, WIN_COLOUR_ACCENT       ; the frame: a rectangle of the accent,
        mov cx, [field_x]
        sub cx, SNAKE_FRAME
        mov dx, [field_y]
        sub dx, SNAKE_FRAME
        mov si, [field_w]
        add si, 2 * SNAKE_FRAME
        mov di, [field_h]
        add di, 2 * SNAKE_FRAME
        call gfx_fill
        mov al, WIN_COLOUR_BACKGROUND   ; and the inside over it
        mov cx, [field_x]
        mov dx, [field_y]
        mov si, [field_w]
        mov di, [field_h]
        call gfx_fill
        mov si, [tail]
.body:  mov bx, si
        shl bx, 1
        mov dx, [body + bx]
        mov al, SNAKE_COLOUR_BODY
        cmp si, [head]
        jne .draw
        mov al, SNAKE_COLOUR_HEAD
.draw:  call field_cell
        cmp si, [head]
        je .food
        inc si
        cmp si, SNAKE_GRID_MAX
        jb .body
        xor si, si
        jmp .body
.food:  jmp field_draw_food

; snake_random: the generator's next number (a linear congruential generator; its high byte, the better mixed,
; given as the low one).
;   in:  nothing
;   out: AX = the number
snake_random:
        push dx
        mov ax, [seed]
        mov dx, SNAKE_RANDOM_A
        mul dx
        add ax, SNAKE_RANDOM_C
        mov [seed], ax
        xchg al, ah
        pop dx
        ret
