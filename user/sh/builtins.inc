; user/sh/builtins.inc: the shell's commands.
;
; Job: one COMMAND line (name, routine, help text) and one routine for each command. The order here is the order
; help lists them in. Each reaches the kernel only through system calls. A routine gets SI = its arguments and may
; change any register (user/sh/sh.inc).

HELP_NAME_WIDTH     equ 10              ; help lines up the descriptions in a column
FREE_COLUMN         equ 12
SH_INIT_PID         equ 1               ; init's pid: the first shell

        COMMAND "help",   sh_help,   "list the commands, or explain one: help <command>"
        COMMAND "clear",  sh_clear,  "clear the screen"
        COMMAND "echo",   sh_echo,   "print its arguments"
        COMMAND "uname",  sh_uname,  "name the system: uname [-a | -r | -m]"
        COMMAND "free",   sh_free,   "show the memory, in KB"
        COMMAND "uptime", sh_uptime, "how long the system has been running"
        COMMAND "sleep",  sh_sleep,  "wait a number of seconds: sleep <seconds>"
        COMMAND "cd",     sh_cd,     "change the current directory: cd [directory] (none: /)"
        COMMAND "pwd",    sh_pwd,    "print the current directory"
        COMMAND "wm",     sh_wm,     "show the window manager (Ctrl+Alt+F7 or Alt+Shift+F7; F1 back): wm [config file]"
        COMMAND "reboot", sh_reboot, "restart the machine (warm: the BIOS skips its memory test)"
        COMMAND "exit",   sh_exit,   "end this shell, and close its window: exit [status] (not the console's)"
        COMMAND "jobs",   sh_jobs_list, "list the jobs that run or are stopped"
        COMMAND "fg",     sh_fg,     "continue a job in the foreground: fg [n] (none: the last)"
        COMMAND "bg",     sh_bg,     "continue a stopped job in the background: bg [n] (none: the last)"

        section .rodata
help_title          db "Commands:", 13, 10, 0
help_indent         db "  ", 0
help_manual         db "Programs: man NAME explains a program, man -k WORD finds one.", 13, 10, 0
help_program        db ": not a shell command; see: man ", 0
help_keys           db "Keys: Up brings back the last line; Left, Right, Home, End, Backspace and Delete edit it;", 13, 10
                    db "      Esc or Ctrl+U clears it; Ctrl+C abandons it, or stops the command running.", 13, 10, 0
clear_sequence      db ASCII_ESC, "[2J", ASCII_ESC, "[H", 0
uname_bad_option    db "uname: unknown option (use -a, -r or -m)", 13, 10, 0
free_header         db "             total        free", 13, 10, 0
free_low            db "Mem:    ", 0
free_high           db "High:   ", 0
free_shared         db "Shared: ", 0
uptime_up           db "up ", 0
uptime_second       db " second", 13, 10, 0
uptime_seconds      db " seconds", 13, 10, 0
sleep_usage         db "sleep: usage: sleep <seconds> (0 to 65535)", 13, 10, 0
cd_name             db "cd", 0
cd_root             db "/", 0
cd_too_many         db "cd: too many arguments", 13, 10, 0
pwd_failed          db "pwd: ", 0
wm_failed           db "wm: ", 0
wm_name             db "wm", 0
reboot_msg          db "Rebooting...", 13, 10, 0
exit_usage          db "exit: usage: exit [status] (0 to 255)", 13, 10, 0
exit_init           db "exit: this is the first shell (init, pid 1): it cannot end", 13, 10, 0
reboot_failed       db "reboot: failed", 13, 10, 0

        section .bss
sh_uts              resb utsname_t_size
sh_info             resb sysinfo_t_size
sh_sleep_time       resb timespec_t_size

        section .text

; sh_help: with no argument, list every command and what it does; with a command's name, show just that one.
;   in:  SI = the arguments
;   out: nothing
sh_help:
        cmp byte [si], 0
        je .all
        call sh_find
        jc .program
        call help_line
        ret
.program:                               ; not a built-in command: a program has a manual page
        push si
        mov si, sh_msg_prefix
        call puts
        pop si
        call sh_put_word
        push si
        mov si, help_program
        call puts
        pop si
        call sh_put_word
        call put_newline
        ret
.all:   mov si, help_title
        call puts
        mov bx, sh_commands
