; kernel/syscall/sys_time.inc: waiting for a time to pass.
;
; Job: the system call nanosleep (162). nanosleep(req, rem) suspends the caller for the time in the struct timespec
; at req: seconds and nanoseconds. The kernel counts time in jiffies (HZ a second, kernel/drivers/pit.inc), so the
; time is rounded UP to whole jiffies, and one more is added because the jiffy under way is already partly gone: a
; sleep is never shorter than asked, as on Linux. The caller SLEEPS (kernel/proc/sched.inc) on CHAN_TICK, which the
; timer wakes at every tick, until the jiffy count reaches the time it wants: other processes run meanwhile. A
; signal ends the sleep early with -EINTR, as on Linux, and so does the terminal's INTR character (Ctrl+C) for a
; process of the terminal's foreground group (the shell's own "sleep", which ignores SIGINT, stops so); then rem
; (when it is not 0) gets the time still left, as on Linux, to the jiffy.
; A 16-bit kernel has limits Linux has not: tv_sec above NANOSLEEP_MAX_SEC (65535 seconds, about 18 hours) is
; refused with EINVAL, so that the jiffies fit in 32 bits.

NANOSLEEP_MAX_SEC   equ 0xFFFF
NSEC_PER_JIFFY      equ NSEC_PER_SEC / HZ
NSEC_STEP           equ 10000           ; nanoseconds to jiffies in two divisions small enough for 16 bits:
JIFFY_STEPS         equ NSEC_PER_JIFFY / NSEC_STEP  ; / 10000, then / 1000

        SYSCALL SYS_nanosleep, sys_nanosleep

        section .bss
sleep_time          resb timespec_t_size

        section .text

; sys_nanosleep: nanosleep(req, rem).
;   in:  BX = the offset of a struct timespec (the time to wait) in the caller's segment, CX = rem: where the time
;        left goes when the sleep is cut short (0: nowhere)
;   out: CF clear and AX = 0 once the time has passed; or CF set and AX = EINVAL for a bad time, or EINTR when an
;        INTR ended the sleep early; a bad req pointer returns at once (the call gives -EFAULT)
sys_nanosleep:
        mov bp, cx                      ; BP = rem
        mov si, bx
        mov di, sleep_time
        mov cx, timespec_t_size
        call copy_from_user
        jc .invalid                     ; a bad pointer: no sleep (the call gives -EFAULT)
        cmp word [sleep_time + timespec_t.tv_sec + 2], 0
        jne .invalid                    ; more than NANOSLEEP_MAX_SEC seconds, or negative
        mov ax, [sleep_time + timespec_t.tv_nsec]
        mov dx, [sleep_time + timespec_t.tv_nsec + 2]
        cmp dx, NSEC_PER_SEC >> 16      ; tv_nsec must be below 10^9
        jb .nsec_ok
        ja .invalid
        cmp ax, NSEC_PER_SEC & 0xFFFF
        jae .invalid
.nsec_ok:
        add ax, (NSEC_PER_JIFFY - 1) & 0xFFFF   ; round up: (nsec + a jiffy - 1) / a jiffy
        adc dx, (NSEC_PER_JIFFY - 1) >> 16
        mov bx, NSEC_STEP
        call math_div32
        mov bx, JIFFY_STEPS
        call math_div32                 ; DX:AX = the jiffies for tv_nsec (at most HZ)
        mov si, ax
        mov di, dx
        mov ax, [sleep_time + timespec_t.tv_sec]
        xor dx, dx
        mov bx, HZ
        call math_mul32                 ; DX:AX = the jiffies for tv_sec
        add ax, si
        adc dx, di
        add ax, 1                       ; the jiffy already under way
        adc dx, 0
        mov si, ax                      ; DI:SI = the jiffies to wait
        mov di, dx
        call pit_jiffies
        add si, ax                      ; DI:SI = the jiffy count to wake at
        adc di, dx
        cli                             ; from each look to the sleep: no tick missed
.tick:  call tty_intr_here
        jc .intr
        call proc_signalled
        jc .interrupted
        call pit_jiffies
        sub ax, si                      ; now - the time to wake: not negative once it has come (right across a
        sbb dx, di                      ; wrap of the count)
        jns .done
        mov ax, CHAN_TICK
        call proc_sleep
        jmp .tick
.done:  sti
        xor ax, ax
        clc
        ret
.intr:  sti
        call tty_intr_take              ; shows "^C"
.interrupted:
        sti
        test bp, bp
        jz .eintr
        call pit_jiffies
        sub si, ax                      ; DI:SI = the jiffies left (0 when the time has come meanwhile)
        sbb di, dx
        jns .left
        xor si, si
        xor di, di
.left:  mov ax, si
        mov dx, di
        mov bx, HZ
        call math_div32                 ; DX:AX = the seconds, CX = the jiffies over
        mov [sleep_time + timespec_t.tv_sec], ax
        mov [sleep_time + timespec_t.tv_sec + 2], dx
        mov ax, NSEC_PER_JIFFY & 0xFFFF
        mov dx, NSEC_PER_JIFFY >> 16
        mov bx, cx
        call math_mul32                 ; (at most 99 jiffies: 990 000 000 ns fit in DX:AX)
        mov [sleep_time + timespec_t.tv_nsec], ax
        mov [sleep_time + timespec_t.tv_nsec + 2], dx
        mov si, sleep_time
        mov di, bp
        mov cx, timespec_t_size
        call copy_to_user
.eintr: mov ax, EINTR
        stc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
