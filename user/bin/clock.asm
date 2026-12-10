; user/bin/clock.asm: /apps/bin/clock, the first graphical application: an analogue clock with the date and the time.
;
; Job: show the time in a window of its own (docs/WINDOWS.md), as a clock on a wall: a round FACE with twelve hour
; MARKS, an HOUR hand, a MINUTE hand and a SECOND hand that moves every second, and under the face the date and the
; time as text, "Mon 2026-12-07  13:05:42". Everything is sized from the window's inside (the smaller of its width
; and the height above the text), so the clock fills a tile of any size, and drawn again whenever the window manager
; sends an expose (a workspace shown, a layout changed). It is also the first program of the libraries libgfx
; (drawing requests, batched) and libwin (the window and its events), and shows how a graphical program is built:
;   - the event loop waits in win_next_event: a timer event every CLOCK_TICKS jiffies (a tenth of a second) lets it
;     notice the second change soon after it does, and costs nothing in between;
;   - a second's change is drawn WITHOUT FLICKER: the old second hand is drawn again in the background's colour
;     (which rubs it out exactly), then the parts of the face it crossed (the other hands and the centre) and the
;     new hand are drawn, all in one batch, so one write carries the whole change; the hour and minute hands are
;     rubbed out the same way when they move;
;   - it ends on the window's close event (Alt+Q), on q or Esc.
; The time is the real-time clock's, read with time(), in UTC, and shown as the zone in /etc/TZ says (lib/tz.inc; UTC when
; there is no file): the hands and the text are the wall's. A hand's end
; is worked out from a table of sines (sixty angles, one a second, scaled by 1024), so no floating point is needed.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC time, complain, math_div32, math_mul32, open, read, close
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_line, gfx_ellipse, gfx_fill_ellipse, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event
%include "lib/time.inc"
%include "lib/tz.inc"                   ; the zone of /etc/TZ

CLOCK_TICKS         equ 10              ; jiffies between two looks at the time
CLOCK_MARGIN        equ 4               ; pixels round the face and above the text
CLOCK_MIN_RADIUS    equ 12              ; a face smaller than this is not drawn (the text still is)
CLOCK_STEPS         equ 60              ; the angles a hand takes: sixtieths of a turn
CLOCK_QUARTER       equ 15              ; a quarter turn: cos(a) = sin(a + 15)
CLOCK_HOUR_STEPS    equ 5               ; an hour is five sixtieths of a turn on the face
CLOCK_HOURS         equ 12
CLOCK_MINUTES_STEP  equ 12              ; the hour hand moves a sixtieth every 12 minutes
CLOCK_SIN_SCALE     equ 1024            ; the sines' scale
CLOCK_TEXT_LEN      equ 24              ; "Mon 2026-12-07  13:05:42"
CLOCK_NONE          equ 0xFF            ; no hand drawn yet
CLOCK_DOT           equ 3               ; the centre's radius
COLOUR_HANDS        equ 15              ; bright text
COLOUR_SECOND       equ 9               ; rose
KEY_ESC             equ 27
WEEKDAY_NAME        equ 3               ; "Mon"

        section .rodata