.next:  cmp bx, sh_commands_end
        jae .keys
        call help_line
        call ferror_stdout
        jc .done                        ; stopped by Ctrl+C
        add bx, command_size
        jmp .next
.keys:  mov si, help_manual
        call puts
        mov si, help_keys
        call puts
.done:  ret

; help_line: one command's line of help: "  name      what it does".
;   in:  BX = its table entry
;   out: nothing
help_line:
        push ax
        push cx
        push si
        mov si, help_indent
        call puts
        mov si, [bx + command.name]
        call puts
        call str_len
        mov ax, HELP_NAME_WIDTH
        sub ax, cx
        mov cx, ax
        mov al, ' '
.space: call putchar
        loop .space
        mov si, [bx + command.help]
        call puts
        call put_newline
        pop si
        pop cx
        pop ax
        ret

; sh_clear: clear the screen, the UNIX way: by writing the ANSI sequence ESC [2J ESC [H to the terminal.
;   in:  nothing used
;   out: nothing
sh_clear:
        mov si, clear_sequence
        call puts
        ret

; sh_echo: print the arguments and a newline.
;   in:  SI = the arguments
;   out: nothing
sh_echo:
        call puts
        call put_newline
        ret

; sh_uname: the system's name; -r its release, -m its CPU, -a all of it.
;   in:  SI = the arguments
;   out: nothing
sh_uname:
        mov bx, sh_uts
        call uname
        cmp byte [si], 0
        je .sysname
        cmp byte [si], '-'
        jne .bad
        cmp byte [si + 2], 0
        jne .bad
        mov al, [si + 1]
        cmp al, 'a'
        je .all
        cmp al, 'r'
        je .release
        cmp al, 'm'
        je .machine
        cmp al, 's'
        je .sysname
.bad:   mov si, uname_bad_option
        call puts
        ret
.sysname:
        mov si, sh_uts + utsname_t.sysname
        jmp .last
.release:
        mov si, sh_uts + utsname_t.release
        jmp .last
.machine:
        mov si, sh_uts + utsname_t.machine
        jmp .last
.all:   mov si, sh_uts + utsname_t.sysname
        call .field
        mov si, sh_uts + utsname_t.nodename
        call .field
        mov si, sh_uts + utsname_t.release
        call .field
        mov si, sh_uts + utsname_t.version
        call .field
        mov si, sh_uts + utsname_t.machine
.last:  call puts
        call put_newline
        ret
.field: call puts
        mov al, ' '
        jmp putchar

; sh_free: total and free memory, below 1 MB ("Mem") and above it ("High"), and the shared libraries' memory
; ("Shared"), in KB.
;   in:  nothing used
;   out: nothing
sh_free:
        mov bx, sh_info
        call sysinfo
        mov si, free_header
        call puts
        mov si, free_low
        call puts
        mov bx, sysinfo_t.totalram
        call .pair
        mov si, free_high
        call puts
        mov bx, sysinfo_t.totalhigh
        call .pair
        mov si, free_shared
        call puts
        mov ax, [sh_info + sysinfo_t.sharedram]
        mov dx, [sh_info + sysinfo_t.sharedram + 2]
        mov cx, FREE_COLUMN
        call put_udec32
        call put_newline
        ret
.pair:  mov ax, [sh_info + bx]          ; total, then free (the field after it)
        mov dx, [sh_info + bx + 2]
        mov cx, FREE_COLUMN
        call put_udec32
        mov ax, [sh_info + bx + 4]
        mov dx, [sh_info + bx + 6]
        call put_udec32
        call put_newline
        ret

; sh_uptime: how long the system has been running, from sysinfo: "up 42 seconds".
;   in:  nothing used
;   out: nothing
sh_uptime:
        mov bx, sh_info
        call sysinfo
        mov si, uptime_up
        call puts
        mov ax, [sh_info + sysinfo_t.uptime]
        mov dx, [sh_info + sysinfo_t.uptime + 2]
        xor cx, cx
        call put_udec32
        mov si, uptime_seconds
        test dx, dx
        jnz .unit
        cmp ax, 1
        jne .unit
        mov si, uptime_second
.unit:  call puts
        ret

; sh_sleep: wait a whole number of seconds, through nanosleep.
;   in:  SI = the arguments: the seconds
;   out: nothing
sh_sleep:
        call str_parse_uint             ; AX = the seconds
        jc .usage
        call str_skip_spaces
        cmp byte [si], 0
        jne .usage
        mov [sh_sleep_time + timespec_t.tv_sec], ax
        xor ax, ax
        mov [sh_sleep_time + timespec_t.tv_sec + 2], ax
        mov [sh_sleep_time + timespec_t.tv_nsec], ax
        mov [sh_sleep_time + timespec_t.tv_nsec + 2], ax
        mov bx, sh_sleep_time
        xor cx, cx
        call nanosleep
        ret
.usage: mov si, sleep_usage
        call puts
        ret

; sh_cd: cd [directory]: make a directory the current one, through chdir; with no directory, the root.
;   in:  SI = the arguments
;   out: nothing
sh_cd:
        cmp byte [si], 0
        jne .word
        mov si, cd_root
.word:  mov di, si                      ; end the word at its first space
.end:   mov al, [di]
        test al, al
        jz .change
        cmp al, ' '
        je .space
        inc di
        jmp .end
.space: mov byte [di], 0
        push si
        lea si, [di + 1]
        call str_skip_spaces
        cmp byte [si], 0
        pop si
        je .change
        mov si, cd_too_many
        call puts
        ret
.change:
        mov bx, si
        call chdir
        jnc .done
        mov di, cd_name
        call complain                   ; "cd: /nope: No such file or directory"
.done:  ret

; sh_pwd: print the current directory, from getcwd.
;   in:  nothing used
;   out: nothing
sh_pwd:
        mov bx, sh_cwd
        mov cx, PATH_MAX + 1
        call getcwd
        jc .failed
        mov si, sh_cwd
        call puts
        call put_newline
        ret
.failed:
        mov si, pwd_failed
        call puts
        call put_strerror
        call put_newline
        ret

; sh_wm: wm [file]: show the window manager's screen, through ioctl(0, VT_WMSTART): as Linux's chvt 7 would, but
; when no window server runs the kernel starts /bin/wm itself, with no login screen (the console is logged in
; already, as startx is run from one).
; With a file, the window server reads it as its configuration (ioctl(0, VT_WMCONFIG, file)) in place of
; /etc/wm.conf; a file that cannot be opened is reported here and the screen is not switched.
;   in:  SI = the arguments
;   out: nothing
sh_wm:
        cmp byte [si], 0
        je .show
        mov di, si                      ; end the file's name at its first space
.end:   cmp byte [di], ' '
        je .cut
        cmp byte [di], 0
        je .config
        inc di
        jmp .end
.cut:   mov byte [di], 0
.config:
        mov bx, si                      ; the file must be readable (the window server reads it later)
        mov cx, O_RDONLY
        call open
        jc .unreadable
        mov bx, ax
        call close
        xor bx, bx
        mov cx, VT_WMCONFIG
        mov dx, si
        call ioctl
        jnc .show
.unreadable:
        mov di, wm_name
        call complain                   ; "wm: file: No such file or directory"
        ret
.show:  xor bx, bx                      ; standard input: the terminal
        mov cx, VT_WMSTART
        call ioctl
        jnc .done
        mov si, wm_failed
        call puts
        call put_strerror
        call put_newline
.done:  ret

; sh_exit: end the shell with a status (the last command's when none is given), as other shells' exit; its window
; then closes. The first shell, init, cannot end (the kernel would stop): it says so.
;   in:  SI = the arguments
;   out: nothing (only when it did not end)
sh_exit:
        mov bl, [sh_status]
        cmp byte [si], 0
        je .end
        call str_parse_uint             ; AX = the status
        jc .usage
        test ah, ah
        jnz .usage
        mov bl, al
        call str_skip_spaces
        cmp byte [si], 0
        jne .usage
.end:   push bx
        call getpid
        pop bx
        cmp ax, SH_INIT_PID
        je .init
        xor bh, bh
        jmp _exit
.init:  mov si, exit_init
        call puts
        ret
.usage: mov si, exit_usage
        call puts
        ret

; sh_reboot: restart the machine.
;   in:  nothing used
;   out: nothing (only if the reboot failed)
sh_reboot:
        mov si, reboot_msg
        call puts
        mov bx, REBOOT_CMD_RESTART
        call reboot
        mov si, reboot_failed
        call puts
        ret
