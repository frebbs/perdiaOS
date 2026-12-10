; user/wm/modules.inc: the bar's modules: small pills on the right of the bar, each an icon and a value.
;
; Job: the right-hand side of the window manager's bar (user/wm/bar.inc), in the manner of Waybar's modules. A
; MODULE is one record of bar_mods: the routine that writes its text, how many characters that text always has, its
; icon (a glyph of the font: fonts/perdia8x16.txt, 80h on) and its colours. There are:
;       cpu       how busy the CPU was in the last second, " 37%": 100 % less the share of the timer's ticks the
;                 kernel counted as idle (/dev/procs' record of pid 0, which the server reads anyway for its
;                 windows: user/wm/term.inc), as /bin/btop works it out;
;       memory    the memory in use, " 448K": sysinfo's total less its free, conventional and extended together;
;       date      the day and the month, " 07 Dec";
;       clock     the time of day, " 10:15"; both from time(): the real-time clock, which keeps UTC, as the zone in /etc/TZ makes them (lib/tz.inc);
;       network   the interface up with the last part of its address, or off, and
;       volume    the sound card's master volume: user/wm/modules_dev.inc (they read devices, and are left out
;                 on a machine without the card);
;       (notice)  how many mistakes the configuration read last had, black on the warning colour: not a module a
;                 configuration can list, it shows by itself, left of the others, while there are mistakes (their
;                 text is on the console: user/wm/config.inc).
; "bar:modules = cpu, memory, date, clock" (lib/conf_wm.inc) says which are shown, from left to right; they are set
; against the bar's right end. A NEW MODULE is a record here, its text's routine, a name in lib/conf_wm.inc's
; conf_wm_module_names with the next CONF_WM_MOD_* number, and an icon in the font.
;
; CHEAP TO KEEP FRESH. A module's text has a fixed length, so its pill never changes size: bar_modules_refresh
; (once a second, from wm_idle) works each text out again and draws only those that differ from what the bar shows,
; opaque, over the old text: one module's few glyphs, never the bar. The pills and icons are drawn only when the
; whole bar is (bar_modules_paint).

BAR_MOD_NOTICE      equ CONF_WM_MODULES ; the notice's record: after the modules a configuration can name
BAR_MOD_TEXT_MAX    equ 15              ; characters a module's text may have (a format's 14 and the space before them)
BAR_MOD_TEXT_SHIFT  equ 4               ; (its room: 16 bytes)
BAR_SLOTS           equ CONF_WM_MODULES_MAX + 1     ; pills the bar may show: the listed modules and the notice
BAR_SLOT_NONE       equ 0xFFFF          ; bar_slot_x: no room for this one
BAR_NOTICE_MAX      equ 99              ; the most mistakes the notice counts
BAR_MEMORY_MAX      equ 9999            ; the most KB the memory module shows
BAR_GLYPH_CPU       equ 0x80            ; the icons (fonts/perdia8x16.txt)
BAR_GLYPH_MEMORY    equ 0x81
BAR_GLYPH_DATE      equ 0x82
BAR_GLYPH_CLOCK     equ 0x83
BAR_GLYPH_NOTICE    equ 0x84
BAR_GLYPH_NETWORK   equ 0x85
BAR_GLYPH_VOLUME    equ 0x86
BAR_PERCENT         equ 100
BAR_CPU_TICKS       equ HZ / 2          ; the fewest jiffies the CPU's use is measured over
BAR_MONTH_CHARS     equ 3

; One module.
struc bar_mod_t
    .text       resw 1                  ; its routine: writes .chars characters at DI (and may change AX-DX, SI)
    .chars      resb 1                  ; the characters its text always has
    .icon       resb 1                  ; its icon's glyph
    .pill       resb 1                  ; its pill's colour,
    .accent     resb 1                  ;   its icon's,
    .colour     resb 1                  ;   and its text's
    .pad        resb 1
endstruc

; BAR_MOD routine, characters, icon, pill colour, icon colour, text colour: one record of bar_mods.
%macro BAR_MOD 6
        dw %1
        db %2, %3, %4, %5, %6, 0
%endmacro

        section .data
