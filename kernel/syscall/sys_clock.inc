; kernel/syscall/sys_clock.inc: what time it is, and setting it: the system calls of the real-time clock.
;
; Job: the system calls time (13), stime (25), gettimeofday (78) and settimeofday (79), on the battery-backed clock
; of kernel/drivers/cmos.inc, which keeps UTC; times (43), the timer's count of jiffies since the start; and
; clock_gettime (265) for CLOCK_MONOTONIC, the time since the start to about a microsecond (the timer chip's own
; count: kernel/drivers/pit.inc, "THE FINE CLOCK"), with which programs time what they do (docs/SPEED.md). Times are UNIX time: seconds since 1970-01-01 00:00:00 UTC, turned
; into a date and back by lib/time.inc.
; Decided 2026-12-07: perdiaOS has one clock, the real-time clock: every call reads it, and setting the time writes
; it. (Linux keeps a system clock of its own, set from the RTC at boot and counted on by the timer; "hwclock -w"
; writes it back.) Reading the chip costs a few port accesses, and a time read this way never drifts from the clock
; that survives power-off. The RTC counts whole seconds, so gettimeofday's microseconds are always 0.
; A clock that cannot be read (its date is not one, its update never ends, or its year is past what 32 bits of
; seconds reach) reads as 0, 1970-01-01 00:00:00, so that time never fails; date then shows 1970, the sign that the
; clock needs setting.
; time's result has 32 bits and AX has 16: perdiaOS returns it in DX:AX, as a 16-bit C compiler returns a long, by
; writing DX into the caller's saved registers (the user frame, kernel/syscall/syscall.inc).

        SYSCALL SYS_time,         sys_time
        SYSCALL SYS_stime,        sys_stime
        SYSCALL SYS_gettimeofday, sys_gettimeofday
        SYSCALL SYS_settimeofday, sys_settimeofday
        SYSCALL SYS_times,        sys_times
        SYSCALL SYS_clock_gettime, sys_clock_gettime

NSEC_PER_PIT_COUNT  equ 838             ; 10^9 / 1 193 182 = 838.095: a jiffy's last count ends 1.1 us early, never late

        section .rodata
clock_no_zone       times timezone_t_size db 0  ; gettimeofday's struct timezone: UTC, no summer time

        section .bss
clock_tm            resb tm_t_size      ; the clock's date and time
clock_seconds       resd 1              ; a time_t on its way to or from a program
clock_timeval       resb timeval_t_size
clock_timespec      resb timespec_t_size

        section .text

; clock_read: the time on the real-time clock.
;   in:  nothing
;   out: DX:AX = the seconds since 1970-01-01 00:00:00 UTC; 0 when the clock cannot be read
clock_read:
        push bx
        mov bx, clock_tm
        call cmos_get_time
        jc .unreadable
        cmp word [clock_tm + tm_t.year], TIME_LAST_YEAR
        ja .unreadable
        call time_from_civil
        pop bx
        ret
.unreadable:
        xor ax, ax
        xor dx, dx
        pop bx
        ret

; clock_set: set the real-time clock.
;   in:  DX:AX = the seconds since 1970-01-01 00:00:00 UTC
;   out: nothing
clock_set:
        push ax
        push bx
        mov bx, clock_tm
        call time_to_civil
        call time_weekday               ; AL = the day of the week
        call cmos_set_time
        pop bx
        pop ax
        ret

; sys_time: time(t): the time, in DX:AX (see the file's comment), and at t when t is not 0.
;   in:  BX = t, a 4-byte time_t in the caller's segment, or 0
;   out: CF clear, AX = the time's low word (the caller's DX gets its high word)
sys_time:
        call clock_read
        mov [clock_seconds], ax
        mov [clock_seconds + 2], dx
        test bx, bx
        jz .result
        mov di, bx
        mov si, clock_seconds
        mov cx, 4
        call copy_to_user
.result:
        push es
        mov es, [syscall_user_ss]       ; the caller's saved DX, in its user frame
        mov di, [syscall_user_sp]
        mov [es:di + user_frame_t.dx], dx
        pop es
        clc
        ret

; sys_times: times(buf): the jiffies since the kernel started (HZ a second), in DX:AX, as Linux's times() gives the
; time gone by in clock ticks; buf (Linux's struct tms, each process's own times) is not written. The window server
; times its animations, its cursor's blinking and the grace before a kill with it.
;   in:  BX = buf (not used)
;   out: CF clear, AX = the count's low word (the caller's DX gets its high word)
sys_times:
        call pit_jiffies
        jmp sys_time.result

