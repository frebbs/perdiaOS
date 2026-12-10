; user/bin/forktest.asm: /bin/forktest: make child processes and wait for them, checking what comes back.
;
; Job: test fork, vfork, execve, exit and wait4 from a program, as the proc.* tests of the short check read it
; (docs/PROCESSES.md).
;   forktest        forks FORKTEST_CHILDREN children; child n checks that getppid is its parent and exits with
;                   status FORKTEST_FIRST_STATUS + n; the parent collects them all with wait4(-1) and checks each
;                   pid and status. Then vfork, the child running /bin/false through execve: the parent goes on once
;                   the child has called execve, and wait4 gives status 1. Then wait4 with no child left must give
;                   -ECHILD. Last, a child that ignores SIGTERM (signal with SIG_IGN) must survive kill's SIGTERM
;                   and be ended by SIGKILL (wait status 9). It prints a line for each step and "forktest: ok", or
;                   "forktest: FAILED" and exits 1.
;   forktest bomb   forks until fork fails (the process table is full: -EAGAIN; or memory: -ENOMEM), each child
;                   sleeping until a signal ends it; says how many children it made and the error, then ends them
;                   all with SIGTERM and collects them: the system must survive it.

FORKTEST_CHILDREN   equ 3               ; children made by the fork and wait test
FORKTEST_FIRST_STATUS equ 10
FORKTEST_BAD_PARENT equ 99              ; a child whose getppid was wrong exits with this
FORKTEST_PIDS_MAX   equ 32
FORKTEST_PAUSE_NS   equ 100000000       ; a tenth of a second
EXIT_FAILURE        equ 1
WAIT_EXIT_SHIFT     equ 8
WAIT_SIGNAL_MASK    equ 0x7F

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC nanosleep, getpid, getppid, fork, vfork, execve, _exit, wait4, kill, signal, puts, \
                    putchar, put_newline, put_udec32, put_strerror, str_match_word

        section .rodata
arg_bomb            db "bomb", 0
path_false          db "/bin/false", 0
arg_false           db "false", 0
text_children       db "forktest: children ended with statuses", 0
text_vfork          db "forktest: vfork + execve /bin/false: status ", 0
text_echild         db "forktest: wait4 with no child left: ", 0
text_ignored        db "forktest: SIGTERM ignored, then SIGKILL: signal ", 0
text_ok             db "forktest: ok", 13, 10, 0
text_failed         db "forktest: FAILED", 13, 10, 0
text_bomb           db "forktest: ", 0
text_bomb_then      db " children, then fork = -", 0
text_bomb_ended     db "forktest: all children ended by SIGTERM", 13, 10, 0
text_space          db " ", 0
text_open_bracket   db " (", 0
text_close_bracket  db ")", 0

        section .data
false_argv          dw arg_false, 0
no_strings          dw 0

        section .bss
forktest_pids       resw FORKTEST_PIDS_MAX
forktest_count      resw 1
forktest_parent     resw 1
forktest_status     resw 2
forktest_sleep      resb timespec_t_size
forktest_pause      resb timespec_t_size

        section .text

; main: the test the first argument names (none: the fork and wait test).
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        call getpid
        mov [forktest_parent], ax
        cmp cx, 2
        jb forktest_family
        mov si, [si + 2]
        mov di, arg_bomb
        call str_match_word
        jnc forktest_bomb
        jmp forktest_family

