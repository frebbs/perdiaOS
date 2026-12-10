; user/bin/fetch.asm: /apps/bin/fetch, the system at a glance: a logo in colour and what this machine is and runs.
;
; Job: as neofetch does on Linux, print perdiaOS's logo on the left and, beside it, a line for each thing a person
; asks about a machine they sit down at: who and where (user@host), the system and its version, the kernel, the CPU,
; the memory used and in all, how long it has run, the shell, the window manager, the display, the processes running
; and the shared libraries installed; under them, the sixteen colours of the palette. Everything comes from the
; kernel through ordinary system calls, nothing is read from the hardware:
;   - uname (Linux's struct utsname): the system's name, the node's (the host), the release (the version), the
;     kernel's build ("#1") and the CPU, as the kernel found it before it entered protected mode: i8086, i286 or
;     i386 (kernel/syscall/sys_info.inc, machine_cpu_type). A 386 or later runs perdiaOS as a 286 does;
;   - sysinfo (Linux's struct sysinfo): the seconds since boot, the memory below 1 MB ("ram") and above it ("high")
;     with what is free of each, in KB, whether there is a floating-point unit, and the number of processes, which is the number of records /dev/procs gives
;     (both are the kernel's proc_count);
;   - the directory /lib, read with getdents: its files ending in ".so" are the shared libraries (docs/LIBRARIES.md).
; Colours are ANSI escape sequences (kernel/ansi.inc): ESC [ 1 ; 36 m is bright cyan, ESC [ 0 m the terminal's
; normal grey. The logo is drawn in codepage 437's block characters (DBh full, DFh upper half, DCh lower half),
; which the terminal's font has. A row is the logo's 22 columns, then the information; the longest is under 80
; columns, so the whole fits a full-screen terminal. A narrower window wraps the long lines: the terminal does not
; tell programs its width yet (no TIOCGWINSZ), so fetch cannot choose a narrower layout.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, getdents, uname, sysinfo, puts, putchar, put_newline, put_udec32, str_len, math_div32

FETCH_ROWS          equ 14              ; the rows printed: the logo's and the information's
FETCH_FULL          equ 0xDB            ; codepage 437: a full block,
FETCH_UPPER         equ 0xDF            ; its upper half,
FETCH_LOWER         equ 0xDC            ; and its lower half
FETCH_DIRENTS       equ 256             ; bytes of directory records read at a time
FETCH_SECONDS       equ 60
FETCH_SWATCHES      equ 8               ; colours on a row of the palette
ESC                 equ 27

        section .rodata
; The logo: a "P" in blocks, cyan fading to blue, and the system's name under it. Each row is 22 columns wide.
fetch_logo_0        db ESC, "[1;36m  "
                    times 14 db FETCH_FULL
                    db FETCH_LOWER, "     ", 0
fetch_logo_1        db ESC, "[1;36m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "          "
                    db FETCH_UPPER, FETCH_FULL, FETCH_FULL, "    ", 0
fetch_logo_2        db ESC, "[1;36m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "           "
                    db FETCH_FULL, FETCH_FULL, "    ", 0
fetch_logo_3        db ESC, "[0;36m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "          "
                    db FETCH_LOWER, FETCH_FULL, FETCH_FULL, "    ", 0
fetch_logo_4        db ESC, "[0;36m  "
                    times 14 db FETCH_FULL
                    db FETCH_UPPER, "     ", 0
fetch_logo_5        db ESC, "[0;36m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "                 ", 0
fetch_logo_6        db ESC, "[1;34m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "                 ", 0
fetch_logo_7        db ESC, "[1;34m  ", FETCH_FULL, FETCH_FULL, FETCH_FULL, "                 ", 0
fetch_logo_8        db ESC, "[1;34m  ", FETCH_UPPER, FETCH_UPPER, FETCH_UPPER, "                 ", 0
fetch_logo_name     db ESC, "[0m  ", ESC, "[1;37mperdia", ESC, "[1;36mOS", ESC, "[0m            ", 0
fetch_logo_blank    db ESC, "[0m                      ", 0
; Row by row: the logo's part, and the routine that prints the information beside it.
fetch_rows          dw fetch_logo_0, fetch_title
                    dw fetch_logo_1, fetch_rule
                    dw fetch_logo_2, fetch_os
                    dw fetch_logo_3, fetch_kernel
                    dw fetch_logo_4, fetch_cpu
                    dw fetch_logo_5, fetch_memory
                    dw fetch_logo_6, fetch_uptime
                    dw fetch_logo_7, fetch_shell
                    dw fetch_logo_8, fetch_wm
                    dw fetch_logo_blank, fetch_display
                    dw fetch_logo_name, fetch_processes
                    dw fetch_logo_blank, fetch_libraries
                    dw fetch_logo_blank, fetch_palette
                    dw fetch_logo_blank, fetch_palette
fetch_bright        db ESC, "[1;36m", 0
fetch_normal        db ESC, "[0m", 0
fetch_user          db "root", 0        ; perdiaOS has no users yet: everything runs as the one user
fetch_label_os      db "OS:        ", 0
fetch_label_kernel  db "Kernel:    ", 0
fetch_label_cpu     db "CPU:       ", 0
fetch_label_memory  db "Memory:    ", 0
fetch_label_uptime  db "Uptime:    ", 0
fetch_label_shell   db "Shell:     ", 0
fetch_label_wm      db "WM:        ", 0
fetch_label_display db "Display:   ", 0
fetch_label_procs   db "Processes: ", 0
fetch_label_libs    db "Libraries: ", 0
fetch_kernel_mode   db ", 286 protected mode", 0
fetch_cpu_8086      db "Intel 8086", 0
fetch_cpu_286       db "Intel 80286", 0
fetch_cpu_386       db "Intel 80386 or later, run as a 286", 0
fetch_cpu_fpu       db ", FPU", 0
fetch_kb_of         db " KB / ", 0
fetch_kb            db " KB", 0
fetch_high          db ", high ", 0
fetch_hours         db " h ", 0
fetch_minutes       db " min ", 0
fetch_seconds       db " s", 0
fetch_shell_text    db "/bin/sh", 0
fetch_wm_text       db "tiling, Hyprland-style", 0
fetch_display_text  db "VGA 640x480, 16 colours", 0
fetch_lib_dir       db "/lib", 0
fetch_lib_none      db "none", 0
fetch_so            db ".so", 0
fetch_swatch_start  db ESC, "[", 0
fetch_swatch_dim    db "0;3", 0
fetch_swatch_lit    db "1;3", 0
fetch_swatch_end    db "m", FETCH_FULL, FETCH_FULL, FETCH_FULL, 0

        section .bss
fetch_uts           resb utsname_t_size
fetch_info          resb sysinfo_t_size
fetch_dirents       resb FETCH_DIRENTS
fetch_row           resb 1              ; the palette's row: 0 the normal colours, 1 the bright

        section .text

; main: ask the kernel, then print the rows: each the logo's part, the information beside it, the normal colour
; again and a new line.
;   in:  nothing used
;   out: AX = 0
main:
        mov bx, fetch_uts
        call uname
        mov bx, fetch_info
        call sysinfo
        mov bx, fetch_rows
        mov cx, FETCH_ROWS
.row:   mov si, [bx]
        call puts
        push bx
        push cx
        call [bx + 2]
        pop cx
        pop bx
        mov si, fetch_normal
        call puts
        call put_newline
        add bx, 4
        loop .row
        xor ax, ax
        ret

; fetch_label: a row's label in bright cyan, then the normal colour for its value.
;   in:  SI = the label
;   out: nothing
fetch_label:
        push si
        mov si, fetch_bright
        call puts
        pop si
        call puts
        mov si, fetch_normal
        jmp puts

; fetch_title: "root@perdia", the names in bright cyan.
;   in:  nothing
;   out: nothing; AX, CX, DX, SI, DI changed (as every fetch_ row may)
fetch_title:
        mov si, fetch_user
        call fetch_label
        mov al, '@'
        call putchar
        mov si, fetch_uts + utsname_t.nodename
        jmp fetch_label

; fetch_rule: a line of "-" under the title, as long as it.
;   in:  nothing
;   out: nothing
fetch_rule:
        mov si, fetch_user
        call str_len
        mov dx, cx
        mov si, fetch_uts + utsname_t.nodename
        call str_len
        add cx, dx
        inc cx                          ; and the "@"
.dash:  mov al, '-'
        call putchar
        loop .dash
        ret

; fetch_os: "OS:        perdiaOS 0.27.1".
;   in:  nothing
;   out: nothing
fetch_os:
        mov si, fetch_label_os
        call fetch_label
        mov si, fetch_uts + utsname_t.sysname
        call puts
        mov al, ' '
        call putchar
        mov si, fetch_uts + utsname_t.release
        jmp puts

; fetch_kernel: "Kernel:    0.27.1 #1, 286 protected mode".
;   in:  nothing
;   out: nothing
fetch_kernel:
        mov si, fetch_label_kernel
        call fetch_label
        mov si, fetch_uts + utsname_t.release
        call puts
        mov al, ' '
        call putchar
        mov si, fetch_uts + utsname_t.version
        call puts
        mov si, fetch_kernel_mode
        jmp puts

; fetch_cpu: "CPU:       Intel 80286, FPU", from uname's machine field ("i8086", "i286" or "i386": its second character
; tells) and sysinfo's fpu byte.
;   in:  nothing
;   out: nothing
fetch_cpu:
        mov si, fetch_label_cpu
        call fetch_label
        mov al, [fetch_uts + utsname_t.machine + 1]
        mov si, fetch_cpu_8086
        cmp al, '8'
        je .name
        mov si, fetch_cpu_286
        cmp al, '2'
        je .name
        mov si, fetch_cpu_386
.name:  call puts
        cmp byte [fetch_info + sysinfo_t.fpu], 0        ; a floating-point unit beside it (kernel/proc/fpu.inc)
        je .done
        mov si, fetch_cpu_fpu
        call puts
.done:  ret

; fetch_memory: "Memory:    191 KB / 639 KB": used (total less free) and total below 1 MB; then, on a machine with memory
; above 1 MB, ", high 64 KB / 1408 KB" the same way. (Every count is in KB and under 64 K: the low words do.)
;   in:  nothing
;   out: nothing
fetch_memory:
        mov si, fetch_label_memory
        call fetch_label
        mov bx, sysinfo_t.totalram
        call .pair
        mov ax, [fetch_info + sysinfo_t.totalhigh]
        test ax, ax
        jz .done
        mov si, fetch_high
        call puts
        mov bx, sysinfo_t.totalhigh
        call .pair
.done:  ret
.pair:  mov ax, [fetch_info + bx]       ; BX = the total's field; free is the next one
        sub ax, [fetch_info + bx + 4]
        call fetch_number
        mov si, fetch_kb_of
        call puts
        mov ax, [fetch_info + bx]
        call fetch_number
        mov si, fetch_kb
        jmp puts

; fetch_uptime: "Uptime:    1 h 5 min 12 s", leaving out the hours (and then the minutes) while they are 0.
;   in:  nothing
;   out: nothing
fetch_uptime:
        mov si, fetch_label_uptime
        call fetch_label
        mov ax, [fetch_info + sysinfo_t.uptime]
        mov dx, [fetch_info + sysinfo_t.uptime + 2]
        mov bx, FETCH_SECONDS
        call math_div32                 ; DX:AX = minutes, CX = seconds
        push cx
        call math_div32                 ; DX:AX = hours, CX = minutes
        push cx
        mov bx, ax
        or bx, dx
        jz .minutes
        xor cx, cx
        call put_udec32
        mov si, fetch_hours
        call puts
        pop ax
        jmp .show_minutes
.minutes:
        pop ax
        test ax, ax
        jz .seconds
.show_minutes:
        call fetch_number
        mov si, fetch_minutes
        call puts
.seconds:
        pop ax
        call fetch_number
        mov si, fetch_seconds
        jmp puts

; fetch_shell: "Shell:     /bin/sh".
;   in:  nothing
;   out: nothing
fetch_shell:
        mov si, fetch_label_shell
        mov di, fetch_shell_text
        jmp fetch_fixed

; fetch_wm: "WM:        tiling, Hyprland-style" (docs/GUI.md).
;   in:  nothing
;   out: nothing
fetch_wm:
        mov si, fetch_label_wm
        mov di, fetch_wm_text
        jmp fetch_fixed

; fetch_display: "Display:   VGA 640x480, 16 colours", the window manager's mode.
;   in:  nothing
;   out: nothing
fetch_display:
        mov si, fetch_label_display
        mov di, fetch_display_text
                                        ; (and on into fetch_fixed)
; fetch_fixed: a label, then a text.
;   in:  SI = the label, DI = the text
;   out: nothing
fetch_fixed:
        call fetch_label
        mov si, di
        jmp puts

; fetch_processes: "Processes: 3" (fetch itself and the shells and programs that run beside it).
;   in:  nothing
;   out: nothing
fetch_processes:
        mov si, fetch_label_procs
        call fetch_label
        mov ax, [fetch_info + sysinfo_t.procs]
        jmp fetch_number

; fetch_libraries: "Libraries: libc libgfx libui libwin": the names of /lib's files that end in ".so", without it.
;   in:  nothing
;   out: nothing
fetch_libraries:
        mov si, fetch_label_libs
        call fetch_label
        mov bx, fetch_lib_dir
        mov cx, O_RDONLY
        call open
        jc .none
        mov bx, ax                      ; BX = the directory's descriptor
        xor di, di                      ; DI = the libraries named so far
.batch: mov cx, fetch_dirents
        mov dx, FETCH_DIRENTS
        call getdents                   ; AX = the bytes of records
        jc .close
        test ax, ax
        jz .close
        mov si, fetch_dirents
        add ax, si
        mov dx, ax                      ; DX = the records' end
.record:
        cmp si, dx
        jae .batch
        call fetch_library
        add si, [si + dirent_t.reclen]
        jmp .record
.close: call close
        test di, di
        jnz .done
.none:  mov si, fetch_lib_none
        call puts
.done:  ret

; fetch_library: one directory record: when its name ends in ".so", print the name before it (a space first when it
; is not the first).
;   in:  SI = the record, DI = the libraries printed so far
;   out: DI one more when it was printed
fetch_library:
        push ax
        push bx
        push cx
        push si
        lea si, [si + dirent_t.name]
        call str_len                    ; CX = the name's length
        cmp cx, 4                       ; at least "x.so"
        jb .done
        mov bx, si
        add bx, cx
        sub bx, 3                       ; BX = its last three characters
        cmp word [bx], '.s'
        jne .done
        cmp byte [bx + 2], 'o'
        jne .done
        test di, di
        jz .first
        mov al, ' '
        call putchar
.first: inc di
.char:  lodsb
        call putchar
        cmp si, bx
        jb .char
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret

; fetch_palette: the sixteen colours, eight a row: the normal ones on the first call, the bright ones on the second,
; each three full blocks in its colour (ESC [ 0 ; 3 n m, then ESC [ 1 ; 3 n m).
;   in:  nothing
;   out: nothing
fetch_palette:
        mov di, fetch_swatch_dim
        cmp byte [fetch_row], 0
        je .row
        mov di, fetch_swatch_lit
.row:   inc byte [fetch_row]
        xor bl, bl
.swatch:
        mov si, fetch_swatch_start
        call puts
        mov si, di
        call puts
        mov al, '0'
        add al, bl
        call putchar
        mov si, fetch_swatch_end
        call puts
        inc bl
        cmp bl, FETCH_SWATCHES
        jb .swatch
        ret

; fetch_number: a number of 16 bits in decimal, unpadded.
;   in:  AX = the number
;   out: nothing
fetch_number:
        push cx
        push dx
        xor cx, cx
        xor dx, dx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc_shared.inc"
