; user/bin/clocktest.asm: /bin/clocktest: check the fine clock, clock_gettime(CLOCK_MONOTONIC).
;
; Job: the short check's test of the fine clock (kernel/drivers/pit.inc, "THE FINE CLOCK"; kernel/syscall/
; sys_clock.inc), run by ctest (clock.fine) and by hand on the PS/2. It prints a line for each check and ends with
; "clocktest: ok" (status 0), or a line saying what failed (status 1):
;   another clock       clock_gettime(CLOCK_REALTIME, ...) is refused with EINVAL (only CLOCK_MONOTONIC is kept)
;   monotonic           CLOCKTEST_READS readings in a row never go back, and take more distinct values than
;                       jiffies went by: the timer's count moves the time within a jiffy (the clock is fine, not
;                       the jiffies alone)
;   its rate            from one jiffy's start to another's a second later, the clock and the jiffies agree to
;                       within CLOCKTEST_SLACK_US (the times are read at a jiffy's start, found by watching
;                       times() change); the difference is printed
;   a call's cost       the time of CLOCKTEST_CALLS calls, printed per call in microseconds (nothing is checked:
;                       on the PS/2 it is the price of each measurement docs/SPEED.md takes)
; Times are microseconds modulo 2^32 (lib/usec.inc), right for intervals of up to 71 minutes.

EXIT_FAILURE        equ 1
CLOCK_REALTIME      equ 0
CLOCKTEST_READS     equ 3000
CLOCKTEST_CALLS     equ 1000            ; (so the total in milliseconds reads as microseconds a call)
CLOCKTEST_SLACK_US  equ 10000           ; a jiffy: QEMU's timer runs on the host's clock, which a busy host delays
USEC_PER_JIFFY      equ 10000           ; HZ = 100 (kernel/drivers/pit.inc)

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC clock_gettime, $times, nanosleep, puts, putchar, put_udec32, math_div32, math_mul32

        section .rodata
ct_other            db "clocktest: another clock refused (EINVAL)", 13, 10, 0
ct_other_bad        db "clocktest: FAIL: clock_gettime(CLOCK_REALTIME) was not refused", 13, 10, 0
ct_mono1            db "clocktest: monotonic over ", 0
ct_mono2            db " reads: ", 0
ct_mono3            db " distinct, ", 0
ct_mono4            db " jiffies", 13, 10, 0
ct_back             db "clocktest: FAIL: the clock went back", 13, 10, 0
ct_coarse           db "clocktest: FAIL: no more distinct readings than jiffies: the timer's count is not used", 13, 10, 0
ct_rate1            db "clocktest: rate: ", 0
ct_rate2            db " ms by the clock, ", 0
ct_rate3            db " jiffies; difference ", 0
ct_rate4            db " ms", 13, 10, 0
ct_rate_bad         db "clocktest: FAIL: the clock and the jiffies disagree by more than a jiffy", 13, 10, 0
ct_cost1            db "clocktest: a call takes ", 0
ct_cost2            db " us", 13, 10, 0
ct_ok               db "clocktest: ok", 13, 10, 0
ct_second           dd 1, 0             ; a timespec: one second

        section .bss
ct_ts               resb timespec_t_size
ct_prev             resd 1
ct_jiffy            resd 1
ct_began            resd 1

        section .text

; main: the checks of the file's header, in order.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
main:
        mov bx, CLOCK_REALTIME
        mov cx, ct_ts
        call clock_gettime
        mov si, ct_other_bad
        jnc .fail
        cmp ax, -EINVAL
        jne .fail
        mov si, ct_other
        call puts
        call ct_monotonic
        jc .fail
        call ct_rate
        jc .fail
        call ct_cost
        mov si, ct_ok
        call puts
        xor ax, ax
        ret
.fail:  call puts
        mov ax, EXIT_FAILURE
        ret

; ct_monotonic: CLOCKTEST_READS readings, none less than the one before, more distinct ones than jiffies passed.
;   in:  nothing
;   out: CF clear; or CF set and SI = the failure's line
ct_monotonic:
        call $times
        mov [ct_jiffy], ax
        mov [ct_jiffy + 2], dx
        call usec_now
        mov [ct_prev], ax
        mov [ct_prev + 2], dx
        mov cx, CLOCKTEST_READS
        xor bp, bp                      ; BP = the readings that moved on
