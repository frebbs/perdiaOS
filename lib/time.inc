; lib/time.inc: calendar dates and UNIX time.
;
; Job: turn a date and time of day (a tm_t: year, month, day, hour, minute, second) into UNIX time and back, and
; tell a time's day of the week (1970-01-01 was a Thursday; a week is seven days on from it). UNIX
; time counts the seconds since 1970-01-01 00:00:00 UTC, ignoring leap seconds: every day has 86400 seconds, so a
; date's seconds are (days since 1970-01-01) * 86400 + hours * 3600 + minutes * 60 + seconds. The calendar is the
; Gregorian one: a year is a leap year (366 days, a 29th of February) when it divides by 4, except a year that ends
; a century (1900, 2100), which is a leap year only when it divides by 400 (2000).
; A 32-bit count of seconds lasts until 2106-02-07, so the years these routines handle are 1970 to 2105. The CPU
; has 16-bit registers: a count of seconds lives in DX:AX and is worked on with lib/math.inc. Shared by the kernel
; (file times, the real-time clock) and by programs (ls -l, date): nothing here touches hardware or kernel state.

TIME_EPOCH_YEAR     equ 1970
TIME_LAST_YEAR      equ 2105            ; the last whole year a 32-bit count of seconds reaches
DAYS_PER_YEAR       equ 365
SECONDS_PER_MINUTE  equ 60
MINUTES_PER_HOUR    equ 60
HOURS_PER_DAY       equ 24
SECONDS_PER_HOUR    equ 3600
SECONDS_PER_HALF_DAY equ 43200          ; 86400, a day, does not fit in 16 bits: a day is two of these
MONTH_MARCH         equ 3               ; the first month after a leap day
DAYS_PER_WEEK       equ 7
EPOCH_WEEKDAY       equ 4               ; 1970-01-01 was a Thursday (0 = Sunday)

; A broken-down date and time, as C's struct tm holds it (but with the year in full and the month from 1).
struc tm_t
    .year       resw 1                  ; 1970 to 2105
    .month      resb 1                  ; 1 (January) to 12
    .day        resb 1                  ; 1 to 31
    .hour       resb 1                  ; 0 to 23
    .minute     resb 1                  ; 0 to 59
    .second     resb 1                  ; 0 to 59
    .pad        resb 1
endstruc

        section .rodata
; Days before each month's first day in a year without a leap day (in a leap year, add 1 from March on).
time_month_days     dw 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
TIME_MONTHS         equ ($ - time_month_days) / 2

        section .text

; time_is_leap: is a year a leap year?
;   in:  AX = the year
;   out: CF set when it is a leap year, clear when not
time_is_leap:
        push ax
        push cx
        push dx
        test al, 3
        jnz .no                         ; does not divide by 4
        xor dx, dx
        mov cx, 100
        div cx                          ; AX = the century, DX = the year in it
        test dx, dx
        jnz .yes                        ; divides by 4, not a century's last year
        test al, 3
        jnz .no                         ; a century's last year: leap only if it divides by 400
.yes:   stc
        jmp .done
.no:    clc
.done:  pop dx
        pop cx
        pop ax
        ret

; time_from_civil: a date and time of day, taken as UTC, in UNIX time. A month out of range counts as January and a
; day 0 as the 1st.
;   in:  BX = a tm_t
;   out: DX:AX = the seconds since 1970-01-01 00:00:00
time_from_civil:
        push bx
        push cx
        push si
        push di
        xor di, di                      ; DI = days since 1970-01-01 (they fit in 16 bits until 2149)
        mov ax, TIME_EPOCH_YEAR
.year:  cmp ax, [bx + tm_t.year]        ; add each whole year before this one
        jae .month
        add di, DAYS_PER_YEAR
        call time_is_leap
        adc di, 0                       ; and its 29th of February
        inc ax
        jmp .year
.month: mov al, [bx + tm_t.month]       ; then the days before this month
        xor ah, ah
        dec ax
        cmp ax, TIME_MONTHS - 1
        jbe .in_range
        xor ax, ax