; The modules, in CONF_WM_MOD_* order; then the notice. The characters of the date's and the clock's text are set
; from their formats (bar_formats_apply).
bar_mods:
        BAR_MOD bar_text_cpu, 4, BAR_GLYPH_CPU, WM_BAR_PILL, 13, 7
        BAR_MOD bar_text_memory, 5, BAR_GLYPH_MEMORY, WM_BAR_PILL, 12, 7
        BAR_MOD bar_text_date, 7, BAR_GLYPH_DATE, WM_BAR_PILL, 11, 7
        BAR_MOD bar_text_clock, 6, BAR_GLYPH_CLOCK, WM_BAR_PILL, 14, 7
        BAR_MOD bar_text_network, 4, BAR_GLYPH_NETWORK, WM_BAR_PILL, 10, 7
        BAR_MOD bar_text_volume, 4, BAR_GLYPH_VOLUME, WM_BAR_PILL, 9, 7
        BAR_MOD bar_text_notice, 2, BAR_GLYPH_NOTICE, 11, 0, 0

        section .rodata
bar_months          db "JanFebMarAprMayJunJulAugSepOctNovDec"
bar_days            db "SunMonTueWedThuFriSat"
; What each letter of a format gives (lib/conf_wm.inc says which there are and how long): its kind and the offset in
; bar_tm of the number it shows.
BAR_FMT_TWO         equ 0               ; two digits of a byte
BAR_FMT_PADDED      equ 1               ; the same with a space for a leading zero
BAR_FMT_YEAR2       equ 2               ; the year's last two digits
BAR_FMT_YEAR4       equ 3               ; the year
BAR_FMT_WEEKDAY     equ 4               ; the weekday's name
BAR_FMT_MONTH       equ 5               ; the month's name
BAR_FMT_PERCENT     equ 6               ; a "%"
BAR_FMT_HOUR12      equ 7               ; the hour on a 12-hour clock: 12, 01 to 11
BAR_FMT_AMPM        equ 8               ; "AM" before noon, "PM" after
BAR_FMT_SIZE        equ 3
bar_format_fields   db 'd', BAR_FMT_TWO, tm_t.day, 'e', BAR_FMT_PADDED, tm_t.day, 'H', BAR_FMT_TWO, tm_t.hour
                    db 'M', BAR_FMT_TWO, tm_t.minute, 'S', BAR_FMT_TWO, tm_t.second, 'm', BAR_FMT_TWO, tm_t.month
                    db 'I', BAR_FMT_HOUR12, 0, 'p', BAR_FMT_AMPM, 0
                    db 'y', BAR_FMT_YEAR2, 0, 'Y', BAR_FMT_YEAR4, 0, 'a', BAR_FMT_WEEKDAY, 0, 'b', BAR_FMT_MONTH, 0
                    db '%', BAR_FMT_PERCENT, 0, 0
; The modules a bar has when no configuration says: bar:modules = cpu, memory, date, clock.
bar_default_list    db CONF_WM_MOD_CPU, CONF_WM_MOD_MEMORY, CONF_WM_MOD_DATE, CONF_WM_MOD_CLOCK, CONF_TABLE_END
BAR_DEFAULT_LIST_SIZE equ $ - bar_default_list

        section .bss
