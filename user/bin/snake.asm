; user/bin/snake.asm: /apps/bin/snake: the game of the snake, in a graphical window.
;
; Job: a game, and a demonstration of a graphical program that ANIMATES cheaply (docs/WINDOWS.md). A snake crawls
; over a FIELD of square cells, one cell a step; the arrow keys (or W, A, S, D) turn it; it eats the FOOD (a red
; cell) and grows by a cell, and the game ends when it runs into the wall or into itself. The score (the food eaten)
; and the best score of the run are on a text line above the field; the steps come faster as the score rises.
;   - THE FIELD is sized from the window's inside (user/snake/field.inc): the cells are a twentieth of the smaller
;     side (5 to 16 pixels), as many as fit, inside a frame in the theme's accent colour; so the game fits a tile of
;     any size, and starts again when the window changes size (the cells no longer mean the same place).
;   - THE STEPS come from the window's timer (win_timer): an event every PERIOD jiffies (a sixth of a second at
;     first, less as the score rises), so the program sleeps in win_next_event between its steps.
;   - A STEP DRAWS ONLY WHAT CHANGED: the cell the tail left (in the background's colour), the old head (now body),
;     the new head and, after a meal, the new food: three or four rectangles, one write. The whole field is drawn
;     only on an expose (a workspace shown, a layout changed) or a new game.
;   - THE STATES: the start screen (the snake waits; an arrow starts it that way, Space or Enter to the right), play,
;     paused (P), game over (Space or Enter plays again). Q, Esc and Alt+Q (the close event) leave at any time.
;   - ATTRACT MODE: after SNAKE_IDLE_DEMO jiffies (ten seconds) on the start screen with no key, or from the start
;     with the argument -d, the program plays by itself (user/snake/bot.inc): a bot steers towards the food, never
;     into a wall or the snake when it can help it, and avoids a cell with no way out. A key ends an idle demo (the
;     start screen again); with -d keys other than Q and Esc are ignored. "snake -d N" ends by itself after N
;     seconds (/bin/demo's tour runs it so); "-d 0" or "-d" alone plays until it is closed.
; SIGTERM's default action ends it, and the kernel closes the window of a process that has ended (docs/WINDOWS.md).
; Food is placed by a linear congruential generator (snake_random), seeded from the time of day in microseconds.

SNAKE_TOP           equ GFX_TEXT_HEIGHT + 4 ; the text line and a gap above the field's frame
SNAKE_FRAME         equ 2               ; the frame's thickness
SNAKE_PERIOD_START  equ 16              ; jiffies between two steps at first,
SNAKE_PERIOD_MIN    equ 7               ;   and at the fastest
SNAKE_SPEEDUP       equ 4               ; a jiffy less for every 4 foods eaten
SNAKE_IDLE_DEMO     equ 1000            ; jiffies on the start screen before the demo plays (10 s)
SNAKE_DEMO_AGAIN    equ 200             ; jiffies a demo's game over stays before the next demo game (2 s)
SNAKE_DEMO_MAX      equ 600             ; -d N: at most this many seconds (jiffies must fit a word)
SNAKE_HZ            equ 100             ; jiffies a second
SNAKE_LINE_MAX      equ 60              ; the text line's characters at most
SNAKE_TURNS_MAX     equ 2               ; turns typed ahead of the steps
SNAKE_ST_NONE       equ 0               ; no field yet (before the first expose)
SNAKE_ST_START      equ 1               ; the start screen
SNAKE_ST_PLAY       equ 2
SNAKE_ST_PAUSED     equ 3
SNAKE_ST_OVER       equ 4
SNAKE_ST_SMALL      equ 5               ; the window is too small for a field
KEY_ESC             equ 27
KEY_CR              equ 13
KEY_SPACE           equ ' '
KEY_LOWER           equ 0x20            ; OR-ed into a letter: its lower case
KEY_CODE_UP         equ 0x48            ; the arrows' key codes (set-1 make codes: kernel/drivers/kbd.inc)
KEY_CODE_LEFT       equ 0x4B
KEY_CODE_RIGHT      equ 0x4D
KEY_CODE_DOWN       equ 0x50
EXIT_USAGE          equ 2

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC write, gettimeofday, complain, str_parse_uint
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event
%include "user/snake/field.inc"
%include "user/snake/bot.inc"

        section .rodata
snake_title         db "Snake", 0
snake_class         db "snake", 0
snake_device        db "/dev/win", 0
snake_name          db "snake", 0
snake_usage         db "usage: snake [-d [SECONDS]]", 13, 10
SNAKE_USAGE_LEN     equ $ - snake_usage
text_score          db "Score ", 0
text_best           db "  Best ", 0
text_gap            db "  ", 0
text_none           db 0
text_start          db "Arrows: play", 0
text_paused         db "Paused (P)", 0
text_over           db "Game over", 0
text_small          db "Window too small", 0
text_demo           db "Demo", 0
; The message after the scores, by state (SNAKE_ST_*).
snake_messages      dw text_none, text_start, text_none, text_paused, text_over, text_small

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
snake_tv            resb timeval_t_size
state               resb 1              ; SNAKE_ST_*
demo                resb 1              ; 1: the bot plays
demo_arg            resb 1              ; 1: started with -d (the demo never gives way to the keys)
turns_count         resb 1
turns               resb SNAKE_TURNS_MAX    ; directions typed, taken one a step
period              resw 1              ; jiffies between two steps
idle                resw 1              ; jiffies on the start screen, or since a demo's game over
run_jiffies         resw 1              ; jiffies since the start (counted only with -d N)
demo_limit          resw 1              ; -d N: N seconds in jiffies; 0: no limit
score               resw 1
best                resw 1
line                resb SNAKE_LINE_MAX + 1

        section .text

; main: read the arguments, open the window and run its event loop until it is closed.
;   in:  CX = argc, SI = argv
;   out: AX = 0; 1 when the window cannot be opened; EXIT_USAGE for a wrong argument
main:
        call snake_args
        jnc .open
        mov bx, STDERR
        mov cx, snake_usage
        mov dx, SNAKE_USAGE_LEN
        call write
        mov ax, EXIT_USAGE
        ret
.open:  mov bx, window
        mov si, snake_title
        mov di, snake_class
        call win_open
        jnc .opened
        mov si, snake_device
        mov di, snake_name
        call complain
        mov ax, 1
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
        mov bx, snake_tv                ; the generator's seed: the microseconds and the seconds now
        xor cx, cx
        call gettimeofday
        mov ax, [snake_tv + timeval_t.tv_usec]
        xor ax, [snake_tv + timeval_t.tv_sec]
        mov [seed], ax
        mov ax, SNAKE_PERIOD_START
        call snake_set_period
.loop:  mov bx, window
        call win_next_event             ; AL = what happened
        jc .quit
        cmp al, WIN_EV_EXPOSE
        je .expose
        cmp al, WIN_EV_TIMER
        je .tick
        cmp al, WIN_EV_CLOSE
        je .quit
        cmp al, WIN_EV_KEY
        jne .loop
        call snake_key
        jc .quit
        jmp .loop
.expose:
        call snake_expose
        jmp .loop
.tick:  call snake_tick
        jc .quit
        jmp .loop
.quit:  mov bx, window
        call win_close
        xor ax, ax
        ret

; snake_args: read the arguments: none, "-d", or "-d N" (the demo, for N seconds; at most SNAKE_DEMO_MAX).
;   in:  CX = argc, SI = argv
;   out: CF clear (demo, demo_arg and demo_limit set); or CF set for arguments it does not know
snake_args:
        push ax
        push bx
        push dx
        push si
        cmp cx, 2
        jb .ok
        cmp cx, 3
        ja .bad
        mov bx, [si + 2]                ; argv[1]
        cmp word [bx], '-d'             ; (as a word: "-" in the low byte, "d" in the high)
        jne .bad
        cmp byte [bx + 2], 0
        jne .bad
        mov byte [demo], 1
        mov byte [demo_arg], 1
        cmp cx, 3
        jb .ok
        mov si, [si + 4]                ; argv[2]: the seconds
        call str_parse_uint
        jc .bad
        cmp byte [si], 0
        jne .bad
        cmp ax, SNAKE_DEMO_MAX
        jbe .limit
        mov ax, SNAKE_DEMO_MAX
.limit: mov bx, SNAKE_HZ
        mul bx
        mov [demo_limit], ax
.ok:    clc
        jmp .done
.bad:   stc
.done:  pop si
        pop dx
        pop bx
        pop ax
        ret

; snake_expose: the window was drawn empty: a new field and a new game when its size has changed, then all of it.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
snake_expose:
        mov ax, [window + win_t.w]
        cmp ax, [win_w]
        jne .new
        mov ax, [window + win_t.h]
        cmp ax, [win_h]
        je .paint
.new:   call field_layout
        call snake_new_game
.paint: jmp snake_paint

; snake_new_game: a new game on the field: the snake at the start, the food ahead of it, the first speed; the start
; screen, or play when the bot plays. Draws nothing.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, DI changed
snake_new_game:
        mov byte [state], SNAKE_ST_SMALL
        cmp byte [fits], 0
        je .done
        call field_start                ; the snake and the food
        mov byte [turns_count], 0
        mov word [score], 0
        mov word [idle], 0
        mov ax, SNAKE_PERIOD_START
        call snake_set_period
        mov byte [state], SNAKE_ST_START
        cmp byte [demo], 0
        je .done
        mov byte [state], SNAKE_ST_PLAY
.done:  ret

; snake_set_period: the jiffies between two steps, and the window's timer with it.
;   in:  AX = the period
;   out: nothing
snake_set_period:
        push bx
        push cx
        mov [period], ax
        mov bx, window
        mov cx, ax
        call win_timer
        pop cx
        pop bx
        ret

; snake_tick: the timer: count the time (an end of -d N, an idle start screen, a demo's game over), and take a step
; when playing.
;   in:  CX = the periods gone by since the last timer event
;   out: CF set when the program must end (-d N's time is up); AX, BX, CX, DX, SI, DI changed
snake_tick:
        mov ax, cx
        mul word [period]               ; AX = the jiffies gone by
        jnc .counted
        mov ax, 0xFFFF
.counted:
        mov cx, ax
        cmp word [demo_limit], 0
        je .state
        add [run_jiffies], cx
        jc .end
        mov ax, [run_jiffies]
        cmp ax, [demo_limit]
        jae .end
.state: mov al, [state]
        cmp al, SNAKE_ST_PLAY
        je .play
        cmp al, SNAKE_ST_START
        je .start
        cmp al, SNAKE_ST_OVER
        jne .done
        cmp byte [demo], 0              ; game over: a demo plays again after a while
        je .done
        call snake_idle
        cmp word [idle], SNAKE_DEMO_AGAIN
        jb .done
        jmp .new_demo
.start: call snake_idle                 ; the start screen: the demo after a while with no key
        cmp word [idle], SNAKE_IDLE_DEMO
        jb .done
        mov byte [demo], 1
.new_demo:
        call snake_new_game
        call snake_paint
        jmp .done
.play:  cmp byte [demo], 0
        je .step
        call bot_steer
.step:  call snake_step
.done:  clc
        ret
.end:   stc
        ret

; snake_idle: count jiffies in idle (it stays at its largest rather than wrapping round).
;   in:  CX = the jiffies gone by
;   out: nothing
snake_idle:
        add [idle], cx
        jnc .done
        mov word [idle], 0xFFFF
.done:  ret

; snake_key: a key: leave (Q, Esc), or what it means in the state the game is in.
;   in:  CL = the character, CH = the key code
;   out: CF set when the program must end; AX, BX, CX, DX, SI, DI changed
snake_key:
        cmp cl, 'q'
        je .quit
        cmp cl, 'Q'
        je .quit
        cmp cl, KEY_ESC
        je .quit
        mov al, [state]
        cmp al, SNAKE_ST_NONE
        je .done
        cmp al, SNAKE_ST_SMALL
        je .done
        cmp byte [demo], 0
        je .play
        cmp byte [demo_arg], 0          ; a key ends an idle demo (not one asked for with -d)
        jne .done
        mov byte [demo], 0
        call snake_new_game
        call snake_paint
        jmp .done
.play:  call snake_key_direction        ; AL = a direction, or CF set
        mov ah, [state]
        jc .other
        cmp ah, SNAKE_ST_PLAY
        je .turn
        cmp ah, SNAKE_ST_START
        jne .done
        mov ah, [dir]                   ; the start: that way, unless it is back into the snake
        xor ah, DIR_BACK
        cmp al, ah
        je .go
        mov [dir], al
.go:    mov byte [state], SNAKE_ST_PLAY
        jmp .status
.turn:  call snake_queue_turn
        jmp .done
.other: mov al, cl
        cmp al, KEY_SPACE
        je .again
        cmp al, KEY_CR
        je .again
        or al, KEY_LOWER
        cmp al, 'p'
        jne .done
        cmp ah, SNAKE_ST_PLAY           ; P: pause, or go on
        je .pause
        cmp ah, SNAKE_ST_PAUSED
        jne .done
        mov byte [state], SNAKE_ST_PLAY
        jmp .status
.pause: mov byte [state], SNAKE_ST_PAUSED
.status:
        call snake_status
        jmp .done
.again: cmp ah, SNAKE_ST_START          ; Space, Enter: start; after a game over, a new game
        je .go
        cmp ah, SNAKE_ST_OVER
        jne .done
        call snake_new_game
        mov byte [state], SNAKE_ST_PLAY
        call snake_paint
.done:  clc
        ret
.quit:  stc
        ret

; snake_key_direction: the direction a key asks for: an arrow, or W, A, S, D.
;   in:  CL = the character, CH = the key code
;   out: CF clear and AL = the direction (DIR_*); or CF set when the key is none of them
snake_key_direction:
        mov al, DIR_UP
        cmp ch, KEY_CODE_UP
        je .found
        mov al, DIR_LEFT
        cmp ch, KEY_CODE_LEFT
        je .found
        mov al, DIR_RIGHT
        cmp ch, KEY_CODE_RIGHT
        je .found
        mov al, DIR_DOWN
        cmp ch, KEY_CODE_DOWN
        je .found
        test cl, cl                     ; (a key with no character: 0 would look like a space once lowered)
        jz .none
        mov ah, cl
        or ah, KEY_LOWER
        mov al, DIR_UP
        cmp ah, 'w'
        je .found
        mov al, DIR_LEFT
        cmp ah, 'a'
        je .found
        mov al, DIR_DOWN
        cmp ah, 's'
        je .found
        mov al, DIR_RIGHT
        cmp ah, 'd'
        je .found
.none:  stc
        ret
.found: clc
        ret

; snake_queue_turn: keep a turn for a coming step, unless it is the way the snake (or the last turn kept) goes
; already, or straight back; so two keys typed within one step make two turns, and never a U-turn into the neck.
;   in:  AL = the direction
;   out: CF clear; BX changed
snake_queue_turn:
        mov bl, [turns_count]
        xor bh, bh
        mov ah, [dir]
        test bx, bx
        jz .last
        mov ah, [turns + bx - 1]
.last:  cmp al, ah
        je .done
        xor ah, DIR_BACK
        cmp al, ah
        je .done
        cmp bl, SNAKE_TURNS_MAX
        jae .done
        mov [turns + bx], al
        inc byte [turns_count]
.done:  clc
        ret

; snake_step: one step: take a turn typed ahead, move the head on (the tail follows unless the snake is growing),
; eat, or end the game on a wall or the snake; draw what changed and send it.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
snake_step:
        cmp byte [turns_count], 0
        je .move
        mov al, [turns]
        mov [dir], al
        mov al, [turns + 1]
        mov [turns], al
        dec byte [turns_count]
.move:  call field_head                 ; DX = the head's cell
        mov si, dx                      ; SI = the old head
        mov al, [dir]
        call field_next                 ; DX = where the head goes
        jc .dead                        ; (out of the field: the wall)
        cmp word [grow], 0
        je .tail
        dec word [grow]
        jmp .check
.tail:  push dx                         ; the tail leaves its cell (so the head may take it)
        call field_pop_tail             ; DX = the cell left
        mov al, WIN_COLOUR_BACKGROUND
        call field_cell
        pop dx
.check: call field_free
        jc .dead                        ; the snake itself
        xchg dx, si
        mov al, SNAKE_COLOUR_BODY       ; the old head is body now
        call field_cell
        xchg dx, si
        call field_push                 ; the new head
        mov al, SNAKE_COLOUR_HEAD
        call field_cell
        cmp byte [food_on], 0
        je .send
        cmp dx, [food]
        jne .send
        inc word [score]                ; a meal: the score, the best, a cell longer, the next food, faster
        mov ax, [score]
        cmp ax, [best]
        jbe .grow
        mov [best], ax
.grow:  add word [grow], SNAKE_GROW
        call field_place_food
        call field_draw_food
        call snake_speed
        jmp snake_status
.send:  mov bx, batch
        jmp gfx_flush
.dead:  mov byte [state], SNAKE_ST_OVER
        mov word [idle], 0
        jmp snake_status

; snake_speed: the period for the score: SNAKE_PERIOD_START, a jiffy less every SNAKE_SPEEDUP foods, down to
; SNAKE_PERIOD_MIN; the timer is set again when it changes.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX changed
snake_speed:
        mov ax, [score]
        xor dx, dx
        mov bx, SNAKE_SPEEDUP
        div bx
        mov bx, SNAKE_PERIOD_START - SNAKE_PERIOD_MIN
        cmp ax, bx
        jbe .less
        mov ax, bx
.less:  neg ax
        add ax, SNAKE_PERIOD_START
        cmp ax, [period]
        je .done
        call snake_set_period
.done:  ret

; snake_paint: draw the whole window: the background, the field's frame and inside, the snake, the food, the text.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
snake_paint:
        mov bx, batch
        mov al, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, [win_w]
        mov di, [win_h]
        call gfx_fill
        cmp byte [fits], 0
        je .text
        call field_paint
.text:  jmp snake_status

; snake_status: the text line: "Score 3  Best 12  Game over", padded with spaces to the window's width (or
; SNAKE_LINE_MAX) so that it covers the line before it; then the batch is sent.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
snake_status:
        mov di, line
        mov si, text_score
        call snake_copy
        mov ax, [score]
        call snake_number
        mov si, text_best
        call snake_copy
        mov ax, [best]
        call snake_number
        mov si, text_gap
        call snake_copy
        mov si, text_demo
        cmp byte [demo], 0
        jne .message
        mov bl, [state]
        xor bh, bh
        shl bx, 1
        mov si, [snake_messages + bx]
.message:
        call snake_copy
        mov ax, [win_w]                 ; the line's width: the window's, in characters
        mov cl, GFX_CHAR_SHIFT
        shr ax, cl
        cmp ax, SNAKE_LINE_MAX
        jbe .width
        mov ax, SNAKE_LINE_MAX
.width: add ax, line                    ; AX = the line's end
.pad:   cmp di, ax
        jae .cut
        mov byte [di], ' '
        inc di
        jmp .pad
.cut:   mov di, ax
        mov byte [di], 0
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, line
        call gfx_text
        jmp gfx_flush

; snake_copy: copy a string, without its zero.
;   in:  SI = the string, DI = where it goes
;   out: DI = past the copy; AX, SI changed
snake_copy:
        lodsb
        test al, al
        jz .done
        stosb
        jmp snake_copy
.done:  ret

; snake_number: a number in decimal.
;   in:  AX = the number, DI = where its digits go
;   out: DI = past them; AX changed
snake_number:
        push bx
        push cx
        push dx
        mov bx, 10
        xor cx, cx
.divide:
        xor dx, dx
        div bx
        push dx                         ; the digits come lowest first: kept on the stack
        inc cx
        test ax, ax
        jnz .divide
.put:   pop ax
        add al, '0'
        stosb
        loop .put
        pop dx
        pop cx
        pop bx
        ret

%include "user/libc/libc_shared.inc"
