; user/bin/date.asm: /bin/date: show the date and time, or set them.
;
; Job: what UNIX date does. With no arguments it asks the kernel for the time (the time system call: seconds since
; 1970-01-01 00:00:00 UTC, read from the real-time clock) and prints it in date's own format:
;   Mon Dec  7 10:15:00 UTC 2026
; the day of the week, the month, the day of the month, the time, the time zone and the year. perdiaOS keeps the
; clock in UTC (kernel/drivers/cmos.inc); the time shown is the zone's in /etc/TZ (lib/tz.inc: "CET-1CEST,M3.5.0,M10.5.0/3";
; UTC when there is no file); "date -s" takes the zone's time too and sets the clock to the UTC it is (tz_unlocal: in
; the hour the clocks go back it means the later of the two). lib/time.inc turns the seconds into a date.
; "date -s 'YYYY-MM-DD HH:MM:SS'" sets the clock (the stime system call) and then prints the new time, as GNU date
; -s does. The date and the time may come as two words or as one quoted word; date joins the words after -s with
; a space and skips quote characters. A date is checked by turning it into seconds and back: a date that
; does not exist (2026-02-30, 24:00:00) does not come back the same and is refused, with exit status 1. The years
; are 1970 (UNIX time's start) to 2099 (the clock keeps two digits of year and a century byte).
; "date +%s" prints the time as UNIX time, the seconds since 1970, from the gettimeofday system call.

YEAR_FIRST          equ 1970
YEAR_LAST           equ 2099
NAME_LEN            equ 3               ; "Mon", "Dec"
DATE_TEXT_MAX       equ 40
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC time, stime, gettimeofday, puts, putchar, put_newline, put_udec32, str_equal_nocase, \
                    str_parse_uint, math_div32, math_mul32, open, read, close
%include "lib/time.inc"                 ; first: its tm_t sizes the buffers below
%include "lib/tz.inc"                   ; the zone of /etc/TZ

        section .rodata
date_days           db "SunMonTueWedThuFriSat"
date_months         db "JanFebMarAprMayJunJulAugSepOctNovDec"
date_opt_set        db "-s", 0
date_opt_seconds    db "+%s", 0
date_usage          db "date: usage: date [+%s | -s 'YYYY-MM-DD HH:MM:SS']", 13, 10, 0
date_invalid        db "date: invalid date '", 0
date_invalid_end    db "'", 13, 10, 0
date_cannot         db "date: cannot set date", 13, 10, 0
; "YYYY-MM-DD HH:MM:SS": for each number, its offset in tm_t (the year is a word, the others bytes) and the
; character that must follow it (0: the end of the text).
date_format         db tm_t.year, '-', tm_t.month, '-', tm_t.day, ' '
                    db tm_t.hour, ':', tm_t.minute, ':', tm_t.second, 0

        section .bss
date_tm             resb tm_t_size
date_check          resb tm_t_size      ; date_tm turned into seconds and back
date_seconds        resd 1
date_timeval        resb timeval_t_size
date_text           resb DATE_TEXT_MAX + 1

        section .text

; main: print the time; or, with -s and a date, set the clock first.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when the arguments are wrong or the clock cannot be set
main:
        cmp cx, 1
        je .show
        push si
        mov si, [si + 2]                ; argv[1]: +%s?
        mov di, date_opt_seconds
        call str_equal_nocase
        pop si
        jc .set
        cmp cx, 2
        jne .usage
        mov bx, date_timeval
        xor cx, cx
        call gettimeofday
        mov ax, [date_timeval + timeval_t.tv_sec]
        mov dx, [date_timeval + timeval_t.tv_sec + 2]
        xor cx, cx
        call put_udec32
        call put_newline
        xor ax, ax
        ret
.set:   cmp cx, 3
        jb .usage
        push si
        mov si, [si + 2]                ; argv[1] must be -s
        mov di, date_opt_set
        call str_equal_nocase
        pop si
        jc .usage
        add si, 4                       ; argv[2] on: the date
        call date_join
        mov si, date_text
        call date_parse
        jc .invalid
        mov ax, [date_tm + tm_t.year]
        cmp ax, YEAR_FIRST
        jb .invalid
        cmp ax, YEAR_LAST
        ja .invalid
        mov bx, date_tm
        call time_from_civil            ; DX:AX = the seconds
        mov [date_seconds], ax
        mov [date_seconds + 2], dx
        mov bx, date_check
        call time_to_civil
        mov si, date_tm                 ; the same date back, or it was not a date
        mov di, date_check
        mov cx, tm_t.pad
        repe cmpsb
        jne .invalid
        call tz_load
        mov ax, [date_seconds]          ; the zone's time asked for, as UTC
        mov dx, [date_seconds + 2]
        call tz_unlocal
        mov [date_seconds], ax
        mov [date_seconds + 2], dx
        mov bx, date_seconds
        call stime
        jc .cannot
.show:  call tz_load
        xor bx, bx
        call time                       ; DX:AX = the seconds since 1970 (UTC)
        call date_print
        xor ax, ax
        ret
.usage: mov si, date_usage
        call puts
        mov ax, EXIT_FAILURE
        ret
.invalid:
        mov si, date_invalid
        call puts
        mov si, date_text
        call puts
        mov si, date_invalid_end
        call puts
        mov ax, EXIT_FAILURE
        ret
.cannot:
        mov si, date_cannot
        call puts
        mov ax, EXIT_FAILURE
        ret

; date_join: the words of a list, joined by spaces and without quote characters, into date_text.
;   in:  SI = the list (string addresses, ending with 0)
;   out: nothing
date_join:
        push ax
        push bx
        push cx
        push si
        push di
        mov di, date_text
        mov cx, DATE_TEXT_MAX           ; CX = the room left
.word:  mov bx, [si]
        test bx, bx
        jz .done
        cmp di, date_text
        je .chars                       ; a space before every word but the first
        jcxz .done
        mov byte [di], ' '
        inc di
        dec cx
.chars: mov al, [bx]
        inc bx
        test al, al
        jz .next
        cmp al, '"'
        je .chars
        cmp al, "'"
        je .chars
        jcxz .done
        mov [di], al
        inc di
        dec cx
        jmp .chars
.next:  add si, 2
        jmp .word
.done:  mov byte [di], 0
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; date_parse: read a date written "YYYY-MM-DD HH:MM:SS" into date_tm (its numbers are not checked here).
;   in:  SI = the text
;   out: CF clear; or CF set when the text is not in that form
date_parse:
        push ax
        push bx
        push si
        push di
        mov di, date_format
.number:
        call str_parse_uint             ; AX = the number, SI past it
        jc .done
        mov bl, [di]                    ; BX = its offset in tm_t
        xor bh, bh
        test bx, bx
        jnz .byte
        mov [date_tm + bx], ax          ; the year: a word
        jmp .after
.byte:  test ah, ah
        jnz .bad
        mov [date_tm + bx], al
.after: mov al, [di + 1]                ; the character that must follow
        cmp al, [si]
        jne .bad
        inc si
        add di, 2
        test al, al
        jnz .number
        clc
        jmp .done
.bad:   stc
.done:  pop di
        pop si
        pop bx
        pop ax
        ret

; date_print: a time as date prints it: "Mon Dec  7 10:15:00 UTC 2026" and a newline.
;   in:  DX:AX = the seconds since 1970-01-01 00:00:00 UTC
;   out: nothing
date_print:
        push ax
        push bx
        push cx
        push dx
        push si
        call tz_local                   ; DX:AX = the seconds of the local time
        mov bx, date_tm
        call time_to_civil
        call time_weekday               ; AL = 0 (Sunday) to 6
        mov si, date_days
        call date_put_name
        mov al, ' '
        call putchar
        mov al, [date_tm + tm_t.month]
        dec al
        mov si, date_months
        call date_put_name
        mov al, [date_tm + tm_t.day]    ; the day, right-aligned in two columns
        xor ah, ah
        xor dx, dx
        mov cx, 3
        call put_udec32
        mov al, ' '
        call putchar
        mov al, [date_tm + tm_t.hour]
        call date_put_two
        mov al, ':'
        call putchar
        mov al, [date_tm + tm_t.minute]
        call date_put_two
        mov al, ':'
        call putchar
        mov al, [date_tm + tm_t.second]
        call date_put_two
        mov al, ' '
        call putchar
        call tz_zone_name               ; SI = "UTC", "CET", "CEST"...
        call puts
        mov al, ' '
        call putchar
        mov ax, [date_tm + tm_t.year]
        xor dx, dx
        xor cx, cx
        call put_udec32
        call put_newline
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; date_put_name: one three-letter name from a list of them ("SunMon...").
;   in:  SI = the list, AL = the name's number (0 first)
;   out: nothing
date_put_name:
        push ax
        push cx
        push si
        mov cl, NAME_LEN
        mul cl
        add si, ax
        mov cx, NAME_LEN
.char:  lodsb
        call putchar
        loop .char
        pop si
        pop cx
        pop ax
        ret

; date_put_two: a number below 100 as two digits ("07").
;   in:  AL = the number
;   out: nothing
date_put_two:
        push ax
        aam                             ; AH = the tens, AL = the units
        add ax, '0' << 8 | '0'
        xchg al, ah
        call putchar
        mov al, ah
        call putchar
        pop ax
        ret

%include "user/libc/libc_shared.inc"
