; user/snake/bot.inc: /bin/snake's player for the attract mode: steer towards the food without dying.
;
; Job: choose the snake's direction for its next step when the program plays by itself (the demo: "snake -d", or ten
; seconds on the start screen with no key). A simple player, as arcade machines had in their attract mode: of the
; three ways the snake can go (straight on, a right turn, a left turn; never back), it leaves out those into the
; wall or the snake, and takes the one that brings the head nearest the food (counted in cells across plus cells
; down). Looking one step further, a cell with no free cell beyond it (a dead end) costs BOT_DEAD_END more, so the
; bot takes it only when nothing else is left. On a tie it goes straight on. It plays a fair game for a while and
; dies by boxing itself in, which is what an attract mode wants.

BOT_DEAD_END        equ 1000            ; added to a cell with no way out
BOT_CHOICES         equ 3               ; straight on, right, left

        section .rodata
bot_turns           db 0, 1, 3          ; added to the direction (mod 4): straight on, a right turn, a left turn

        section .bss
bot_cost            resw 1              ; the best choice's cost so far,
bot_dir             resb 1              ;   and its direction

        section .text

; bot_steer: set the direction for the next step (dir).
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bot_steer:
        call field_head
        mov si, dx                      ; SI = the head
        mov word [bot_cost], 0xFFFF
        mov al, [dir]
        mov [bot_dir], al
        xor di, di
.try:   mov al, [dir]
        add al, [bot_turns + di]
        and al, DIR_MASK
        mov dx, si
        call field_next
        jc .next                        ; the wall
        call field_free
        jc .next                        ; the snake
        call bot_distance               ; CX = the cost: the distance to the food,
        call bot_exits
        test bl, bl
        jnz .cost
        add cx, BOT_DEAD_END            ;   and more for a dead end
.cost:  cmp cx, [bot_cost]
        jae .next
        mov [bot_cost], cx
        mov [bot_dir], al
.next:  inc di
        cmp di, BOT_CHOICES
        jb .try
        mov al, [bot_dir]
        mov [dir], al
        ret

; bot_distance: how far a cell is from the food: the columns between them plus the rows (0 with no food).
;   in:  DX = the cell
;   out: CX = the distance
bot_distance:
        push ax
        xor cx, cx
        cmp byte [food_on], 0
        je .done
        mov al, dl
        sub al, [food]                  ; the columns (the food's low byte)
        jnc .across
        neg al
.across:
        mov cl, al
        mov al, dh
        sub al, [food + 1]              ; the rows
        jnc .down
        neg al
.down:  add cl, al
        adc ch, 0
.done:  pop ax
        ret

; bot_exits: how many free cells are next to a cell (the way out of it).
;   in:  DX = the cell
;   out: BL = the free cells next to it (0 to 4); BH changed
bot_exits:
        push ax
        push dx
        xor bl, bl
        xor al, al
.look:  push dx
        call field_next
        jc .skip
        call field_free
        jc .skip
        inc bl
.skip:  pop dx
        inc al
        cmp al, DIR_MASK + 1
        jb .look
        pop dx
        pop ax
        ret