.in_range:
        mov si, ax
        shl si, 1
        add di, [time_month_days + si]
        cmp ax, MONTH_MARCH - 1
        jb .day
        mov ax, [bx + tm_t.year]
        call time_is_leap
        adc di, 0                       ; this year's 29th of February, if it has one
.day:   mov al, [bx + tm_t.day]         ; and the days of this month before this one
        xor ah, ah
        test ax, ax
        jz .days
        dec ax
.days:  add di, ax
        mov ax, di                      ; seconds = days * 86400 ...
        xor dx, dx
        push bx
        mov bx, SECONDS_PER_HALF_DAY
        call math_mul32
        pop bx
        shl ax, 1
        rcl dx, 1
        mov si, ax                      ; DI:SI = the seconds so far
        mov di, dx
        mov al, [bx + tm_t.hour]        ; ... + hours * 3600
        xor ah, ah
        mov cx, SECONDS_PER_HOUR
        mul cx
        add si, ax
        adc di, dx
        mov al, [bx + tm_t.minute]      ; ... + minutes * 60
        mov cl, SECONDS_PER_MINUTE
        mul cl
        add si, ax
        adc di, 0
        mov al, [bx + tm_t.second]      ; ... + seconds
        xor ah, ah
        add si, ax
        adc di, 0
        mov ax, si
        mov dx, di
        pop di
        pop si
        pop cx
        pop bx
        ret

; time_to_civil: UNIX time as a date and time of day (UTC).
;   in:  DX:AX = the seconds since 1970-01-01 00:00:00, BX = a tm_t to fill
;   out: nothing (the tm_t is filled)
time_to_civil:
        push ax
        push cx
        push dx
        push si
        push di
        push bx
        mov bx, SECONDS_PER_MINUTE
        call math_div32                 ; DX:AX = minutes, CX = the second
        pop bx
        mov [bx + tm_t.second], cl
        push bx
        mov bx, MINUTES_PER_HOUR
        call math_div32                 ; DX:AX = hours, CX = the minute
        pop bx
        mov [bx + tm_t.minute], cl
        push bx
        mov bx, HOURS_PER_DAY
        call math_div32                 ; AX = days (DX is 0 before 2106), CX = the hour
        pop bx
        mov [bx + tm_t.hour], cl
        mov si, ax                      ; SI = days not yet counted
        mov ax, TIME_EPOCH_YEAR
.year:  mov cx, DAYS_PER_YEAR           ; take whole years off while the days hold one
        call time_is_leap
        adc cx, 0
        cmp si, cx
        jb .this_year
        sub si, cx
        inc ax
        jmp .year
.this_year:
        mov [bx + tm_t.year], ax
        xor dx, dx
        call time_is_leap
        adc dx, 0                       ; DX = 1 in a leap year: its months from March start a day later
        mov cx, TIME_MONTHS - 1         ; the last month that starts on or before the day
.month: mov di, cx
        shl di, 1
        mov ax, [time_month_days + di]
        cmp cx, MONTH_MARCH - 1
        jb .start
        add ax, dx
.start: cmp si, ax
        jae .this_month                 ; January always is (it starts on day 0)
        dec cx
        jmp .month
.this_month:
        sub si, ax
        inc cx
        mov [bx + tm_t.month], cl
        inc si
        mov ax, si
        mov [bx + tm_t.day], al
        pop di
        pop si
        pop dx
        pop cx
        pop ax
        ret

; time_weekday: the day of the week of a UNIX time (UTC).
;   in:  DX:AX = the seconds since 1970-01-01 00:00:00
;   out: AL = the day of the week: 0 = Sunday ... 6 = Saturday
time_weekday:
        push bx
        push cx
        push dx
        mov bx, SECONDS_PER_HALF_DAY
        call math_div32                 ; DX:AX = half days
        shr dx, 1
        rcr ax, 1                       ; AX = days (DX is 0 before 2149)
        add ax, EPOCH_WEEKDAY
        xor dx, dx
        mov bx, DAYS_PER_WEEK
        div bx
        mov al, dl
        pop dx
        pop cx
        pop bx
        ret
