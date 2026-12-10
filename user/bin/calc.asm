; user/bin/calc.asm: /apps/bin/calc, a calculator with buttons: whole numbers of 32 bits, + - * / and the remainder.
;
; Job: the first small application written with the widget library (docs/APPLICATIONS.md, "Writing a libui
; program"; docs/PROGRAMS.md, "calc"): a display, the line above it showing what is being worked out ("12 +"), and
; twenty buttons in five rows. Every button is a widget of the table below with its KEY in its record (.value: the
; character it stands for), and one handler, calc_pressed, serves them all; the keyboard's own keys (the digits,
; + - * / %, = or Enter, Backspace, c to clear, n to change the sign) go to the same routine, calc_key, so the
; program is its table and its arithmetic. Arrows and Tab walk the buttons and Enter or Space press the focused
; one (libui does that); a mouse will press them too once there is one, with no change here.
;
; The arithmetic is a pocket calculator's: a number is typed into the display (calc_cur); an operator keeps it
; (calc_acc) with the operation, and the next operator or = works the pending operation out, left to right, with
; no precedence. Numbers are signed and 32 bits wide, from -2147483647 to 2147483647, kept as two words; the 8086
; has no 32-bit instructions, so adding is ADD then ADC (the carry into the high word), multiplying is done on the
; magnitudes a word at a time, and dividing by shifting and subtracting, a bit at a time, as long division on
; paper. A result that does not fit says "Overflow", a division by zero "Cannot divide by zero"; the next key
; starts again.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC complain
%include "user/libgfx/exports.inc"
%include "user/libwin/exports.inc"
%include "user/libui/exports.inc"
        IMPORT_FROM LIBUI_NAME, ui_open, ui_close, ui_next_event, ui_redraw, ui_focus, ui_number

CALC_TEXT_SIZE      equ 16              ; a number's text: a sign, ten digits, a space, an operator, the zero
CALC_BITS           equ 32
CALC_OVERFLOW       equ 1               ; calc_error's values
CALC_ZERO           equ 2
CALC_TALL           equ 255             ; a button's height wished: more than any row, so each fills its row
KEY_CLEAR           equ 'C'             ; the keys that are no character of their own on the buttons
KEY_NEGATE          equ 'N'
KEY_BACK            equ '<'

; CALC_BUTTON caption, key: a button of the calculator: its key is kept in its .value.
%macro CALC_BUTTON 2
        UI_WIDGET UI_KIND_BUTTON, 0, 0, CALC_TALL, %1, %2, 0, 0, calc_pressed, 0, 0
%endmacro

        section .rodata
calc_title          db "Calculator", 0
calc_class          db "calc", 0
calc_device         db "/dev/win", 0
calc_name           db "calc", 0
calc_overflow       db "Overflow", 0
calc_by_zero        db "Cannot divide by zero", 0
cap_clear           db "C", 0
cap_negate          db "+/-", 0
cap_back            db "<-", 0
cap_digits          db "0", 0, "1", 0, "2", 0, "3", 0, "4", 0, "5", 0, "6", 0, "7", 0, "8", 0, "9", 0
cap_add             db "+", 0
cap_sub             db "-", 0
cap_mul             db "*", 0
cap_div             db "/", 0
cap_mod             db "%", 0
cap_equals          db "=", 0
%define CAP_DIGIT(n) (cap_digits + 2 * (n))

        section .data
calc_widgets:       UI_VBOX 8, 8
calc_pending:       UI_LABEL calc_pending_text, UI_LINE, UI_RIGHT
calc_display:       UI_LABEL calc_text, UI_BRIGHT, UI_RIGHT
                    UI_RULE
                    UI_HBOX 0, 8
                    CALC_BUTTON cap_clear, KEY_CLEAR
                    CALC_BUTTON cap_negate, KEY_NEGATE
                    CALC_BUTTON cap_mod, '%'
                    CALC_BUTTON cap_div, '/'
                    UI_END
                    UI_HBOX 0, 8
                    CALC_BUTTON CAP_DIGIT(7), '7'
                    CALC_BUTTON CAP_DIGIT(8), '8'
                    CALC_BUTTON CAP_DIGIT(9), '9'
                    CALC_BUTTON cap_mul, '*'
                    UI_END
                    UI_HBOX 0, 8
                    CALC_BUTTON CAP_DIGIT(4), '4'
                    CALC_BUTTON CAP_DIGIT(5), '5'
                    CALC_BUTTON CAP_DIGIT(6), '6'
                    CALC_BUTTON cap_sub, '-'
                    UI_END
                    UI_HBOX 0, 8
                    CALC_BUTTON CAP_DIGIT(1), '1'
                    CALC_BUTTON CAP_DIGIT(2), '2'
                    CALC_BUTTON CAP_DIGIT(3), '3'
                    CALC_BUTTON cap_add, '+'
                    UI_END
                    UI_HBOX 0, 8
                    CALC_BUTTON CAP_DIGIT(0), '0'
                    CALC_BUTTON cap_back, KEY_BACK