bar_slot_count      resw 1              ; the pills shown,
bar_slot_mod        resb BAR_SLOTS      ;   each one's module (its number in bar_mods), from the left,
bar_slot_x          resw BAR_SLOTS      ;   where its pill starts (BAR_SLOT_NONE: no room for it),
bar_slot_shown      resb BAR_SLOTS << BAR_MOD_TEXT_SHIFT    ;   and its text as drawn
bar_text            resb BAR_MOD_TEXT_MAX + 1   ; a module's text being worked out
bar_bound           resw 1              ; bar_modules_layout: the furthest left a pill may start
bar_icon            resb 2              ; an icon as a string of one character
bar_tm              resb tm_t_size      ; the date and time (the zone's: lib/tz.inc) at the last look
bar_wday            resb 1              ; and the weekday, 0 (Sunday) to 6
bar_sysinfo         resb sysinfo_t_size
bar_cpu_at          resw 1              ; the jiffy of the /dev/procs reading the CPU's use was last taken from,
bar_cpu_idle        resw 1              ;   the idle ticks (their low word) it had,
bar_cpu_percent     resw 1              ;   and the use found
bar_cpu_known       resb 1              ; 1 once a first reading has been taken
bar_memory_kb       resw 1              ; the memory in use
wm_conf_errors      resw 1              ; mistakes in the configuration read last (user/wm/config.inc counts them)

        section .text

; bar_modules_defaults: the modules a bar shows when no configuration lists them.
;   in:  nothing
;   out: nothing
bar_modules_defaults:
        push cx
        push si
        push di
        mov si, bar_default_list
        mov di, conf_wm_module_list
        mov cx, BAR_DEFAULT_LIST_SIZE
        rep movsb
        mov si, conf_wm_default_date    ; and the formats of the date and the clock
        mov di, conf_wm_date_format
        mov cx, CONF_WM_FORMAT_SIZE - 1
        call str_copy
        mov si, conf_wm_default_clock
        mov di, conf_wm_clock_format
        call str_copy
        call bar_formats_apply
        pop di
        pop si
        pop cx
        ret

; bar_modules_layout: say which pills the bar shows and where: the notice when the configuration had mistakes, then
; the listed modules, set against the bar's right end with WM_BAR_GAP pixels between them; a pill that would reach
; into the workspaces is left out, and those left of it too. When what is left of the bar beside all nine workspaces
; is too little for a title (WM_BAR_TITLE_MIN characters), the bar is COMPACT: it shows the workspaces that hold a
; window and the one shown, and the modules are placed again with the room that frees. wm_bar_free_left and
; wm_bar_free_right are where the title may start and must end.
;   in:  nothing
;   out: nothing
bar_modules_layout:
        pusha
        xor di, di                      ; DI = the pills so far
        cmp word [wm_conf_errors], 0
        je .listed
        mov byte [bar_slot_mod], BAR_MOD_NOTICE
        inc di
.listed:
        mov si, conf_wm_module_list
.name:  lodsb
        cmp al, CONF_TABLE_END
        je .places
        cmp al, CONF_WM_MODULES
        jae .name                       ; (never: the list is checked when it is read)
        call bar_mod_there
        jc .name                        ; its device is not on this machine (user/wm/modules_dev.inc): left out
        mov [bar_slot_mod + di], al
        inc di
        cmp di, BAR_SLOTS
        jb .name
.places:
        mov [bar_slot_count], di
        mov byte [wm_bar_compact], 0
        mov word [bar_bound], WM_BAR_FREE_LEFT
.again: mov di, [bar_slot_count]
        mov dx, GFX_WIDTH - WM_BAR_EDGE ; DX = where the next pill to the left must end
.place: test di, di
        jz .done
        dec di
        mov al, [bar_slot_mod + di]
        call bar_mod_record             ; BX
        mov al, [bx + bar_mod_t.chars]
        xor ah, ah
        add ax, 2                       ; the icon's cell and the right end
        shl ax, DRAW_BYTE_SHIFT
        mov cx, dx
        sub cx, ax                      ; CX = its x
        mov si, di
        shl si, 1
        cmp cx, [bar_bound]
        jl .none
        cmp dx, [bar_bound]
        jl .none                        ; (one to the right had no room: none further left has)
        mov [bar_slot_x + si], cx
        mov dx, cx
        sub dx, WM_BAR_GAP
        jmp .place
.none:  mov word [bar_slot_x + si], BAR_SLOT_NONE
        mov dx, [bar_bound]
        dec dx
        jmp .place
.done:  cmp byte [wm_bar_compact], 0
        jne .final
        mov ax, dx
        sub ax, WM_BAR_FREE_LEFT
        cmp ax, WM_BAR_TITLE_ROOM
        jge .final                      ; room for a title beside all nine workspaces
        mov byte [wm_bar_compact], 1    ; else the used ones alone, and the modules may come further left
        mov word [bar_bound], WM_BAR_FREE_MIN
        jmp .again
.final: mov ax, WM_BAR_FREE_LEFT
        cmp byte [wm_bar_compact], 0
        je .left
        call bar_ws_mask                ; the title starts after the workspaces shown
        call bar_mask_count
        mov ax, WM_BAR_WS_WIDTH
        push dx
        mul cx
        pop dx
        add ax, WM_BAR_WS_X + WM_BAR_GAP
.left:  mov [wm_bar_free_left], ax
        cmp dx, ax
        jge .free
        mov dx, ax                      ; no room for a title either
.free:  mov [wm_bar_free_right], dx
        popa
        ret

; bar_mod_record: a module's record.
;   in:  AL = its number in bar_mods
;   out: BX = its bar_mod_t
bar_mod_record:
        push ax
        xor ah, ah
        shl ax, 3                       ; bar_mod_t_size is 8
        add ax, bar_mods
        mov bx, ax
        pop ax
        ret

; bar_modules_paint: lay the modules out and draw each one whole: its pill, its icon, its text as it is now.
;   in:  nothing
;   out: nothing
bar_modules_paint:
        pusha
        call bar_modules_layout
        call bar_sample
        xor di, di                      ; DI = each pill
.slot:  cmp di, [bar_slot_count]
        jae .done
        mov si, di
        shl si, 1
        mov cx, [bar_slot_x + si]       ; CX = its x
        cmp cx, BAR_SLOT_NONE
        je .next
        mov al, [bar_slot_mod + di]
        call bar_mod_record             ; BX
        push cx
        mov al, [bx + bar_mod_t.chars]
        xor ah, ah
        add ax, 2
        shl ax, DRAW_BYTE_SHIFT
        xchg ax, cx                     ; AX = its x, CX = its width
        mov dl, [bx + bar_mod_t.pill]
        call bar_pill
        pop cx
        mov al, [bx + bar_mod_t.icon]   ; the icon, in the left end's cell: its corners back to the wallpaper
        xor ah, ah
        mov [bar_icon], ax
        mov dl, [bx + bar_mod_t.pill]
        shl dl, ATTR_BG_SHIFT
        or dl, [bx + bar_mod_t.accent]
        push bx
        mov ax, cx
        mov bx, WM_BAR_TEXT_Y
        mov si, bar_icon
        call draw_text
        pop bx
        mov ax, cx
        call bar_cut_left
        mov si, di
        shl si, BAR_MOD_TEXT_SHIFT
        mov byte [bar_slot_shown + si], 0   ; no text drawn yet: the one worked out differs
        call bar_slot_text
.next:  inc di
        jmp .slot
.done:  popa
        ret

; bar_modules_refresh: take the modules' values again and draw each text that is no longer the one shown. Nothing
; while the bar is stale or covered (it will be drawn whole).
;   in:  nothing
;   out: nothing
bar_modules_refresh:
        cmp byte [wm_bar_valid], 0
        je .stale
        pusha
        mov bl, [wm_ws]
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .done
        call bar_sample
        xor di, di                      ; (the cursor is left alone: a text is drawn in the bar, far from it, and
.slot:  cmp di, [bar_slot_count]        ; taking it off each second would upset its blinking)
        jae .done
        mov si, di
        shl si, 1
        cmp word [bar_slot_x + si], BAR_SLOT_NONE
        je .next
        mov al, [bar_slot_mod + di]
        call bar_mod_record
        call bar_slot_text
.next:  inc di
        jmp .slot
.done:  popa
.stale: ret

; bar_slot_text: work out a pill's text and draw it when it is not the text shown there.
;   in:  DI = the pill's number, BX = its module's record
;   out: nothing
bar_slot_text:
        pusha
        push bx
        push di
        mov di, bar_text
        call [bx + bar_mod_t.text]
        pop di
        pop bx
        mov cl, [bx + bar_mod_t.chars]
        xor ch, ch
        mov si, bar_text
        add si, cx
        mov byte [si], 0
        mov si, di
        shl si, BAR_MOD_TEXT_SHIFT
        add si, bar_slot_shown          ; SI = the text shown
        push si
        push di
        mov di, bar_text
        push cx
        inc cx                          ; (the zeros too)
        repe cmpsb
        pop cx
        pop di
        pop si
        je .done                        ; as shown
        push di
        xchg si, di
        mov si, bar_text
        inc cx
        rep movsb                       ; remembered,
        pop di
        mov si, di
        shl si, 1
        mov ax, [bar_slot_x + si]
        add ax, WM_BAR_CAP              ; and drawn after the icon
        mov dl, [bx + bar_mod_t.pill]
        shl dl, ATTR_BG_SHIFT
        or dl, [bx + bar_mod_t.colour]
        mov bx, WM_BAR_TEXT_Y
        mov si, bar_text
        call draw_text
.done:  popa
        ret

; bar_sample: take the values the modules show: the date and time, the memory in use, and the CPU's use since the
; last time (from the /dev/procs records the server's loop read last: term_procs; wm_procs_at is when).
;   in:  nothing
;   out: nothing
bar_sample:
        pusha
        xor bx, bx
        call time                       ; DX:AX = the seconds since 1970 (UTC)
        call tz_local                   ; DX:AX = the seconds of the local time (/etc/TZ: lib/tz.inc)
        mov bx, bar_tm
        call time_to_civil
        call time_weekday
        mov [bar_wday], al
        mov bx, bar_sysinfo
        call sysinfo
        jc .cpu
        mov ax, [bar_sysinfo + sysinfo_t.totalram]      ; (in KB: mem_unit is 1024)
        add ax, [bar_sysinfo + sysinfo_t.totalhigh]
        sub ax, [bar_sysinfo + sysinfo_t.freeram]
        sub ax, [bar_sysinfo + sysinfo_t.freehigh]
        mov [bar_memory_kb], ax
.cpu:   mov si, term_procs
        mov di, si
        add di, [term_procs_used]
.find:  cmp si, di
        jae .done                       ; no reading yet
        cmp word [si + procinfo_t.pid], PROC_IDLE_PID
        je .idle
        add si, procinfo_t_size
        jmp .find
.idle:  mov bx, [si + procinfo_t.ticks] ; BX = the idle ticks (the low word: a difference is all that is used)
        mov cx, [wm_procs_at]
        cmp byte [bar_cpu_known], 0
        jne .since
        mov byte [bar_cpu_known], 1     ; the first reading: nothing to compare it with yet
        mov [bar_cpu_at], cx
        mov [bar_cpu_idle], bx
        jmp .done
.since: mov ax, cx
        sub ax, [bar_cpu_at]            ; AX = the jiffies since the reading used last
        cmp ax, BAR_CPU_TICKS
        jb .done                        ; too few to say anything: the last value stays
        mov [bar_cpu_at], cx
        mov cx, bx
        sub cx, [bar_cpu_idle]          ; CX = those of them the CPU rested
        mov [bar_cpu_idle], bx
        cmp cx, ax
        jbe .busy
        mov cx, ax
.busy:  mov bx, ax
        sub ax, cx                      ; AX = the busy ones
        mov cx, BAR_PERCENT
        mul cx
        div bx
        mov [bar_cpu_percent], ax
.done:  popa
        ret

; bar_text_cpu: the cpu module's text: the CPU's use, " 37%".
;   in:  DI = where (4 characters)
;   out: nothing; AX, CX, DI changed
bar_text_cpu:
        mov ax, [bar_cpu_percent]
        mov cx, 3
        call bar_put_number
        mov byte [di], '%'
        ret

; bar_text_memory: the memory module's text: the memory in use, " 448K".
;   in:  DI = where (5 characters)
;   out: nothing; AX, CX, DI changed
bar_text_memory:
        mov ax, [bar_memory_kb]
        cmp ax, BAR_MEMORY_MAX
        jbe .fits
        mov ax, BAR_MEMORY_MAX
.fits:  mov cx, 4
        call bar_put_number
        mov byte [di], 'K'
        ret

; bar_text_date: the date module's text: the date as its format says ("bar:date_format", "%d %b": "07 Dec").
;   in:  DI = where (a space first, as the numbers set to the right have, and the format's characters)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bar_text_date:
        mov si, conf_wm_date_format
        jmp bar_text_format

; bar_text_clock: the clock module's text: the time of day as its format says ("bar:clock_format", "%H:%M": "10:15").
;   in:  DI = where (a space first)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bar_text_clock:
        mov si, conf_wm_clock_format
; bar_text_format: a format written out for the date and time at the last look (bar_tm): its letters after a "%" as
; bar_format_fields says, every other character as it is.
;   in:  SI = the format, DI = where
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bar_text_format:
        mov byte [di], ' '
        inc di
.char:  lodsb
        test al, al
        jz .done
        cmp al, '%'
        je .field
.put:   mov [di], al
        inc di
        jmp .char
.field: lodsb
        mov bx, bar_format_fields
.find:  cmp byte [bx], 0
        je .char                        ; (never: the format was checked when it was read)
        cmp [bx], al
        je .got
        add bx, BAR_FMT_SIZE
        jmp .find
.got:   mov al, [bx + 1]                ; the kind
        mov bl, [bx + 2]                ; the number's place in bar_tm
        xor bh, bh
        cmp al, BAR_FMT_TWO
        je .two
        cmp al, BAR_FMT_PADDED
        je .padded
        cmp al, BAR_FMT_YEAR2
        je .year2
        cmp al, BAR_FMT_YEAR4
        je .year4
        cmp al, BAR_FMT_WEEKDAY
        je .weekday
        cmp al, BAR_FMT_MONTH
        je .month
        cmp al, BAR_FMT_HOUR12
        je .hour12
        cmp al, BAR_FMT_AMPM
        je .ampm
        mov al, '%'
        jmp .put
.two:   mov al, [bar_tm + bx]
        call bar_put_two
        jmp .char
.hour12:
        mov al, [bar_tm + tm_t.hour]
        xor ah, ah
        mov cl, 12
        div cl                          ; AH = the hour on a 12-hour clock, 0 for noon and midnight
        mov al, ah
        test al, al
        jnz .h12
        mov al, 12
.h12:   call bar_put_two
        jmp .char
.ampm:  cmp byte [bar_tm + tm_t.hour], 12
        mov al, 'A'
        jb .m
        mov al, 'P'
.m:     mov [di], al
        mov byte [di + 1], 'M'
        add di, 2
        jmp .char
.padded:
        mov al, [bar_tm + bx]
        call bar_put_two
        cmp byte [di - 2], '0'
        jne .char
        mov byte [di - 2], ' '
        jmp .char
.year2: mov ax, [bar_tm + tm_t.year]
        xor dx, dx
        mov cx, 100
        div cx
        mov al, dl
        call bar_put_two
        jmp .char
.year4: mov ax, [bar_tm + tm_t.year]
        mov cx, 4
        call bar_put_number
        jmp .char
.weekday:
        mov al, [bar_wday]
        mov bx, bar_days
        jmp .name
.month: mov al, [bar_tm + tm_t.month]
        dec al
        mov bx, bar_months
.name:  mov ah, BAR_MONTH_CHARS         ; (a name is three characters, either list)
        mul ah
        add bx, ax
        mov cx, BAR_MONTH_CHARS
.copy:  mov al, [bx]
        mov [di], al
        inc bx
        inc di
        loop .copy
        jmp .char
.done:  ret

; bar_formats_apply: the bar's date and clock modules take the width of their formats' texts.
;   in:  conf_wm_date_format, conf_wm_clock_format (checked when they were read)
;   out: nothing
bar_formats_apply:
        push ax
        push si
        mov si, conf_wm_date_format
        call conf_wm_format_len         ; AL = the characters
        inc al                          ; (the space before them)
        mov [bar_mods + CONF_WM_MOD_DATE * bar_mod_t_size + bar_mod_t.chars], al
        mov si, conf_wm_clock_format
        call conf_wm_format_len
        inc al
        mov [bar_mods + CONF_WM_MOD_CLOCK * bar_mod_t_size + bar_mod_t.chars], al
        pop si
        pop ax
        ret

; bar_text_notice: the notice's text: how many mistakes the configuration had, " 3".
;   in:  DI = where (2 characters)
;   out: nothing; AX, CX, DI changed
bar_text_notice:
        mov ax, [wm_conf_errors]
        cmp ax, BAR_NOTICE_MAX
        jbe .fits
        mov ax, BAR_NOTICE_MAX
.fits:  mov cx, 2
        jmp bar_put_number

; bar_put_two: a number under 100 as two digits.
;   in:  AL = the number, DI = where
;   out: DI = after them; AX changed
bar_put_two:
        aam                             ; AH = AL / 10, AL = AL mod 10
        add ax, '00'
        xchg al, ah
        mov [di], ax
        add di, 2
        ret

; bar_put_number: a number in decimal, set to the right of a field of spaces (a number too long for the field loses
; its first digits).
;   in:  AX = the number, CX = the field's characters (1 or more), DI = where
;   out: DI = after the field; AX, CX changed
bar_put_number:
        push bx
        push dx
        add di, cx
        push di
        mov bx, 10
.digit: dec di
        xor dx, dx
        div bx
        add dl, '0'
        mov [di], dl
        dec cx
        jz .done
        test ax, ax
        jnz .digit
.pad:   dec di
        mov byte [di], ' '
        loop .pad
.done:  pop di
        pop dx
        pop bx
        ret
