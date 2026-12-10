; user/bin/time.asm: /bin/time: run a command and say how long it took, to the microsecond.
;
; Job: as UNIX's time: "time cat /etc/motd" runs the command in a child process and, when it has ended, prints
;     real 12.345 ms
; the time from just before the fork to the end of the wait, read on the fine clock (clock_gettime, CLOCK_MONOTONIC:
; kernel/drivers/pit.inc, "THE FINE CLOCK"). So it counts all a start costs: the fork, the program's file and its
; libraries read from the disk, its work, its end. tools/ps2_check.py --speed times programs' starts with it on the
; PS/2 (docs/SPEED.md), where the host's own clock would add the serial link's delays. A command without a "/" is
; looked for in /bin, and then in /apps/bin, as the shell finds one. The exit status is the command's (128 + n when signal n ended it), or
; 127 when it could not be run; UNIX's "user" and "sys" lines are not printed (a process's CPU ticks are gone with
; it once it has been waited for).

EXIT_FAILURE        equ 1
EXIT_CANNOT_RUN     equ 127
EXIT_SIGNALLED      equ 128
WAIT_SIGNAL_MASK    equ 0x7F            ; wait4's status: the signal, or 0 when the program exited (its code above)
PATH_PREFIX_LENGTH  equ 5               ; "/bin/"
APPS_PREFIX_LENGTH  equ 10              ; "/apps/bin/"

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC fork, execve, _exit, wait4, clock_gettime, puts, putchar, put_udec32, complain, str_len, \
                    str_copy, math_div32, math_mul32

        section .rodata
time_name           db "time", 0
time_usage          db "usage: time <command> [<argument> ...]", 13, 10, 0
time_real           db "real ", 0
time_ms             db " ms", 13, 10, 0
time_bin            db "/bin/"
time_apps_dir       db "/apps/bin/"

        section .bss
time_path           resb PATH_PREFIX_LENGTH + PATH_MAX
time_apps_path      resb APPS_PREFIX_LENGTH + PATH_MAX
time_status         resw 2              ; wait4's int
time_began          resd 1

        section .text

; main: run argv[1...] and print the time it took.
;   in:  CX = argc, SI = argv
;   out: AX = the command's status (see the file's header)
main:
        cmp cx, 2
        jb .usage
        add si, 2                       ; SI = the command's argv
        mov bx, [si]                    ; BX = its path: as given with a "/", else in /bin
        call time_find
        call usec_now
        mov [time_began], ax
        mov [time_began + 2], dx
        call fork
        jc .failed
        test ax, ax
        jz .child
        mov bx, ax
        mov cx, time_status
        xor dx, dx
        push si
        xor si, si
        call wait4
        pop si
        call usec_now
        sub ax, [time_began]
        sbb dx, [time_began + 2]        ; DX:AX = the microseconds it took
        push si
        mov si, time_real
        call puts
        xor cx, cx
        call usec_put_ms
        mov si, time_ms
        call puts
        pop si
        mov ax, [time_status]
        mov bl, al
        and bl, WAIT_SIGNAL_MASK
        jz .exited
        mov al, bl
        xor ah, ah
        add ax, EXIT_SIGNALLED
        ret
.exited:
        mov al, ah                      ; the exit code
        xor ah, ah
        ret
.child: mov cx, si
        mov dx, [environ]
        call execve                     ; back only when it failed
        cmp ax, -ENOENT
        jne .report
        mov bx, [si]
        call time_find_apps             ; not in /bin: on the applications disk?
        jc .report
        mov cx, si
        mov dx, [environ]
        call execve
.report:
        mov si, [si]
        mov di, time_name
        call complain                   ; "time: nosuch: No such file or directory"
        mov bx, EXIT_CANNOT_RUN
        call _exit
.failed:
        mov si, [si]
        mov di, time_name
        call complain
        mov ax, EXIT_CANNOT_RUN
        ret
.usage: mov si, time_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; time_find_apps: the path of a command that was not in /bin: /apps/bin/ and its name, unless it has a "/".
;   in:  BX = the name
;   out: CF clear and BX = the path; or CF set when the name has a "/" (nothing more to try)
time_find_apps:
        push cx
        push si
        push di
        mov si, bx
.look:  mov al, [si]
        test al, al
        jz .make
        cmp al, '/'
        je .none
        inc si
        jmp .look
.make:  mov si, bx
        call str_len                    ; CX = its length
        cmp cx, PATH_MAX - 1
        jae .none
        mov di, time_apps_path
        mov si, time_apps_dir
        mov cx, APPS_PREFIX_LENGTH
        rep movsb
        mov si, bx
        mov cx, PATH_MAX - 1
        call str_copy
        mov bx, time_apps_path
        clc
        jmp .done
.none:  stc
.done:  pop di
        pop si
        pop cx
        ret

; time_find: the path to run: the command's name as it is when it has a "/", else /bin/ and the name.
;   in:  BX = the name
;   out: BX = the path
time_find:
        push cx
        push si
        push di
        mov si, bx
.look:  mov al, [si]
        test al, al
        jz .bin
        cmp al, '/'
        je .done
        inc si
        jmp .look
.bin:   mov si, bx
        call str_len                    ; CX = its length
        cmp cx, PATH_MAX - 1
        jae .done                       ; (too long for the buffer: execve says why)
        mov di, time_path
        push si
        mov si, time_bin
        mov cx, PATH_PREFIX_LENGTH
        rep movsb
        pop si
        mov cx, PATH_MAX - 1
        call str_copy
        mov bx, time_path
.done:  pop di
        pop si
        pop cx
        ret

%include "lib/usec.inc"
%include "user/libc/libc_shared.inc"
