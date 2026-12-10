; user/bin/settings.asm: /bin/settings, "Settings": what this machine is, and the window manager's look, set with widgets.
;
; Job: the system's panel (docs/PROGRAMS.md, "settings"), written with the widget library (docs/APPLICATIONS.md,
; "Writing a libui program"). Its upper part is ABOUT: the system and its version, the CPU as the kernel found it,
; the memory used (a line and a meter), the time since boot and the number of processes, all from uname and
; sysinfo as /bin/fetch reads them, and read again every second while "Live figures" is on; only a line whose text
; changed is drawn again. Its lower part is the WINDOW MANAGER's look: gaps between the windows, rounded corners,
; animations (toggles) and the focused window's border colour (a list).
;
; Nothing here pretends: a setting does something or is not shown. "Live figures" starts and stops this window's
; own timer. The panel opens showing what the configuration file in use says (decided 2026-12-10): /tmp/wm.conf when
; an earlier Apply wrote it, else /etc/wm.conf, read for its five settings (gaps_in, gaps_out, col.active_border,
; rounding, animations' enabled; a name may stand alone or after "section:"). It cannot ask the window server what is
; set (the server's one request is "read this file"), so a server started with another file is not what is shown.
; APPLY writes the choices as a configuration file in the window manager's syntax (docs/CONFIG.md), /tmp/wm.conf
; (/tmp is the one place files can be written: the floppy is read-only), and asks the window server to read it, as the
; shell's "wm /tmp/wm.conf" does (ioctl VT_WMCONFIG on the terminal): the windows are laid out and drawn again with
; the new gaps, corners and colour at once. The file is a COPY of the one shown, its five settings' lines replaced
; (and any the file lacks added at the end): the binds, the rules, the wallpaper, the bar and the theme are kept. (A
; file that only said "source = /etc/wm.conf" would not do: the window server reads a sourced file last, so its
; settings win over the panel's.) A file of more than the server reads (6144 bytes) is not copied: the file
; written then holds the five settings alone, as the defaults have the rest. The line at the foot says what happened:
; the file written and read, or what failed.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, uname, sysinfo, math_div32, complain
%include "user/libgfx/exports.inc"
%include "user/libwin/exports.inc"
%include "user/libui/exports.inc"
        IMPORT_FROM LIBUI_NAME, ui_open, ui_close, ui_next_event, ui_redraw, ui_timer, ui_number

SET_LINE            equ 40              ; a line of text and its zero
SET_TICKS           equ 100             ; jiffies between two readings: a second
SET_SIXTY           equ 60
SET_ACCENTS         equ 6               ; the colours offered
SET_ACCENT_NAME     equ 8               ; a colour's name and its zero, in the list
SET_ACCENT_VALUE    equ 12              ; "rgb(22d3ee)" and its zero
SET_BASE_SIZE       equ 6144            ; the most of a configuration file the window server reads: the copy's base
SET_CONF_SIZE       equ SET_BASE_SIZE + 256 ; the configuration file written: the copy, and room for lines it lacks
SET_KEYS            equ 5               ; the settings the panel owns
SET_TTY             equ 0               ; the terminal the request to the window server goes through: standard input

        section .rodata
set_title           db "Settings", 0
set_class           db "settings", 0
set_device          db "/dev/win", 0
set_name            db "settings", 0
txt_about           db "About this machine", 0
txt_system          db "System    ", 0
txt_cpu             db "CPU       ", 0
txt_memory          db "Memory    ", 0
txt_uptime          db "Uptime    ", 0
txt_cpu_8086        db "Intel 8086", 0
txt_cpu_286         db "Intel 80286", 0
txt_cpu_386         db "Intel 80386+ (as a 286)", 0
txt_of              db " of ", 0
txt_kb_used         db " KB used", 0
txt_processes       db " processes", 0
txt_live            db "Live figures", 0
txt_wm              db "Window manager", 0
txt_gaps            db "Gaps between windows", 0
txt_round           db "Rounded corners", 0
txt_anim            db "Animations", 0
txt_accent          db "Focused window's border", 0
txt_apply           db "Apply", 0
txt_applied         db "Applied: /tmp/wm.conf", 0
txt_no_file         db "Cannot write /tmp/wm.conf", 0
txt_no_server       db "The window server did not take it", 0
set_conf_path       db "/tmp/wm.conf", 0
; The colours offered: their names in the list (SET_ACCENT_NAME bytes each), and their values in the file.
set_accent_names    db "Cyan", 0, 0, 0, 0, "Violet", 0, 0, "Pink", 0, 0, 0, 0
                    db "Lime", 0, 0, 0, 0, "Amber", 0, 0, 0, "Rose", 0, 0, 0, 0
set_accent_values   db "rgb(22d3ee)", 0, "rgb(a78bfa)", 0, "rgb(e879f9)", 0
                    db "rgb(a3e635)", 0, "rgb(fbbf24)", 0, "rgb(fb7185)", 0
; The file's lines: each setting's name, and its value when its toggle is off and on.
conf_head           db "# /tmp/wm.conf: written by /bin/settings (Apply)", 10, 0
set_etc_path        db "/etc/wm.conf", 0
; The five settings: each one's name as the file has it, and its full name for a line the file lacks (index 0-4).
key_gaps_in         db "gaps_in", 0
key_gaps_out        db "gaps_out", 0
key_border          db "col.active_border", 0
key_rounding        db "rounding", 0
key_enabled         db "enabled", 0
full_gaps_in        db "general:gaps_in", 0
full_gaps_out       db "general:gaps_out", 0
full_border         db "general:col.active_border", 0
full_rounding       db "decoration:rounding", 0
full_enabled        db "animations:enabled", 0
set_keys            dw key_gaps_in, key_gaps_out, key_border, key_rounding, key_enabled
set_fulls           dw full_gaps_in, full_gaps_out, full_border, full_rounding, full_enabled
conf_equals         db " = ", 0
conf_0              db "0", 0
conf_3              db "3", 0
conf_4              db "4", 0
conf_8              db "8", 0
conf_true           db "true", 0
conf_false          db "false", 0

        section .data
set_widgets:        UI_VBOX 8, 4
                    UI_LABEL txt_about, UI_BRIGHT
                    UI_LABEL line_system, UI_TEXT
                    UI_LABEL line_cpu, UI_TEXT
label_memory:       UI_LABEL line_memory, UI_TEXT
meter_memory:       UI_METER 0, 1, 0
label_uptime:       UI_LABEL line_uptime, UI_TEXT
toggle_live:        UI_TOGGLE txt_live, 1, set_live
                    UI_RULE
                    UI_LABEL txt_wm, UI_BRIGHT
toggle_gaps:        UI_TOGGLE txt_gaps, 1, 0
toggle_round:       UI_TOGGLE txt_round, 1, 0
toggle_anim:        UI_TOGGLE txt_anim, 1, 0
                    UI_LABEL txt_accent, UI_TEXT
list_accent:        UI_LIST set_accent_names, SET_ACCENT_NAME, SET_ACCENTS, 0, 6
                    UI_HBOX 0, 8, 0, 3
button_apply:       UI_BUTTON txt_apply, set_apply, 12
label_status:       UI_LABEL line_status, UI_GOOD
                    UI_END
                    UI_END

        section .bss
ui                  resb ui_t_size
set_uts             resb utsname_t_size
set_info            resb sysinfo_t_size
line_system         resb SET_LINE
line_cpu            resb SET_LINE
line_memory         resb SET_LINE
line_uptime         resb SET_LINE
line_status         resb SET_LINE
line_new            resb SET_LINE       ; a line as it would be now, to compare with the one shown
set_conf            resb SET_CONF_SIZE
set_base            resb SET_BASE_SIZE + 1  ; the configuration file in use, as it was read
set_base_len        resw 1                  ; its bytes (0: none was read, or it was too long to copy)
set_found           resb 1                  ; the keys the copy has met, a bit each
set_mode            resb 1                  ; set_process: 0 read the values, 1 build the copy

        section .text

; main: fill the lines, open the window, and serve it until Esc, q or the window's close.
;   in:  nothing used
;   out: AX = 0, or 1 when the window cannot be opened
main:
        mov bx, set_uts
        call uname
        mov di, line_system             ; "System    perdiaOS 0.36.1"
        mov si, txt_system
        call set_add
        mov si, set_uts + utsname_t.sysname
        call set_add
        mov byte [di], ' '
        inc di
        mov si, set_uts + utsname_t.release
        call set_add
        mov di, line_cpu                ; "CPU       Intel 80286": uname's machine is "i8086", "i286" or "i386"
        mov si, txt_cpu
        call set_add
        mov al, [set_uts + utsname_t.machine + 1]
        mov si, txt_cpu_8086
        cmp al, '8'
        je .cpu
        mov si, txt_cpu_286
        cmp al, '2'
        je .cpu
        mov si, txt_cpu_386
.cpu:   call set_add
        call set_refresh
        call set_read_conf              ; the toggles and the list as the file in use has them
        mov bx, ui
        mov word [bx + ui_t.handler], set_event
        mov si, set_title
        mov di, set_class
        mov dx, set_widgets
        call ui_open
        jnc .opened
        mov si, set_device
        mov di, set_name
        call complain
        mov ax, 1
        ret
.opened:
        mov cx, SET_TICKS
        call ui_timer
        call ui_run
        mov bx, ui
        call ui_close
        xor ax, ax
        ret

; set_event: the handler of the events of no widget: the timer reads the figures again; Esc or q end the program.
;   in:  AL = the event, CL = a key's character
;   out: CF set to end the loop
set_event:
        cmp al, UI_EV_TICK
        jne .not_tick
        call set_refresh
        clc
        ret
.not_tick:
        cmp al, UI_EV_KEY
        jne .go_on
        cmp cl, UI_KEY_ESC
        je .leave
        cmp cl, 'q'
        je .leave
.go_on: clc
        ret
.leave: stc
        ret

; set_live: the "Live figures" toggle's handler: the window's timer runs while it is on.
;   in:  BX = the ui_t, SI = the toggle
;   out: CF clear
set_live:
        mov cx, SET_TICKS
        cmp word [si + ui_widget_t.value], 0
        jne .timer
        xor cx, cx
.timer: call ui_timer
        clc
        ret

; set_add: add a text to a line being built.
;   in:  SI = the text, DI = where it goes
;   out: DI = the line's end (its zero)
set_add:
        push ax
.next:  mov al, [si]
        mov [di], al
        test al, al
        jz .done
        inc si
        inc di
        jmp .next
.done:  pop ax
        ret

; set_add_number: add a number to a line being built.
;   in:  AX = the number, DI = where it goes
;   out: DI = the line's end
set_add_number:
        push dx
        xor dx, dx
        call ui_number
        pop dx
        ret

; set_add_two: add a number as two digits ("07"), for minutes and seconds.
;   in:  AX = the number (0-59), DI = where it goes
;   out: DI = the line's end
set_add_two:
        cmp ax, 10
        jae set_add_number
        mov byte [di], '0'
        inc di
        jmp set_add_number

; set_refresh: read the figures that change (sysinfo) and show them: the memory line and its meter, the uptime
; line with the processes; a line whose text is as it was is not drawn again.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
set_refresh:
        mov bx, set_info
        call sysinfo
        mov di, line_new                ; "Memory    447 of 1663 KB used": below 1 MB and above it together
        mov si, txt_memory
        call set_add
        mov ax, [set_info + sysinfo_t.totalram]
        add ax, [set_info + sysinfo_t.totalhigh]
        mov dx, ax                      ; DX = all the memory, in KB (under 64 MB: a word)
        sub ax, [set_info + sysinfo_t.freeram]
        sub ax, [set_info + sysinfo_t.freehigh]
        call set_add_number             ; AX = the memory used
        mov si, txt_of
        call set_add
        xchg ax, dx
        call set_add_number
        mov si, txt_kb_used
        call set_add
        mov si, label_memory
        call set_show
        cmp dx, [meter_memory + ui_widget_t.value]
        je .uptime
        mov [meter_memory + ui_widget_t.value], dx
        mov [meter_memory + ui_widget_t.max], ax
        mov bx, ui
        mov si, meter_memory
        call ui_redraw
.uptime:
        mov di, line_new                ; "Uptime    0:01:23, 5 processes"
        mov si, txt_uptime
        call set_add
        mov ax, [set_info + sysinfo_t.uptime]
        mov dx, [set_info + sysinfo_t.uptime + 2]
        mov bx, SET_SIXTY
        call math_div32                 ; DX:AX = minutes, CX = seconds
        push cx
        call math_div32                 ; AX = hours, CX = minutes
        call set_add_number
        mov byte [di], ':'
        inc di
        mov ax, cx
        call set_add_two
        mov byte [di], ':'
        inc di
        pop ax
        call set_add_two
        mov word [di], ", "
        add di, 2
        mov ax, [set_info + sysinfo_t.procs]
        call set_add_number
        mov si, txt_processes
        call set_add
        mov si, label_uptime
                                        ; (and on into set_show)
; set_show: show a line just built in a label, unless it says what the label says already.
;   in:  SI = the label (its .text a buffer of SET_LINE bytes); line_new = the line
;   out: nothing
set_show:
        push ax
        push bx
        push si
        push di
        mov bx, si
        mov di, [bx + ui_widget_t.text]
        mov si, line_new
.same:  mov al, [si]
        cmp al, [di]
        jne .differs
        inc si
        inc di
        test al, al
        jnz .same
        jmp .done
.differs:
        call set_add                    ; (the rest of the line, from where they differ)
        mov si, bx
        mov bx, ui
        call ui_redraw
.done:  pop di
        pop si
        pop bx
        pop ax
        ret

; set_conf_line: add a setting's line to the configuration file being built: "name = value" and a new line.
;   in:  SI = the name with " = ", BX = the value, DI = where it goes
;   out: DI = the text's end
set_conf_line:
        call set_add
        mov si, bx
        call set_add
        mov byte [di], 10
        inc di
        ret

; set_read_conf: the configuration file in use (/tmp/wm.conf when an Apply wrote it, else /etc/wm.conf) read into
; set_base, and the panel's toggles and list set from its five settings. Nothing is changed when no file is read.
;   in:  nothing
;   out: set_base, set_base_len; AX, BX, CX, DX, SI, DI changed
set_read_conf:
        mov word [set_base_len], 0
        mov bx, set_conf_path
        call set_load
        jnc .read
        mov bx, set_etc_path
        call set_load
        jc .done
.read:  xor al, al                      ; mode 0: read the values
        call set_process
.done:  ret

; set_load: read a file into set_base, when it fits.
;   in:  BX = the path
;   out: CF clear and set_base_len = its bytes, the text ended by a zero; or CF set (no file, or too long)
set_load:
        mov cx, O_RDONLY
        call open
        jc .out
        mov bx, ax
        mov cx, set_base
        mov dx, SET_BASE_SIZE
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .out
        cmp ax, SET_BASE_SIZE
        jae .long                       ; (a file the server would not read whole either)
        mov bx, set_base
        add bx, ax
        mov byte [bx], 0
        mov [set_base_len], ax
        clc
        ret
.long:  stc
.out:   ret

; set_process: go through the lines of set_base. Mode 0 (AL = 0) reads the five settings' values into the widgets;
; mode 1 builds the copy in set_conf: every line as it is, but a line of one of the five settings is written again
; from the widgets (its indentation kept, its comment dropped), and the settings the file does not have are added
; at the end.
;   in:  AL = the mode; set_base (a zero-ended text, or none: set_base_len 0)
;   out: mode 1: DI = the end of the copy in set_conf; AX, BX, CX, DX, SI changed
set_process:
        mov [set_mode], al
        mov byte [set_found], 0
        mov di, set_conf
        cmp al, 0
        je .start
        mov si, conf_head
        call set_add                    ; (the copy starts with its heading)
.start: mov si, set_base
        cmp word [set_base_len], 0
        je .missing
.line:  cmp byte [si], 0
        je .missing
        mov bx, si                      ; BX = the line's start
.blank: cmp byte [si], ' '
        je .skip
        cmp byte [si], 9
        jne .key
.skip:  inc si
        jmp .blank
.key:   call set_key_at                 ; CF clear: AL = the setting's number, SI = its value
        jc .rest
        cmp byte [set_mode], 0
        je .value
        call set_replace                ; the line again, from the widgets (BX = the line's start)
        jmp .next
.value: call set_take
.next:  call set_eol                    ; SI = past the line
        jmp .line
.rest:  call set_eol                    ; an ordinary line: past it, and in the copy as it is
        cmp byte [set_mode], 0
        je .line
.copy:  cmp bx, si
        jae .line
        mov al, [bx]
        mov [di], al
        inc di
        inc bx
        jmp .copy
.missing:
        cmp byte [set_mode], 0
        je .out
        xor al, al                      ; the settings the file lacks, in the long form
.add:   mov cl, al
        mov dl, 1
        shl dl, cl
        test [set_found], dl
        jnz .have
        push ax
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov si, [set_fulls + bx]
        call set_add
        pop ax
        call set_value_line
.have:  inc al
        cmp al, SET_KEYS
        jb .add
.out:   ret

; set_eol: move past the end of a line (and its line feed).
;   in:  SI = anywhere in the line
;   out: SI = the next line's start, or the text's zero
set_eol:
.next:  cmp byte [si], 0
        je .done
        cmp byte [si], 10
        je .lf
        inc si
        jmp .next
.lf:    inc si
.done:  ret

; set_key_at: is the line at SI (past its blanks) one of the five settings: a name, or "section:name", then "="?
;   in:  SI = the line, past its blanks
;   out: CF clear, AL = the setting's number (0-4), SI = its value (past the "=" and blanks); or CF set (SI anywhere
;        in the line)
set_key_at:
        push bx
        push cx
        push dx
        push di
        mov dx, si                      ; DX = where the line's word starts (after a "section:")
        mov bx, si
.word:  mov al, [bx]
        cmp al, ':'
        jne .not_colon
        lea dx, [bx + 1]
        jmp .step
.not_colon:
        cmp al, '='
        je .end
        cmp al, ' '
        je .end
        cmp al, 9
        je .end
        test al, al
        jz .no
        cmp al, 10
        je .no
.step:  inc bx
        jmp .word
.end:   mov cx, bx                      ; CX = the word's end
        xor al, al                      ; try each name
.try:   push ax
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov di, [set_keys + bx]
        mov si, dx
.cmp:   mov al, [di]
        test al, al
        jz .name_ends
        cmp al, [si]
        jne .next
        inc si
        inc di
        jmp .cmp
.name_ends:
        cmp si, cx
        jne .next                       ; (a longer word: "gaps_in_x")
        pop ax
.eq:    cmp byte [si], ' '              ; blanks, then "="
        je .blank
        cmp byte [si], 9
        jne .equals
.blank: inc si
        jmp .eq
.equals:
        cmp byte [si], '='
        jne .no
        inc si
.value: cmp byte [si], ' '
        je .vblank
        cmp byte [si], 9
        jne .found
.vblank:
        inc si
        jmp .value
.found: clc
        jmp .out
.next:  pop ax
        inc al
        cmp al, SET_KEYS
        jae .no
        jmp .try
.no:    stc
.out:   pop di
        pop dx
        pop cx
        pop bx
        ret

; set_take: a setting's value in the file, into its widget.
;   in:  AL = the setting's number, SI = its value
;   out: nothing; AX, BX changed
set_take:
        push cx
        push dx
        push si
        cmp al, 2
        je .colour
        call set_truth                  ; DX = 1 or 0 (AL kept)
        cmp al, 0
        je .gaps
        cmp al, 1
        je .gaps
        cmp al, 3
        je .round
        mov [toggle_anim + ui_widget_t.value], dx
        jmp .done
.gaps:  mov [toggle_gaps + ui_widget_t.value], dx
        jmp .done
.round: mov [toggle_round + ui_widget_t.value], dx
        jmp .done
.colour:
        xor cx, cx                      ; the colour offered that the file's "rgb(rrggbb)" names
.offer: mov ax, cx
        mov bl, SET_ACCENT_VALUE
        mul bl
        mov bx, ax
        add bx, set_accent_values
        mov dx, si
.same:  mov al, [bx]
        test al, al
        jz .chosen
        cmp al, [si]
        jne .next_offer
        inc si
        inc bx
        jmp .same
.next_offer:
        mov si, dx
        inc cx
        cmp cx, SET_ACCENTS
        jb .offer
        jmp .done                       ; (none: the list is as it was)
.chosen:
        mov [list_accent + ui_widget_t.value], cx
.done:  pop si
        pop dx
        pop cx
        ret

; set_truth: is a setting's value "on": not 0, false, no or off?
;   in:  SI = the value
;   out: DX = 1 or 0; CL changed
set_truth:
        mov dx, 1
        mov cl, [si]
        cmp cl, '0'
        je .off
        cmp cl, 'f'
        je .off
        cmp cl, 'n'
        je .off
        cmp cl, 'F'
        je .off
        cmp cl, 'N'
        je .off
        cmp cl, 'o'
        jne .on
        cmp byte [si + 1], 'f'
        jne .on
.off:   xor dx, dx
.on:    ret

; set_replace: a line of one of the five settings, written to the copy again from the widgets: the line's blanks as
; they were, then "name = value" and a line feed.
;   in:  AL = the setting's number, BX = the line's start, DI = the copy's end
;   out: DI = the copy's end; the setting marked found
set_replace:
        push ax
        push si
.blanks:
        mov dl, [bx]
        cmp dl, ' '
        je .put
        cmp dl, 9
        jne .name
.put:   mov [di], dl
        inc di
        inc bx
        jmp .blanks
.name:  mov cl, al
        mov dl, 1
        shl dl, cl
        or [set_found], dl
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov si, [set_keys + bx]         ; the name as the line had it (without a "section:")
        call set_add
        pop si
        pop ax
        jmp set_value_line

; set_value_line: " = value" and a line feed for a setting, from the widgets.
;   in:  AL = the setting's number, DI = the copy's end
;   out: DI = the copy's end; AX kept
set_value_line:
        push ax
        push dx
        push si
        mov si, conf_equals
        call set_add
        cmp al, 2
        je .colour
        mov dx, [toggle_gaps + ui_widget_t.value]
        mov si, conf_4
        cmp al, 0
        je .number
        mov si, conf_8
        cmp al, 1
        je .number
        mov dx, [toggle_round + ui_widget_t.value]
        mov si, conf_3
        cmp al, 3
        je .number
        mov dx, [toggle_anim + ui_widget_t.value]
        mov si, conf_true
        test dx, dx
        jnz .text
        mov si, conf_false
        jmp .text
.number:
        test dx, dx
        jnz .text
        mov si, conf_0
        jmp .text
.colour:
        mov ax, [list_accent + ui_widget_t.value]
        mov dl, SET_ACCENT_VALUE
        mul dl
        mov si, ax
        add si, set_accent_values
.text:  call set_add
        mov byte [di], 10
        inc di
        pop si
        pop dx
        pop ax
        ret

; set_apply: the Apply button's handler: write the choices to /tmp/wm.conf (a copy of the file in use with its
; five settings from the widgets) and have the window server read it; the status line says what happened.
;   in:  nothing used
;   out: CF clear
set_apply:
        mov al, 1                       ; mode 1: the copy
        call set_process
        sub di, set_conf                ; DI = the file's bytes
        mov si, txt_no_file
        mov bx, set_conf_path
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .failed
        mov bx, ax
        mov cx, set_conf
        mov dx, di
        call write
        pushf
        push ax
        call close
        pop ax
        popf
        jc .failed
        cmp ax, di
        jne .failed
        mov si, txt_no_server
        mov bx, SET_TTY
        mov cx, VT_WMCONFIG
        mov dx, set_conf_path
        call ioctl
        jc .failed
        mov si, txt_applied
        mov al, UI_GOOD
        jmp .status
.failed:
        mov al, UI_ERROR
.status:
        mov [label_status + ui_widget_t.colour], al
        mov di, line_status
        call set_add
        mov bx, ui
        mov si, label_status
        call ui_redraw
        clc
        ret

%include "user/libui/run.inc"
%include "user/libc/libc_shared.inc"