calc_equals_button: CALC_BUTTON cap_equals, '='
                    UI_END
                    UI_END

        section .bss
ui                  resb ui_t_size
calc_cur            resw 2              ; the number in the display
calc_acc            resw 2              ; the number kept for the pending operation
calc_op             resb 1              ; the pending operation's character, or 0
calc_typing         resb 1              ; 1 while the display is a number being typed
calc_error          resb 1              ; 0, or CALC_OVERFLOW or CALC_ZERO: the display says so
calc_sign           resb 1              ; calc_multiply's and calc_divide's: 1 when the result is negative
calc_text           resb CALC_TEXT_SIZE
calc_pending_text   resb CALC_TEXT_SIZE

        section .text

; main: open the window, show "0", and serve the buttons and keys until Esc, q or the window's close.
;   in:  nothing used
;   out: AX = 0, or 1 when the window cannot be opened
main:
        call calc_show
        mov bx, ui
        mov word [bx + ui_t.handler], calc_event
        mov si, calc_title
        mov di, calc_class
        mov dx, calc_widgets
        call ui_open
        jnc .opened
        mov si, calc_device
        mov di, calc_name
        call complain
        mov ax, 1
        ret
.opened:
        mov si, calc_equals_button
        call ui_focus
        call ui_run
        mov bx, ui
        call ui_close
        xor ax, ax
        ret

; calc_pressed: a button's handler: its key, as if typed.
;   in:  SI = the button
;   out: CF clear (the loop goes on)
calc_pressed:
        mov al, [si + ui_widget_t.value]
        call calc_key
        clc
        ret

; calc_event: the handler of the events of no widget: a key typed is a button's key, and leaves the focus on "=",
; so that Enter then gives the result; Esc or q end the program.
;   in:  BX = the ui_t, AL = the event, CL = a key's character, CH = its key code
;   out: CF set to end the loop
calc_event:
        cmp al, UI_EV_KEY
        jne .go_on
        mov al, cl
        cmp al, UI_KEY_ESC
        je .leave
        cmp al, 'q'
        je .leave
        cmp al, UI_KEY_BACKSPACE
        jne .not_back
        mov al, KEY_BACK
.not_back:
        cmp al, 'c'
        je .clear
        test al, al
        jnz .not_clear
        cmp ch, UI_CODE_DELETE
        jne .go_on
.clear: mov al, KEY_CLEAR
.not_clear:
        cmp al, 'n'
        jne .key
        mov al, KEY_NEGATE
.key:   call calc_key
        mov bx, ui
        mov si, calc_equals_button
        call ui_focus
.go_on: clc
        ret
.leave: stc
        ret

; calc_key: one key of the calculator: a digit, an operator, =, clear, sign or backspace; then the display again.
;   in:  AL = the key ('0'-'9', + - * / %, =, KEY_CLEAR, KEY_NEGATE, KEY_BACK; anything else is ignored)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
calc_key:
        cmp byte [calc_error], 0
        je .sound
        push ax
        call calc_clear                 ; after an error any key starts again
        pop ax
.sound: cmp al, KEY_CLEAR
        jne .not_clear
        call calc_clear
        jmp calc_show
.not_clear:
        cmp al, KEY_NEGATE
        jne .not_negate
        mov ax, [calc_cur]
        mov dx, [calc_cur + 2]
        call calc_negate
        jmp .keep
.not_negate:
        cmp al, KEY_BACK
        jne .not_back
        cmp byte [calc_typing], 0
        je calc_show                    ; a result is not edited
        mov ax, [calc_cur]              ; the last digit off: divide by ten
        mov dx, [calc_cur + 2]
        mov di, 10
        xor si, si
        call calc_divide
        jmp .keep
.not_back:
        cmp al, '0'
        jb .operator
        cmp al, '9'
        ja .operator
        sub al, '0'
        mov cl, al
        xor ax, ax
        xor dx, dx
        cmp byte [calc_typing], 0
        je .first                       ; the first digit starts a new number
        mov ax, [calc_cur]
        mov dx, [calc_cur + 2]
