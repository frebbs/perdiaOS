; user/bin/kill.asm: /bin/kill: send a signal to processes.
;
; Job: as UNIX's kill: "kill 3" sends SIGTERM to process 3; "kill -9 3", "kill -KILL 3" or "kill -SIGKILL 3"
; sends SIGKILL; "kill -INT 3" SIGINT; "kill -STOP 3" stops it and "kill -CONT 3" lets it go on (the names it knows:
; HUP, INT, QUIT, KILL, USR1, USR2, TERM, CHLD, CONT, STOP, TSTP, WINCH). Several pids may follow; they are plain positive numbers (a process group,
; written as a negative number on UNIX, is not taken). Each failure is reported as UNIX programs report one
; ("kill: 99: No such process") and makes the exit status 1. The names it knows are in kill_names.

EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC kill, puts, complain, str_equal_nocase, str_parse_uint

        section .rodata
kill_name           db "kill", 0
kill_usage          db "usage: kill [-INT | -KILL | -TERM | -STOP | -CONT | -<name> | -<number>] <pid> ...", 13, 10, 0
kill_sig_prefix     db "sig", 0
; (name, signal) pairs, the names lower case (they are matched ignoring case); the list ends with a 0.
kill_names:
        dw kill_hup
        db SIGHUP
        dw kill_int
        db SIGINT
        dw kill_quit
        db SIGQUIT
        dw kill_kill
        db SIGKILL
        dw kill_usr1
        db SIGUSR1
        dw kill_usr2
        db SIGUSR2
        dw kill_term
        db SIGTERM
        dw kill_chld
        db SIGCHLD
        dw kill_cont
        db SIGCONT
        dw kill_stop
        db SIGSTOP
        dw kill_tstp
        db SIGTSTP
        dw kill_winch
        db SIGWINCH
        dw 0
kill_hup            db "hup", 0
kill_int            db "int", 0
kill_quit           db "quit", 0
kill_kill           db "kill", 0
kill_usr1           db "usr1", 0
kill_usr2           db "usr2", 0
kill_term           db "term", 0
kill_chld           db "chld", 0
kill_cont           db "cont", 0
kill_stop           db "stop", 0
kill_tstp           db "tstp", 0
kill_winch          db "winch", 0

        section .bss
kill_signal         resw 1
kill_status         resw 1

        section .text

; main: read the signal, if one is given, then send it to each pid.
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE when a pid was wrong or a kill failed
main:
        mov word [kill_signal], SIGTERM
        mov word [kill_status], 0
        mov bx, si
        add bx, 2                       ; BX walks argv from argv[1]
        mov si, [bx]
        test si, si
        jz .usage
        cmp byte [si], '-'
        jne .pids
        inc si
        call kill_parse_signal
        jc .usage
        mov [kill_signal], ax
        add bx, 2
.pids:  mov si, [bx]
        test si, si
        jz .usage                       ; no pid at all
.next:  mov si, [bx]
        test si, si
        jz .done
        push si
        call str_parse_uint             ; AX = the pid
        jc .bad_pid
        cmp byte [si], 0
        jne .bad_pid
        pop si
        push bx
        mov bx, ax
        mov cx, [kill_signal]
        call kill
        pop bx
        jnc .sent
        mov di, kill_name
        call complain                   ; "kill: 99: No such process"
        mov word [kill_status], EXIT_FAILURE
.sent:  add bx, 2
        jmp .next
.bad_pid:
        pop si
        mov ax, EINVAL
        mov di, kill_name
        call complain
        mov word [kill_status], EXIT_FAILURE
        add bx, 2
        jmp .next
.done:  mov ax, [kill_status]
        ret
.usage: mov si, kill_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; kill_parse_signal: a signal given as a number ("9") or a name, with or without "SIG" ("KILL", "sigkill").
;   in:  SI = the text after the "-"
;   out: CF clear and AX = the signal; or CF set when it is not one
kill_parse_signal:
        push bx
        push di
        push si
        call str_parse_uint
        jc .name
        cmp byte [si], 0
        jne .bad
        cmp ax, NSIG
        jae .bad
        jmp .ok
.name:  mov di, kill_sig_prefix         ; "SIG" in front is allowed
        call kill_prefix
        mov bx, kill_names
.look:  mov di, [bx]
        test di, di
        jz .bad
        call str_equal_nocase
        jnc .found
        add bx, 3
        jmp .look
.found: mov al, [bx + 2]
        xor ah, ah
.ok:    pop si
        pop di
        pop bx
        clc
        ret
.bad:   pop si
        pop di
        pop bx
        stc
        ret

; kill_prefix: move past a prefix, ignoring case, when the text starts with it.
;   in:  SI = the text, DI = the prefix (lower case)
;   out: SI past the prefix when it was there, else unchanged
kill_prefix:
        push ax
        push si
        push di
.next:  mov al, [di]
        test al, al
        jz .matched
        mov ah, [si]
        or ah, 0x20                     ; a letter's lower case
        cmp ah, al
        jne .no
        inc si
        inc di
        jmp .next
.matched:
        pop di
        add sp, 2                       ; SI stays past the prefix
        pop ax
        ret
.no:    pop di
        pop si
        pop ax
        ret

%include "user/libc/libc_shared.inc"