clock_title         db "Clock", 0
clock_class         db "clock", 0
clock_device        db "/dev/win", 0
clock_name          db "clock", 0
clock_weekdays      db "SunMonTueWedThuFriSat"
; sin(a * 6 degrees) * 1024, for a = 0 to 59 (a hand at a sixtieths of a turn from 12 o'clock).
clock_sines         dw 0, 107, 213, 316, 416, 512, 602, 685, 761, 828
                    dw 887, 935, 974, 1002, 1018, 1024, 1018, 1002, 974, 935
                    dw 887, 828, 761, 685, 602, 512, 416, 316, 213, 107
                    dw 0, -107, -213, -316, -416, -512, -602, -685, -761, -828
                    dw -887, -935, -974, -1002, -1018, -1024, -1018, -1002, -974, -935
                    dw -887, -828, -761, -685, -602, -512, -416, -316, -213, -107

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
clock_tm            resb tm_t_size
centre_x            resw 1
centre_y            resw 1
radius              resw 1              ; the face's (0 or less: no face)
text_x              resw 1
text_y              resw 1
shown               resw 2              ; the time drawn last (seconds since 1970); 0: none yet
hand_hour           resb 1              ; the hands drawn last, in sixtieths of a turn (CLOCK_NONE: none)
hand_minute         resb 1
hand_second         resb 1
clock_line          resb CLOCK_TEXT_LEN + 1

        section .text

; main: open the window and run its event loop until it is closed.
;   in:  CX = argc, SI = argv
;   out: AX = 0, or 1 when the window cannot be opened
main:
        call tz_load
        mov bx, window
        mov si, clock_title
        mov di, clock_class
        call win_open
        jnc .opened
        mov si, clock_device
        mov di, clock_name
        call complain
        mov ax, 1
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
        mov bx, window
        mov cx, CLOCK_TICKS
        call win_timer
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
        cmp cl, 'q'
        je .quit
        cmp cl, 'Q'
        je .quit
        cmp cl, KEY_ESC
        je .quit
        jmp .loop
.expose:
        call clock_paint
        jmp .loop
.tick:  call clock_update
        jmp .loop
.quit:  mov bx, window
        call win_close
        xor ax, ax
        ret

; clock_paint: draw the whole window: the sizes from the window's inside, the background, the face, then the hands
; and the text as the time is now.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
clock_paint:
        mov ax, [window + win_t.h]
        sub ax, GFX_TEXT_HEIGHT + CLOCK_MARGIN
        mov [text_y], ax                ; the text: at the bottom,
        mov dx, ax
        shr ax, 1
        mov [centre_y], ax              ; the face: centred above it
        sub dx, CLOCK_MARGIN            ; DX = the height for the face
        mov cx, [window + win_t.w]
        mov ax, cx
        shr ax, 1
        mov [centre_x], ax
        cmp cx, dx
        jge .side
        mov dx, cx                      ; DX = the face's side: the smaller of the two
.side:  sar dx, 1
        sub dx, CLOCK_MARGIN
        mov [radius], dx
        mov ax, cx                      ; the text centred, on a whole cell
        sub ax, CLOCK_TEXT_LEN * 8
        jns .text
        xor ax, ax
.text:  shr ax, 1
        and ax, ~7
        mov [text_x], ax
        mov bx, batch
        mov al, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, [window + win_t.w]
        mov di, [window + win_t.h]
        call gfx_fill
        mov byte [hand_hour], CLOCK_NONE
        mov byte [hand_minute], CLOCK_NONE
        mov byte [hand_second], CLOCK_NONE
        mov word [shown], 0
        mov word [shown + 2], 0
        cmp word [radius], CLOCK_MIN_RADIUS
        jl .hands
        mov al, WIN_COLOUR_ACCENT       ; the face: two circles,
        mov cx, [centre_x]
        mov dx, [centre_y]
        mov si, [radius]
        mov di, si
        call gfx_ellipse
        dec si
        dec di
        call gfx_ellipse
        xor bl, bl                      ; and the twelve marks, from 7/8 of the radius to the face
.mark:  mov cx, [radius]
        mov ax, cx
        shr ax, 1
        shr ax, 1
        shr ax, 1
        sub cx, ax
        call clock_point                ; (SI, DI) = the mark's inner end
        push si
        push di
        mov cx, [radius]
        sub cx, CLOCK_MARGIN / 2
        call clock_point                ; its outer end
        pop dx
        pop cx
        push bx
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        call gfx_line
        pop bx
        add bl, CLOCK_HOUR_STEPS
        cmp bl, CLOCK_STEPS
        jb .mark
.hands: jmp clock_update

; clock_update: when the second has changed since the last drawing: rub out the hands that moved, draw the hands
; and the text again, and send the batch (the file's header).
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
clock_update:
        xor bx, bx                      ; (time's argument: no place to store it too)
        call time                       ; DX:AX = the seconds since 1970 (UTC)
        cmp ax, [shown]
        jne .changed
        cmp dx, [shown + 2]
        je .done
.changed:
        mov [shown], ax
        mov [shown + 2], dx
        call tz_local                   ; DX:AX = the seconds of the local time
        mov bx, clock_tm
        call time_to_civil
        call clock_text
        cmp word [radius], CLOCK_MIN_RADIUS
        jl .send
        mov al, [hand_second]           ; rub out the old second hand,
        mov ah, WIN_COLOUR_BACKGROUND
        call clock_second
        mov al, [clock_tm + tm_t.minute]
        cmp al, [hand_minute]
        je .draw
        mov al, [hand_minute]           ; and the others when they have moved
        mov ah, WIN_COLOUR_BACKGROUND
        call clock_minute_hand
        mov al, [hand_hour]
        call clock_hour_hand
.draw:  mov al, [clock_tm + tm_t.hour]  ; the hour hand: 5 a hour, and 1 more each 12 minutes
        xor ah, ah
        mov bl, CLOCK_HOURS
        div bl
        mov al, ah
        mov bl, CLOCK_HOUR_STEPS
        mul bl
        mov bl, al
        mov al, [clock_tm + tm_t.minute]
        xor ah, ah
        mov cl, CLOCK_MINUTES_STEP
        div cl
        add al, bl
        mov [hand_hour], al
        mov ah, COLOUR_HANDS
        call clock_hour_hand
        mov al, [clock_tm + tm_t.minute]
        mov [hand_minute], al
        call clock_minute_hand
        mov al, [clock_tm + tm_t.second]
        mov [hand_second], al
        mov ah, COLOUR_SECOND
        call clock_second
        mov bx, batch                   ; the centre, over the hands
        mov al, COLOUR_HANDS
        mov cx, [centre_x]
        mov dx, [centre_y]
        mov si, CLOCK_DOT
        mov di, si
        call gfx_fill_ellipse
.send:  mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        mov cx, [text_x]
        mov dx, [text_y]
        mov si, clock_line
        call gfx_text
        call gfx_flush
.done:  ret

; clock_hour_hand: the hour hand, half the radius long, two pixels thick.
;   in:  AL = its angle (sixtieths of a turn; CLOCK_NONE: nothing), AH = the colour
;   out: nothing
clock_hour_hand:
        push cx
        mov cx, [radius]
        shr cx, 1
        jmp clock_thick_hand

; clock_minute_hand: the minute hand, 3/4 of the radius long, two pixels thick.
;   in:  AL = its angle (CLOCK_NONE: nothing), AH = the colour
;   out: nothing
clock_minute_hand:
        push cx
        push dx
        mov cx, [radius]
        mov dx, cx
        shr dx, 1
        shr dx, 1
        sub cx, dx
        pop dx
        jmp clock_thick_hand

; clock_thick_hand: the end of the two above: a line from the centre, and the same line one pixel right and one down.
;   in:  AL = the angle (CLOCK_NONE: nothing), AH = the colour, CX = the length; the caller's CX on the stack
;   out: nothing
clock_thick_hand:
        cmp al, CLOCK_NONE
        je .done
        push ax
        push bx
        push dx
        push si
        push di
        mov bl, al
        call clock_point                ; (SI, DI) = the hand's end
        mov al, ah
        mov bx, batch
        mov cx, [centre_x]
        mov dx, [centre_y]
        call gfx_line
        inc cx
        inc si
        call gfx_line
        dec cx
        dec si
        inc dx
        inc di
        call gfx_line
        pop di
        pop si
        pop dx
        pop bx
        pop ax
.done:  pop cx
        ret

; clock_second: the second hand, 13/16 of the radius long (short of the marks), one pixel thick.
;   in:  AL = its angle (CLOCK_NONE: nothing), AH = the colour
;   out: nothing
clock_second:
        cmp al, CLOCK_NONE
        je .done
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bl, al
        mov cx, [radius]
        mov dx, cx
        shr dx, 1
        shr dx, 1
        shr dx, 1
        shr dx, 1
        sub cx, dx                      ; 15/16,
        sub cx, dx                      ; 14/16,
        sub cx, dx                      ; 13/16
        call clock_point
        mov al, ah
        mov bx, batch
        mov cx, [centre_x]
        mov dx, [centre_y]
        call gfx_line
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
.done:  ret

; clock_point: the point at a distance from the centre, at an angle from 12 o'clock, clockwise.
;   in:  BL = the angle (sixtieths of a turn, 0-59), CX = the distance
;   out: SI = its x, DI = its y (in the window's inside)
clock_point:
        push ax
        push bx
        call clock_scaled               ; AX = distance * sin
        add ax, [centre_x]
        mov si, ax
        add bl, CLOCK_QUARTER
        cmp bl, CLOCK_STEPS
        jb .cos
        sub bl, CLOCK_STEPS
.cos:   call clock_scaled               ; AX = distance * cos (y grows downwards: subtract)
        neg ax
        add ax, [centre_y]
        mov di, ax
        pop bx
        pop ax
        ret

; clock_scaled: a distance times the sine of an angle.
;   in:  BL = the angle (0-59), CX = the distance
;   out: AX = distance * sin(angle)
clock_scaled:
        push bx
        push dx
        xor bh, bh
        shl bx, 1
        mov ax, [clock_sines + bx]
        imul cx                         ; DX:AX
        mov bx, CLOCK_SIN_SCALE
        idiv bx
        pop dx
        pop bx
        ret

; clock_text: the date and time as text, "Mon 2026-12-07  13:05:42", in clock_line.
;   in:  clock_tm filled; DX:AX = the same time (for its weekday)
;   out: nothing; AX, BX, CX, DI changed
clock_text:
        call time_weekday               ; AL = 0 (Sunday) to 6
        mov bl, WEEKDAY_NAME
        mul bl
        mov bx, ax
        mov di, clock_line
        mov ax, [clock_weekdays + bx]
        mov [di], ax
        mov al, [clock_weekdays + bx + 2]
        mov ah, ' '
        mov [di + 2], ax
        add di, WEEKDAY_NAME + 1
        mov ax, [clock_tm + tm_t.year]
        mov cl, 100
        div cl                          ; AL = the century, AH = the year in it
        push ax
        call clock_two
        pop ax
        mov al, ah
        call clock_two
        mov al, '-'
        mov ah, [clock_tm + tm_t.month]
        call clock_sep_two
        mov al, '-'
        mov ah, [clock_tm + tm_t.day]
        call clock_sep_two
        mov byte [di], ' '
        inc di
        mov al, ' '
        mov ah, [clock_tm + tm_t.hour]
        call clock_sep_two
        mov al, ':'
        mov ah, [clock_tm + tm_t.minute]
        call clock_sep_two
        mov al, ':'
        mov ah, [clock_tm + tm_t.second]
        call clock_sep_two
        mov byte [di], 0
        ret

; clock_sep_two: a separator, then a number of two digits.
;   in:  AL = the separator, AH = the number (0-99), DI = where they go
;   out: DI = past them
clock_sep_two:
        mov [di], al
        inc di
        mov al, ah
; clock_two: a number of two digits.
;   in:  AL = the number (0-99), DI = where they go
;   out: DI = past them; AX changed
clock_two:
        aam                             ; AH = the tens, AL = the units
        add ax, '00'
        xchg al, ah
        mov [di], ax
        add di, 2
        ret

%include "user/libc/libc_shared.inc"