; sys_clock_gettime: clock_gettime(clock, tp): the time since the kernel started as a struct timespec, for
; CLOCK_MONOTONIC only: the jiffies make the seconds and the 10 ms steps, the timer's counts the rest (pit_fine).
; Linux's other clocks are refused (CLOCK_REALTIME's whole seconds are gettimeofday's).
;   in:  BX = the clock, CX = tp, a struct timespec in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = EINVAL for another clock
sys_clock_gettime:
        cmp bx, CLOCK_MONOTONIC
        jne .invalid
        mov di, cx
        call pit_fine                   ; DX:AX = the jiffies, CX = the counts since the last
        push cx
        mov bx, HZ
        call math_div32                 ; DX:AX = the seconds, CX = the jiffies over
        mov [clock_timespec + timespec_t.tv_sec], ax
        mov [clock_timespec + timespec_t.tv_sec + 2], dx
        mov bx, cx
        mov ax, NSEC_PER_JIFFY & 0xFFFF
        mov dx, NSEC_PER_JIFFY >> 16
        call math_mul32                 ; DX:AX = their nanoseconds (at most 990 000 000)
        mov [clock_timespec + timespec_t.tv_nsec], ax
        mov [clock_timespec + timespec_t.tv_nsec + 2], dx
        pop ax
        mov bx, NSEC_PER_PIT_COUNT
        mul bx                          ; DX:AX = the counts' nanoseconds (below 10 000 000)
        add [clock_timespec + timespec_t.tv_nsec], ax
        adc [clock_timespec + timespec_t.tv_nsec + 2], dx
        mov si, clock_timespec
        mov cx, timespec_t_size
        call copy_to_user
        xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; sys_stime: stime(t): set the clock.
;   in:  BX = t, a 4-byte time_t in the caller's segment
;   out: CF clear and AX = 0; or CF set for a bad pointer (the clock not set: the call gives -EFAULT)
sys_stime:
        mov si, bx
        mov di, clock_seconds
        mov cx, 4
        call copy_from_user
        jc .done                        ; a bad pointer: the clock stays (the call gives -EFAULT)
        mov ax, [clock_seconds]
        mov dx, [clock_seconds + 2]
        call clock_set
        xor ax, ax
        clc
.done:  ret

; sys_gettimeofday: gettimeofday(tv, tz): the time as a struct timeval (microseconds 0), and a struct timezone of
; zeros (UTC).
;   in:  BX = tv in the caller's segment, or 0; CX = tz, or 0
;   out: CF clear and AX = 0
sys_gettimeofday:
        push cx
        call clock_read
        mov [clock_timeval + timeval_t.tv_sec], ax
        mov [clock_timeval + timeval_t.tv_sec + 2], dx
        xor ax, ax
        mov [clock_timeval + timeval_t.tv_usec], ax
        mov [clock_timeval + timeval_t.tv_usec + 2], ax
        test bx, bx
        jz .zone
        mov di, bx
        mov si, clock_timeval
        mov cx, timeval_t_size
        call copy_to_user
.zone:  pop di
        test di, di
        jz .done
        mov si, clock_no_zone
        mov cx, timezone_t_size
        call copy_to_user
.done:  xor ax, ax
        clc
        ret

; sys_settimeofday: settimeofday(tv, tz): set the clock to tv's seconds (its microseconds must be below a million;
; the RTC keeps whole seconds). tz is ignored, as perdiaOS keeps UTC.
;   in:  BX = tv in the caller's segment, or 0 (then nothing is set); CX = tz (not used)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL for microseconds of a second or more (or a bad pointer: the
;        call gives -EFAULT)
sys_settimeofday:
        test bx, bx
        jz .done
        mov si, bx
        mov di, clock_timeval
        mov cx, timeval_t_size
        call copy_from_user
        jc .invalid                     ; a bad pointer: the clock stays (the call gives -EFAULT)
        mov ax, [clock_timeval + timeval_t.tv_usec]
        mov dx, [clock_timeval + timeval_t.tv_usec + 2]
        cmp dx, USEC_PER_SEC >> 16
        jb .valid
        ja .invalid
        cmp ax, USEC_PER_SEC & 0xFFFF
        jae .invalid
.valid: mov ax, [clock_timeval + timeval_t.tv_sec]
        mov dx, [clock_timeval + timeval_t.tv_sec + 2]
        call clock_set
.done:  xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
