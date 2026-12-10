; lib/usec.inc: the fine clock in microseconds, and a time printed in milliseconds, for the programs that measure.
;
; Job: what /bin/time, /bin/clocktest and the measuring window server (user/wm/prof.inc) share. clock_gettime
; (CLOCK_MONOTONIC; kernel/syscall/sys_clock.inc) gives the time since the start as seconds and nanoseconds; a
; 16-bit program measuring an interval wants one number: usec_now makes it the MICROSECONDS since the start, modulo
; 2^32 (it wraps after 71 minutes: an interval is the difference of two readings, right across a wrap, while it
; is shorter than that). usec_put_ms prints such an interval as milliseconds with three decimals ("1234.567").
; Programs only: the including file imports clock_gettime, math_div32, math_mul32, put_udec32 and putchar from
; libc (user/libc/exports.inc).

USEC_PER_MSEC       equ 1000
NSEC_PER_USEC       equ 1000

        section .bss
usec_ts             resb timespec_t_size

        section .text

; usec_now: the microseconds since the kernel started, modulo 2^32.
;   in:  nothing
;   out: DX:AX = the microseconds
usec_now:
        push bx
        push cx
        push si
        mov bx, CLOCK_MONOTONIC
        mov cx, usec_ts
        call clock_gettime
        mov ax, [usec_ts + timespec_t.tv_nsec]
        mov dx, [usec_ts + timespec_t.tv_nsec + 2]
        mov bx, NSEC_PER_USEC
        call math_div32                 ; DX:AX = the microseconds of the second under way
        mov si, ax
        push dx
        mov ax, [usec_ts + timespec_t.tv_sec]
        mov dx, [usec_ts + timespec_t.tv_sec + 2]
        mov bx, USEC_PER_MSEC
        call math_mul32
        call math_mul32                 ; DX:AX = the seconds' microseconds (x 1000 x 1000, modulo 2^32)
        pop bx
        add ax, si
        adc dx, bx
        pop si
        pop cx
        pop bx
        ret

; usec_put_ms: print a number of microseconds as milliseconds with three decimals: "1234.567".
;   in:  DX:AX = the microseconds, CX = the width of the milliseconds' field, right-aligned (0: no padding)
;   out: nothing
usec_put_ms:
        push ax
        push bx
        push cx
        push dx
        push cx
        mov bx, USEC_PER_MSEC
        call math_div32                 ; DX:AX = the milliseconds, CX = the microseconds over
        pop bx
        push cx
        mov cx, bx
        call put_udec32
        mov al, '.'
        call putchar
        pop ax                          ; three digits, with their zeros: 7 is "007"
        mov bl, 100
        div bl                          ; AL = the hundreds, AH = the rest
        call .digit
        mov al, ah
        xor ah, ah
        mov bl, 10
        div bl
        call .digit
        mov al, ah
        call .digit
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.digit:                                 ; AL = a digit, printed; AH kept
        push ax
        add al, '0'
        call putchar
        pop ax
        ret