.read:  call usec_now
        mov bx, ax
        mov di, dx
        sub ax, [ct_prev]
        sbb dx, [ct_prev + 2]           ; DX:AX = this reading less the last
        mov si, ct_back
        js .failed                      ; (negative: it went back)
        or ax, dx
        jz .same
        inc bp
.same:  mov [ct_prev], bx
        mov [ct_prev + 2], di
        loop .read
        call $times
        sub ax, [ct_jiffy]              ; AX = the jiffies passed (fewer than 65536)
        push ax
        mov si, ct_mono1
        call puts
        mov ax, CLOCKTEST_READS
        call .number
        mov si, ct_mono2
        call puts
        mov ax, bp
        call .number
        mov si, ct_mono3
        call puts
        pop ax
        push ax
        call .number
        mov si, ct_mono4
        call puts
        pop ax
        mov si, ct_coarse
        cmp bp, ax
        jbe .failed
        clc
        ret
.failed:
        stc
        ret
.number:                                ; AX printed in decimal
        xor dx, dx
        xor cx, cx
        jmp put_udec32

; ct_rate: the clock against the jiffies, from a jiffy's start to another's about a second later.
;   in:  nothing
;   out: CF clear; or CF set and SI = the failure's line
ct_rate:
        call ct_edge                    ; DX:AX = the clock at a jiffy's start, BX = that jiffy
        mov [ct_began], ax
        mov [ct_began + 2], dx
        mov [ct_jiffy], bx
        mov bx, ct_second
        xor cx, cx
        call nanosleep
        call ct_edge
        sub ax, [ct_began]
        sbb dx, [ct_began + 2]          ; DX:AX = the microseconds by the clock
        sub bx, [ct_jiffy]              ; BX = the jiffies
        push bx
        push ax
        push dx
        mov si, ct_rate1
        call puts
        xor cx, cx
        call usec_put_ms
        mov si, ct_rate2
        call puts
        mov ax, bx
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, ct_rate3
        call puts
        mov ax, USEC_PER_JIFFY
        mul bx                          ; DX:AX = the microseconds by the jiffies
        pop cx
        pop bx                          ; CX:BX = by the clock
        sub bx, ax
        sbb cx, dx                      ; CX:BX = the difference
        mov ax, bx
        mov dx, cx
        jns .positive
        push ax
        mov al, '-'
        call putchar
        pop ax
        not dx                          ; its size, for the check and the line
        neg ax
        sbb dx, -1
.positive:
        xor cx, cx
        call usec_put_ms
        mov si, ct_rate4
        call puts
        pop bx
        mov si, ct_rate_bad
        test dx, dx
        jnz .failed
        cmp ax, CLOCKTEST_SLACK_US
        ja .failed
        clc
        ret
.failed:
        stc
        ret

; ct_edge: wait for a jiffy to start (times() changes), then read the clock.
;   in:  nothing
;   out: DX:AX = the clock (microseconds), BX = the jiffy's low word
ct_edge:
        call $times
        mov bx, ax
.wait:  call $times
        cmp ax, bx
        je .wait
        mov bx, ax
        jmp usec_now

; ct_cost: time CLOCKTEST_CALLS calls of clock_gettime and print one's share.
;   in:  nothing
;   out: nothing
ct_cost:
        call usec_now
        mov [ct_began], ax
        mov [ct_began + 2], dx
        mov si, CLOCKTEST_CALLS
.call:  mov bx, CLOCK_MONOTONIC
        mov cx, ct_ts
        call clock_gettime
        dec si
        jnz .call
        call usec_now
        sub ax, [ct_began]
        sbb dx, [ct_began + 2]
        mov si, ct_cost1
        call puts
        xor cx, cx
        call usec_put_ms                ; (the total's milliseconds are a call's microseconds)
        mov si, ct_cost2
        jmp puts

%include "lib/usec.inc"
%include "user/libc/libc_shared.inc"