; forktest_family: the children, vfork and wait4 checks (see the file's comment).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
forktest_family:
        xor cx, cx                      ; CX = the child's number
.fork:  call fork
        jc .failed
        test ax, ax
        jz forktest_child
        mov bx, cx
        shl bx, 1
        mov [forktest_pids + bx], ax
        inc cx
        cmp cx, FORKTEST_CHILDREN
        jb .fork
        mov si, text_children
        call puts
        mov dx, FORKTEST_CHILDREN       ; DX = children still to collect
.collect:
        mov bx, -1
        mov cx, forktest_status
        push dx
        xor dx, dx
        xor si, si
        call wait4                      ; AX = a child's pid
        pop dx
        jc .failed
        xor bx, bx                      ; which child was it?
.which: cmp [forktest_pids + bx], ax
        je .found
        add bx, 2
        cmp bx, FORKTEST_CHILDREN * 2
        jb .which
        jmp .failed
.found: mov word [forktest_pids + bx], 0        ; collected once only
        shr bx, 1
        add bx, FORKTEST_FIRST_STATUS
        mov ax, [forktest_status]
        test al, WAIT_SIGNAL_MASK
        jnz .failed
        mov al, ah
        xor ah, ah
        cmp ax, bx
        jne .failed
        mov si, text_space
        call puts
        call forktest_put_number
        dec dx
        jnz .collect
        call put_newline
        call vfork                      ; the child runs /bin/false
        jc .failed
        test ax, ax
        jz .child_false
        mov bx, ax
        mov cx, forktest_status
        xor dx, dx
        xor si, si
        call wait4
        jc .failed
        mov si, text_vfork
        call puts
        mov ax, [forktest_status]
        mov al, ah
        xor ah, ah
        call forktest_put_number
        call put_newline
        cmp ax, 1
        jne .failed
        mov bx, -1                      ; no child left
        xor cx, cx
        xor dx, dx
        xor si, si
        call wait4
        mov si, text_echild
        call puts
        call forktest_put_error
        call put_newline
        cmp ax, -ECHILD
        jne .failed
        call forktest_ignore
        jc .failed
        mov si, text_ok
        call puts
        xor ax, ax
        ret
.child_false:
        mov bx, path_false
        mov cx, false_argv
        mov dx, no_strings
        call execve
        mov bx, EXIT_FAILURE            ; (only if execve failed)
        call _exit
.failed:
        mov si, text_failed
        call puts
        mov ax, EXIT_FAILURE
        ret

; forktest_child: a child of forktest_family: check its parent, then exit with its own status. Does not return.
;   in:  CX = its number
forktest_child:
        call getppid
        mov bx, FORKTEST_BAD_PARENT
        cmp ax, [forktest_parent]
        jne .exit
        mov bx, cx
        add bx, FORKTEST_FIRST_STATUS
.exit:  call _exit

; forktest_ignore: a child ignores SIGTERM and sleeps; SIGTERM must leave it running, SIGKILL must end it. The
; parent pauses a little (FORKTEST_PAUSE_NS) after each step, to let the child act first.
;   in:  nothing
;   out: CF clear when it went as it should; CF set when not
forktest_ignore:
        mov word [forktest_pause + timespec_t.tv_nsec], FORKTEST_PAUSE_NS & 0xFFFF
        mov word [forktest_pause + timespec_t.tv_nsec + 2], FORKTEST_PAUSE_NS >> 16
        call fork
        jc .done
        test ax, ax
        jnz .parent
        mov bx, SIGTERM                 ; the child
        mov cx, SIG_IGN
        call signal
        jmp forktest_sleeper
.parent:
        mov dx, ax                      ; DX = the child
        call forktest_pause_a_little
        mov bx, dx
        mov cx, SIGTERM
        call kill
        jc .done
        call forktest_pause_a_little
        mov bx, dx                      ; still there?
        mov cx, forktest_status
        push dx
        mov dx, WNOHANG
        xor si, si
        call wait4
        pop dx
        jc .done
        test ax, ax
        jnz .wrong                      ; it ended: SIGTERM was not ignored
        mov bx, dx
        mov cx, SIGKILL
        call kill
        jc .done
        mov bx, dx
        mov cx, forktest_status
        xor dx, dx
        xor si, si
        call wait4
        jc .done
        mov si, text_ignored
        call puts
        mov ax, [forktest_status]
        call forktest_put_number
        call put_newline
        cmp ax, SIGKILL
        jne .wrong
        clc
.done:  ret
.wrong: stc
        ret

; forktest_pause_a_little: sleep FORKTEST_PAUSE_NS nanoseconds.
;   in:  nothing
;   out: nothing
forktest_pause_a_little:
        push ax
        push bx
        push cx
        mov bx, forktest_pause
        xor cx, cx
        call nanosleep
        pop cx
        pop bx
        pop ax
        ret

; forktest_bomb: fork until fork fails, then end every child (see the file's comment).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
forktest_bomb:
        mov word [forktest_count], 0
.fork:  call fork
        jc .full
        test ax, ax
        jz forktest_sleeper
        mov bx, [forktest_count]
        cmp bx, FORKTEST_PIDS_MAX
        jae .full
        shl bx, 1
        mov [forktest_pids + bx], ax
        inc word [forktest_count]
        jmp .fork
.full:  push ax
        mov si, text_bomb
        call puts
        mov ax, [forktest_count]
        call forktest_put_number
        mov si, text_bomb_then
        call puts
        pop ax
        push ax
        neg ax
        call forktest_put_number
        pop ax
        call forktest_put_message
        call put_newline
        xor bx, bx                      ; SIGTERM to each child
.kill:  cmp bx, [forktest_count]
        jae .reap
        push bx
        shl bx, 1
        mov bx, [forktest_pids + bx]
        mov cx, SIGTERM
        call kill
        pop bx
        jc .failed
        inc bx
        jmp .kill
.reap:  mov dx, [forktest_count]
.wait:  test dx, dx
        jz .ended
        push dx
        mov bx, -1
        mov cx, forktest_status
        xor dx, dx
        xor si, si
        call wait4
        pop dx
        jc .failed
        mov ax, [forktest_status]
        cmp ax, SIGTERM
        jne .failed
        dec dx
        jmp .wait
.ended: mov si, text_bomb_ended
        call puts
        mov si, text_ok
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov ax, EXIT_FAILURE
        ret

; forktest_sleeper: a child of forktest_bomb: sleep a second at a time until a signal ends it. Does not return.
;   in:  nothing
forktest_sleeper:
        mov word [forktest_sleep + timespec_t.tv_sec], 1
.sleep: mov bx, forktest_sleep
        xor cx, cx
        call nanosleep
        jmp .sleep

; forktest_put_number: a number in decimal.
;   in:  AX = the number
;   out: nothing
forktest_put_number:
        push cx
        push dx
        xor cx, cx
        xor dx, dx
        call put_udec32
        pop dx
        pop cx
        ret

; forktest_put_error: a system call's result as "-10 (No child processes)", or the number when it is not an error.
;   in:  AX = the result
;   out: nothing
forktest_put_error:
        push ax
        test ax, ax
        jns .number
        push ax
        mov al, '-'
        call putchar
        pop ax
        neg ax
.number:
        call forktest_put_number
        pop ax
        test ax, ax
        jns .done
        call forktest_put_message
.done:  ret

; forktest_put_message: an error's message in brackets: " (Resource temporarily unavailable)".
;   in:  AX = -errno
;   out: nothing
forktest_put_message:
        push si
        mov si, text_open_bracket
        call puts
        call put_strerror
        mov si, text_close_bracket
        call puts
        pop si
        ret

%include "user/libc/libc_shared.inc"
