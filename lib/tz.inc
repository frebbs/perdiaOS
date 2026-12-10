; lib/tz.inc: the time zone: a TZ string in POSIX's form, read from /etc/TZ, and the local time it gives.
;
; Job: turn the clock's UTC (the real-time clock keeps UTC: docs/HARDWARE.md) into the time on the wall, for the
; programs that show one (date, /bin/clock, the window server's bar). The zone is a line of text in /etc/TZ, in the
; form POSIX gives the TZ variable, which UNIX programs read and which has the rules of daylight saving time in it:
;       CET-1CEST,M3.5.0,M10.5.0/3
; the standard zone's name (three letters or more, or any text in <...>), its offset from UTC (hours, hh:mm accepted;
; the sign is POSIX's: WEST of Greenwich is positive, so Central European Time, an hour east, is -1), then if the
; zone has daylight saving time its name, its offset (default one hour more than the standard's), and the rules of
; its start and its end, "Mm.w.d/time": month m, week w (1 to 5: 5 is the last one) and weekday d (0 is Sunday), at
; the time (hours, default 2) of the local time then in force (the standard time at the start, the daylight time at
; the end). Without rules a zone with daylight saving uses the United States's (M3.2.0,M11.1.0). A rule may also be a
; day of the year: "Jn" is day n from 1 to 365 counting no 29th of February (J60 is always 1 March), and plain "n" is
; day n from 0 to 365 counting it (60 is 1 March only in a common year); either may be followed by "/time" too. A TZ
; that is wrong makes the zone UTC, as a missing or empty /etc/TZ does.
; An example: "UTC0" (the same as no file), "EST5EDT", "IST-5:30", "<+0545>-5:45", "AEST-10AEDT,M10.1.0,M4.1.0/3".
;
; tz_load reads the file, tz_local turns UTC (seconds since 1970, in DX:AX) into local time in the same form, and says
; in tz_t.in_dst whether daylight saving time is in force, and tz_zone_name gives the name in force. The seconds then
; go to time_to_civil (lib/time.inc) as UTC's do. tz_unlocal is the inverse, for "date -s". The kernel's clock and
; the times in the files' inodes stay UTC; the programs that show a file's time turn it with tz_local.
; A program that includes this file includes lib/time.inc first, imports open, read, close, math_div32 and math_mul32
; from libc, and calls tz_load once (a window server again when it reads its configuration).

TZ_NAME_MAX         equ 7               ; the characters of a zone's name kept
TZ_TEXT_MAX         equ 63              ; the longest TZ string read
TZ_DEFAULT_TIME     equ 120             ; a rule's time when it has none: 2:00, in minutes
TZ_US_START_MONTH   equ 3               ; the rules a zone with daylight saving time and none of its own has: the second
TZ_US_START_WEEK    equ 2               ;   Sunday of March to the first Sunday of November (the United States's)
TZ_US_END_MONTH     equ 11
TZ_US_END_WEEK      equ 1
TZ_DST_EXTRA        equ 60              ; the default daylight saving offset: an hour more than the standard, in minutes
TZ_RULE_MONTH      equ 0               ; a rule's kinds: "Mm.w.d"
TZ_RULE_JULIAN     equ 1               ; "Jn": 1 to 365, February 29th not counted
TZ_RULE_DAY        equ 2               ; "n": 0 to 365, February 29th counted
TZ_FEB_29_INDEX    equ 59              ; the day index (from 0) of 29 February in a leap year
TZ_DAY_SECONDS_LOW equ 0x5180          ; 86400 = 0x15180: the low word of a day's seconds (its high word is 1)
TZ_WEEK_LAST        equ 5               ; week 5 of a rule: the last one of the month

; A rule: the date of a change of time.
struc tz_rule_t
    .month      resb 1                  ; 1 to 12
    .week       resb 1                  ; 1 to 5
    .day        resb 1                  ; 0 (Sunday) to 6
    .kind       resb 1                  ; TZ_RULE_MONTH, TZ_RULE_JULIAN or TZ_RULE_DAY
    .time       resw 1                  ; minutes after midnight (signed), of the local time then in force
    .yday       resw 1                  ; the day of the year of a "Jn" or "n" rule
endstruc

; The zone.
struc tz_t
    .std_name   resb TZ_NAME_MAX + 1
    .dst_name   resb TZ_NAME_MAX + 1
    .std_min    resw 1                  ; minutes to add to UTC for the standard time (CET: +60)
    .dst_min    resw 1                  ; and for the daylight saving time
    .has_dst    resb 1                  ; 1: the zone has daylight saving time
    .in_dst     resb 1                  ; 1: tz_local found it in force
    .start      resb tz_rule_t_size
    .end        resb tz_rule_t_size
endstruc

        section .rodata
tz_path             db "/etc/TZ", 0
tz_utc_name         db "UTC", 0

        section .bss
        alignb 2
tz_state            resb tz_t_size
tz_text             resb TZ_TEXT_MAX + 1
tz_year             resw 1              ; the year being worked on
tz_utc              resw 2              ; the time asked about, and the two changes of that year (UTC, as seconds)
tz_change           resw 4
tz_tm               resb tm_t_size

        section .text

; tz_set_utc: the zone is UTC, without daylight saving time.
;   in:  nothing
;   out: nothing
tz_set_utc:
        push ax
        push cx
        push si
        push di
        mov di, tz_state
        mov cx, tz_t_size
        xor al, al
        rep stosb
        mov si, tz_utc_name
        mov di, tz_state + tz_t.std_name
        mov cx, 4                       ; "UTC" and its zero
        rep movsb
        pop di
        pop si
        pop cx
        pop ax
        ret

; tz_load: read the zone from /etc/TZ. A missing or wrong file leaves it UTC.
;   in:  nothing
;   out: nothing
tz_load:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        call tz_set_utc
        mov bx, tz_path
        mov cx, O_RDONLY
        call open
        jc .done
        mov bx, ax                      ; BX = the descriptor
        mov cx, tz_text
        mov dx, TZ_TEXT_MAX
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .done
        test ax, ax
        jz .done
        mov di, tz_text
        add di, ax
        mov byte [di], 0
        mov si, tz_text
        call tz_parse
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; tz_parse: read a TZ string into the zone (the file's header); the zone is UTC when it is wrong.
;   in:  SI = the text (it ends at a zero, a space or a line end)
;   out: CF clear when it was right; CF set when not
tz_parse:
        push ax
        push si
        push di
        call tz_set_utc
        mov di, tz_state + tz_t.std_name
        call tz_name
        jc .bad
        call tz_offset                  ; AX = the minutes, west positive
        jc .bad
        neg ax
        mov [tz_state + tz_t.std_min], ax
        call tz_at_end
        jz .good                        ; no daylight saving time
        mov di, tz_state + tz_t.dst_name
        call tz_name
        jc .bad
        mov byte [tz_state + tz_t.has_dst], 1
        mov ax, [tz_state + tz_t.std_min]
        add ax, TZ_DST_EXTRA
        mov [tz_state + tz_t.dst_min], ax
        call tz_at_end
        jz .us
        cmp byte [si], ','
        je .rules
        call tz_offset                  ; the daylight saving offset
        jc .bad
        neg ax
        mov [tz_state + tz_t.dst_min], ax
        call tz_at_end
        jz .us
.rules: cmp byte [si], ','
        jne .bad
        inc si
        mov di, tz_state + tz_t.start
        call tz_rule
        jc .bad
        cmp byte [si], ','
        jne .bad
        inc si
        mov di, tz_state + tz_t.end
        call tz_rule
        jc .bad
        call tz_at_end
        jnz .bad
        jmp .good
.us:    mov byte [tz_state + tz_t.start + tz_rule_t.month], TZ_US_START_MONTH
        mov byte [tz_state + tz_t.start + tz_rule_t.week], TZ_US_START_WEEK
        mov byte [tz_state + tz_t.end + tz_rule_t.month], TZ_US_END_MONTH
        mov byte [tz_state + tz_t.end + tz_rule_t.week], TZ_US_END_WEEK
        mov word [tz_state + tz_t.start + tz_rule_t.time], TZ_DEFAULT_TIME
        mov word [tz_state + tz_t.end + tz_rule_t.time], TZ_DEFAULT_TIME
.good:  pop di
        pop si
        pop ax
        clc
        ret
.bad:   call tz_set_utc
        pop di
        pop si
        pop ax
        stc
        ret

; tz_at_end: is the text at its end (a zero, a space or a line end)?
;   in:  SI = the text
;   out: ZF set when it is
tz_at_end:
        cmp byte [si], 0
        je .yes
        cmp byte [si], ' '
        ja .no
.yes:   cmp al, al                      ; (ZF set)
        ret
.no:    cmp byte [si], 0                ; (ZF clear: the byte is not 0)
        ret

; tz_name: copy a zone's name: three letters or more, or any text in <...>; at most TZ_NAME_MAX characters are kept.
;   in:  SI = the text, DI = where the name goes (TZ_NAME_MAX + 1 bytes)
;   out: CF clear and SI past the name; CF set when there is no name
tz_name:
        push ax
        push cx
        push di
        xor cx, cx                      ; CX = the characters read
        cmp byte [si], '<'
        je .quoted
.letter:
        mov al, [si]
        or al, 0x20                     ; to lower case, for the test only
        sub al, 'a'
        cmp al, 'z' - 'a'
        ja .end
        call .keep
        jmp .letter
.quoted:
        inc si
.in:    mov al, [si]
        test al, al
        jz .bad
        inc si
        cmp al, '>'
        je .closed
        dec si
        call .keep
        jmp .in
.closed:
        cmp cx, 1
        jb .bad
        jmp .ok
.end:   cmp cx, 3
        jb .bad
.ok:    pop di
        pop cx
        pop ax
        clc
        ret
.bad:   pop di
        pop cx
        pop ax
        stc
        ret
.keep:  cmp cx, TZ_NAME_MAX
        jae .skip
        mov al, [si]
        mov [di], al
        mov byte [di + 1], 0
        inc di
.skip:  inc si
        inc cx
        ret

; tz_digits: a decimal number of up to three digits.
;   in:  SI = the text
;   out: CF clear, AX = the number and SI past it; CF set when there is no digit
tz_digits:
        push bx
        push cx
        push dx
        xor ax, ax
        xor ch, ch                      ; CH = the digits read
        mov bx, 10
.digit: mov cl, [si]
        sub cl, '0'
        cmp cl, 9
        ja .done
        cmp ch, 3
        jae .done
        mul bx                          ; (the number is under 1000: DX stays 0)
        add al, cl
        adc ah, 0
        inc si
        inc ch
        jmp .digit
.done:  cmp ch, 1                       ; CF set when there was no digit
        pop dx
        pop cx
        pop bx
        ret

; tz_offset: an offset or a time, [+-]hh[:mm[:ss]] (the seconds are read and dropped).
;   in:  SI = the text
;   out: CF clear, AX = the minutes (signed, as written) and SI past it; CF set when it is not one
tz_offset:
        push bx
        push cx
        push dx
        xor bx, bx                      ; BX = 1 for a minus sign
        cmp byte [si], '-'
        jne .plus
        inc bx
        inc si
        jmp .hours
.plus:  cmp byte [si], '+'
        jne .hours
        inc si
.hours: call tz_digits
        jc .done
        mov cx, 60
        mul cx
        mov cx, ax                      ; CX = the minutes so far
        cmp byte [si], ':'
        jne .sign
        inc si
        call tz_digits
        jc .done
        add cx, ax
        cmp byte [si], ':'
        jne .sign
        inc si
        call tz_digits
        jc .done
.sign:  mov ax, cx
        test bx, bx
        jz .ok
        neg ax
.ok:    clc
.done:  pop dx
        pop cx
        pop bx
        ret

; tz_rule: a rule, "Mm.w.d" with "/time" after it or not.
;   in:  SI = the text, DI = a tz_rule_t
;   out: CF clear and SI past it; CF set when it is not a rule
tz_rule:
        push ax
        mov byte [di + tz_rule_t.kind], TZ_RULE_DAY
        cmp byte [si], 'J'
        jne .plain
        inc si
        mov byte [di + tz_rule_t.kind], TZ_RULE_JULIAN
.plain: cmp byte [si], 'M'
        je .month
        call tz_digits                  ; "Jn" and "n"
        jc .bad
        cmp ax, 365
        ja .bad
        cmp byte [di + tz_rule_t.kind], TZ_RULE_JULIAN
        jne .keep
        test ax, ax
        jz .bad                         ; J0 is not a day
.keep:  mov [di + tz_rule_t.yday], ax
        jmp .at
.month: cmp byte [di + tz_rule_t.kind], TZ_RULE_JULIAN
        je .bad                         ; "JM3..."
        mov byte [di + tz_rule_t.kind], TZ_RULE_MONTH
        inc si
        call tz_digits
        jc .bad
        cmp ax, 1
        jb .bad
        cmp ax, 12
        ja .bad
        mov [di + tz_rule_t.month], al
        cmp byte [si], '.'
        jne .bad
        inc si
        call tz_digits
        jc .bad
        cmp ax, 1
        jb .bad
        cmp ax, TZ_WEEK_LAST
        ja .bad
        mov [di + tz_rule_t.week], al
        cmp byte [si], '.'
        jne .bad
        inc si
        call tz_digits
        jc .bad
        cmp ax, 6
        ja .bad
        mov [di + tz_rule_t.day], al
.at:    mov word [di + tz_rule_t.time], TZ_DEFAULT_TIME
        cmp byte [si], '/'
        jne .ok
        inc si
        call tz_offset
        jc .bad
        mov [di + tz_rule_t.time], ax
.ok:    pop ax
        clc
        ret
.bad:   pop ax
        stc
        ret

; tz_add_minutes: add a signed number of minutes to a time.
;   in:  DX:AX = the seconds, CX = the minutes
;   out: DX:AX = the sum
tz_add_minutes:
        push bx
        push si
        push di
        mov si, ax
        mov di, dx
        mov ax, cx
        mov bx, SECONDS_PER_MINUTE
        imul bx                         ; DX:AX = the seconds to add (signed)
        add ax, si
        adc dx, di
        pop di
        pop si
        pop bx
        ret

; tz_rule_time: the time (UTC, as if the zone were UTC: no offset yet) a rule's change falls on in tz_year: the
; weekday of the rule's week in its month, at its time of day.
;   in:  SI = a tz_rule_t, tz_year
;   out: DX:AX = the seconds
tz_rule_time:
        push bx
        push cx
        push si
        push di
        mov ax, [tz_year]
        mov [tz_tm + tm_t.year], ax
        mov al, [si + tz_rule_t.month]
        mov byte [tz_tm + tm_t.day], 1
        cmp byte [si + tz_rule_t.kind], TZ_RULE_MONTH
        je .month
        mov al, 1                       ; a day of the year: counted from 1 January
.month: mov [tz_tm + tm_t.month], al
        xor ax, ax
        mov [tz_tm + tm_t.hour], al     ; (hour, minute, second and the pad: 0)
        mov [tz_tm + tm_t.minute], al
        mov [tz_tm + tm_t.second], al
        mov bx, tz_tm
        call time_from_civil            ; DX:AX = the first of the month (or of the year)
        cmp byte [si + tz_rule_t.kind], TZ_RULE_MONTH
        jne .yearday
        jmp .weekday
.yearday:
        mov cx, [si + tz_rule_t.yday]   ; the days after 1 January
        cmp byte [si + tz_rule_t.kind], TZ_RULE_JULIAN
        jne .days
        dec cx                          ; "Jn" counts from 1
        cmp cx, TZ_FEB_29_INDEX
        jb .days
        push ax                         ; from March on, a leap year's 29 February is one more day
        mov ax, [tz_year]
        call time_is_leap
        pop ax
        jnc .days
        inc cx
.days:  mov bx, ax                      ; DI:BX = 1 January; add CX days
        mov di, dx
        mov ax, TZ_DAY_SECONDS_LOW
        mul cx                          ; DX:AX = CX * 0x5180
        add dx, cx                      ; plus CX * 0x10000: CX days of 86400 seconds
        add ax, bx
        adc dx, di
        jmp .at
.weekday:
        call time_weekday               ; AL = its weekday
        mov cl, [si + tz_rule_t.day]
        sub cl, al
        jae .delta
        add cl, DAYS_PER_WEEK
.delta: mov al, [si + tz_rule_t.week]   ; the day: 1 + the days to the first such weekday + 7 for each week more
        dec al
        mov ah, DAYS_PER_WEEK
        mul ah
        add al, cl
        inc al                          ; AL = the day of the month
        mov cl, al
        mov al, [si + tz_rule_t.month]  ; CH = the month's length
        xor ah, ah
        mov bx, ax
        dec bx
        shl bx, 1
        cmp al, 12
        jae .december
        mov ax, [time_month_days + bx + 2]
        jmp .length
.december:
        mov ax, DAYS_PER_YEAR
.length:
        sub ax, [time_month_days + bx]  ; the days between this month's first day and the next one's
        mov ch, al
        cmp byte [si + tz_rule_t.month], 2
        jne .fits
        push ax
        mov ax, [tz_year]
        call time_is_leap
        pop ax
        jnc .fits
        inc ch                          ; a 29th of February
.fits:  cmp cl, ch
        jbe .set
        sub cl, DAYS_PER_WEEK           ; week 5 reaches past the month: the last one is a week back
        jmp .fits
.set:   mov [tz_tm + tm_t.day], cl
        mov bx, tz_tm
        call time_from_civil
.at:    mov cx, [si + tz_rule_t.time]
        call tz_add_minutes
        pop di
        pop si
        pop cx
        pop bx
        ret

; tz_below: is one time before another?
;   in:  DX:AX = the first, CX:BX = the second (seconds, unsigned)
;   out: CF set when the first is the earlier
tz_below:
        cmp dx, cx
        jne .done
        cmp ax, bx
.done:  ret

; tz_local: UTC as the local time of the zone.
;   in:  DX:AX = the seconds since 1970-01-01 00:00:00 UTC
;   out: DX:AX = the seconds of the local time (the same count: its civil date is the wall's), tz_t.in_dst set when
;        daylight saving time is in force
tz_local:
        push bx
        push cx
        push si
        mov [tz_utc], ax
        mov [tz_utc + 2], dx
        mov byte [tz_state + tz_t.in_dst], 0
        mov cx, [tz_state + tz_t.std_min]
        cmp byte [tz_state + tz_t.has_dst], 0
        je .add
        call tz_add_minutes             ; the year, as the standard time says it
        mov bx, tz_tm
        call time_to_civil
        mov ax, [tz_tm + tm_t.year]
        mov [tz_year], ax
        mov si, tz_state + tz_t.start
        call tz_rule_time               ; the start: a time of the standard time, so UTC is that much earlier
        mov cx, [tz_state + tz_t.std_min]
        neg cx
        call tz_add_minutes
        mov [tz_change], ax             ; [tz_change] = the start, UTC
        mov [tz_change + 2], dx
        mov si, tz_state + tz_t.end
        call tz_rule_time               ; the end: a time of the daylight saving time
        mov cx, [tz_state + tz_t.dst_min]
        neg cx
        call tz_add_minutes
        mov [tz_change + 4], ax         ; [tz_change + 4] = the end, UTC
        mov [tz_change + 6], dx
        ; Daylight saving time is in force between the start and the end when the start is the earlier (the north's
        ; year); in the south the start is the later, and it is in force from the start to the year's end and from
        ; its beginning to the end: that is, unless the time is from the end to the start.
        mov ax, [tz_utc]
        mov dx, [tz_utc + 2]
        mov bx, [tz_change]
        mov cx, [tz_change + 2]
        call tz_below
        mov si, 0
        rcl si, 1                       ; SI = 1 when the time is before the start
        mov ax, [tz_utc]
        mov dx, [tz_utc + 2]
        mov bx, [tz_change + 4]
        mov cx, [tz_change + 6]
        call tz_below
        mov bx, 0
        rcl bx, 1                       ; BX = 1 when it is before the end
        mov ax, [tz_change]
        mov dx, [tz_change + 2]
        mov cx, [tz_change + 6]
        push bx
        mov bx, [tz_change + 4]
        call tz_below                   ; CF set: the start is before the end (the north)
        pop bx
        jnc .south
        test si, si
        jnz .std                        ; the north: before the start, standard
        test bx, bx
        jnz .dst                        ; ...from the start to the end, daylight saving
        jmp .std
.south: test si, si
        jz .dst                         ; the south: from the start on, daylight saving
        test bx, bx
        jnz .dst                        ; ...and until the end
.std:   mov cx, [tz_state + tz_t.std_min]
        jmp .utc
.dst:   mov byte [tz_state + tz_t.in_dst], 1
        mov cx, [tz_state + tz_t.dst_min]
.utc:   mov ax, [tz_utc]
        mov dx, [tz_utc + 2]
.add:   call tz_add_minutes
        pop si
        pop cx
        pop bx
        ret

; tz_zone_name: the name of the zone in force: the daylight saving time's when tz_local found it.
;   in:  nothing
;   out: SI = the name (zero-terminated)
tz_zone_name:
        mov si, tz_state + tz_t.std_name
        cmp byte [tz_state + tz_t.in_dst], 0
        je .done
        mov si, tz_state + tz_t.dst_name
.done:  ret

; tz_unlocal: local time as UTC, the inverse of tz_local: the standard offset is tried first, then the daylight saving
; one, and the first that tz_local turns back into the same local time is the answer. A local time that happens twice
; (the hour the clocks go back) gives the later of the two; one that never happens (the hour they go forward) is
; taken as in the standard time.
;   in:  DX:AX = the seconds of a local time (a civil date made with time_from_civil)
;   out: DX:AX = the seconds since 1970-01-01 00:00:00 UTC
tz_unlocal:
        push bx
        push cx
        push si
        push di
        mov si, ax                      ; DI:SI = the local time asked
        mov di, dx
        mov cx, [tz_state + tz_t.std_min]
        neg cx
        call tz_add_minutes             ; DX:AX = the candidate with the standard offset
        push dx
        push ax
        call tz_local
        cmp ax, si
        jne .other
        cmp dx, di
        je .std
.other: cmp byte [tz_state + tz_t.has_dst], 0
        je .std
        mov ax, si
        mov dx, di
        mov cx, [tz_state + tz_t.dst_min]
        neg cx
        call tz_add_minutes             ; the candidate with the daylight saving offset
        push dx
        push ax
        call tz_local
        cmp ax, si
        jne .gap
        cmp dx, di
        jne .gap
        pop ax
        pop dx
        add sp, 4                       ; (the standard candidate is not needed)
        jmp .done
.gap:   add sp, 4
.std:   pop ax                          ; the standard candidate: also the answer in the missing hour
        pop dx
.done:  pop di
        pop si
        pop cx
        pop bx
        ret