.first: mov byte [calc_typing], 1
        mov di, 10                      ; the number times ten, and the digit (with the number's sign)
        xor si, si
        push cx
        push dx
        call calc_multiply
        pop bx                          ; (BX = the high word before: its sign)
        pop cx
        jc calc_show                    ; no room for another digit: it is not taken
        xor ch, ch
        xor si, si
        test bx, bx
        jns .digit
        neg cx
        dec si                          ; (the digit, negative, as 32 bits)
.digit: add ax, cx
        adc dx, si
        jo calc_show
.keep:  mov [calc_cur], ax
        mov [calc_cur + 2], dx
        jmp calc_show
.operator:
        cmp al, '='
        je .work
        cmp al, '+'
        je .work
        cmp al, '-'
        je .work
        cmp al, '*'
        je .work
        cmp al, '/'
        je .work
        cmp al, '%'
        jne calc_show
.work:  push ax
        cmp byte [calc_op], 0
        je .take
        cmp al, '='
        je .apply
        cmp byte [calc_typing], 0
        je .set                         ; an operator straight after another replaces it
.apply: call calc_apply                 ; the pending operation: calc_acc and the display
        jc .failed
        mov [calc_cur], ax
        mov [calc_cur + 2], dx
.take:  mov ax, [calc_cur]
        mov [calc_acc], ax
        mov ax, [calc_cur + 2]
        mov [calc_acc + 2], ax
.set:   pop ax
        cmp al, '='
        jne .pending
        xor al, al
.pending:
        mov [calc_op], al
        mov byte [calc_typing], 0
        jmp calc_show
.failed:
        pop ax
        jmp calc_show

; calc_clear: start again: 0 in the display, nothing pending, no error.
;   in:  nothing
;   out: nothing
calc_clear:
        xor ax, ax
        mov [calc_cur], ax
        mov [calc_cur + 2], ax
        mov [calc_acc], ax
        mov [calc_acc + 2], ax
        mov [calc_op], ax               ; (and calc_typing)
        mov [calc_error], al
        ret

; calc_negate: a number's negative.
;   in:  DX:AX = the number
;   out: DX:AX = its negative
calc_negate:
        not dx
        neg ax
        sbb dx, -1
        ret

; calc_apply: work the pending operation out: the number kept, the operation, the number in the display.
;   in:  nothing (calc_acc, calc_op, calc_cur)
;   out: CF clear and DX:AX = the result; or CF set (calc_error says why)
calc_apply:
        mov ax, [calc_acc]
        mov dx, [calc_acc + 2]
        mov di, [calc_cur]
        mov si, [calc_cur + 2]
        mov bl, [calc_op]
        xor bh, bh
        cmp bl, '+'
        jne .not_add
        add ax, di
        adc dx, si
        jmp .signed
.not_add:
        cmp bl, '-'
        jne .not_sub
        sub ax, di
        sbb dx, si
.signed:
        jo .overflow                    ; the sign came out wrong: the result needs a 33rd bit
        cmp dx, 0x8000                  ; (-2147483648 has no positive: it is left out)
        jne .done
        test ax, ax
        jnz .done
.overflow:
        mov byte [calc_error], CALC_OVERFLOW
        stc
        ret
.not_sub:
        cmp bl, '*'
        je calc_multiply
        push bx
        call calc_divide                ; DX:AX = the quotient, BX:CX = the remainder
        pop si
        jc .failed
        cmp si, '%'                     ; (SI's low byte: the operation)
        jne .done
        mov ax, cx
        mov dx, bx
.done:  clc
.failed:
        ret

; calc_magnitudes: two signed numbers as magnitudes, and the sign their product or quotient has.
;   in:  DX:AX = one number, SI:DI = the other
;   out: DX:AX, SI:DI = their magnitudes; calc_sign = 1 when exactly one was negative; BL = 1 when the first was
calc_magnitudes:
        mov byte [calc_sign], 0
        xor bl, bl
        test dx, dx
        jns .second
        call calc_negate
        inc bl
        xor byte [calc_sign], 1
.second:
        test si, si
        jns .done
        xchg ax, di
        xchg dx, si
        call calc_negate
        xchg ax, di
        xchg dx, si
        xor byte [calc_sign], 1
.done:  ret

; calc_multiply: the product of two signed 32-bit numbers. With a = ah:al and b = bh:bl (words), a * b is
; al*bl + (ah*bl + al*bh) * 65536 + ah*bh * 65536 * 65536: it fits only when ah or bh is 0, the middle term fits a
; word, and the sum stays under 2147483648.
;   in:  DX:AX = one number, SI:DI = the other
;   out: CF clear and DX:AX = the product; or CF set and calc_error = CALC_OVERFLOW
calc_multiply:
        call calc_magnitudes
        mov cx, ax                      ; CX = al
        test dx, dx
        jz .cross
        test si, si
        jnz .overflow                   ; ah and bh both set
        mov ax, dx
        mul di                          ; ah * bl
        jmp .middle
.cross: mov ax, si
        mul cx                          ; al * bh (0 when bh is 0)
.middle:
        test dx, dx
        jnz .overflow
        mov bx, ax                      ; BX = the middle term
        mov ax, cx
        mul di                          ; al * bl
        add dx, bx
        jc .overflow
        js .overflow
        cmp byte [calc_sign], 0
        je .done
        call calc_negate
.done:  clc
        ret
.overflow:
        mov byte [calc_error], CALC_OVERFLOW
        stc
        ret

; calc_divide: the quotient and the remainder of two signed 32-bit numbers, by long division in binary: the
; dividend's bits come down one at a time into the remainder, and whenever the remainder reaches the divisor, the
; divisor is taken off it and the quotient gets a 1. The quotient is rounded towards 0 and the remainder has the
; dividend's sign, as C's / and %.
;   in:  DX:AX = the dividend, SI:DI = the divisor
;   out: CF clear, DX:AX = the quotient and BX:CX = the remainder; or CF set and calc_error = CALC_ZERO
calc_divide:
        mov bx, si
        or bx, di
        jnz .divide
        mov byte [calc_error], CALC_ZERO
        stc
        ret
.divide:
        call calc_magnitudes
        push bp
        push bx                         ; (BL = 1: the dividend was negative)
        xor bx, bx                      ; BX:CX = the remainder
        xor cx, cx
        mov bp, CALC_BITS
.bit:   shl ax, 1                       ; the dividend's top bit into the remainder
        rcl dx, 1
        rcl cx, 1
        rcl bx, 1
        cmp bx, si
        jb .next
        ja .take
        cmp cx, di
        jb .next
.take:  sub cx, di
        sbb bx, si
        inc ax                          ; (the bit just shifted out left a 0 there)
.next:  dec bp
        jnz .bit
        pop bp                          ; (the dividend's sign, in its low byte)
        test bp, 1
        jz .quotient
        xchg ax, cx                     ; the remainder: negative with the dividend
        xchg dx, bx
        call calc_negate
        xchg ax, cx
        xchg dx, bx
.quotient:
        cmp byte [calc_sign], 0
        je .done
        call calc_negate
.done:  pop bp
        clc
        ret

; calc_format: a signed number as text.
;   in:  DX:AX = the number, DI = the buffer
;   out: DI = the text's end (its zero)
calc_format:
        push ax
        push dx
        test dx, dx
        jns .digits
        mov byte [di], '-'
        inc di
        call calc_negate
.digits:
        call ui_number
        pop dx
        pop ax
        ret

; calc_show: the display and the line above it, as the numbers are now, and both drawn again.
;   in:  nothing
;   out: nothing; AX, BX, DX, SI, DI changed
calc_show:
        mov si, calc_overflow
        cmp byte [calc_error], CALC_OVERFLOW
        je .text
        mov si, calc_by_zero
        cmp byte [calc_error], CALC_ZERO
        je .text
        mov ax, [calc_cur]
        mov dx, [calc_cur + 2]
        mov di, calc_text
        mov si, di
        call calc_format
.text:  mov [calc_display + ui_widget_t.text], si
        mov di, calc_pending_text       ; "12 +" while an operation is pending
        mov al, [calc_op]
        test al, al
        jz .end
        cmp byte [calc_error], 0
        jne .end
        push ax
        mov ax, [calc_acc]
        mov dx, [calc_acc + 2]
        call calc_format
        pop ax
        mov byte [di], ' '
        mov [di + 1], al
        add di, 2
.end:   mov byte [di], 0
        mov bx, ui
        mov si, calc_display
        call ui_redraw
        mov si, calc_pending
        call ui_redraw
        ret

%include "user/libui/run.inc"
%include "user/libc/libc_shared.inc"
