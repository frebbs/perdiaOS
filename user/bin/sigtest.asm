; user/bin/sigtest.asm: /bin/sigtest: signals' handlers, masks, restarts, stops and the faults, from a program.
;
; Job: test the kernel's signals (docs/PROCESSES.md, "Signals"; kernel/syscall/sys_signal.inc and sig_deliver.inc)
; and close-on-exec (kernel/fs/files.inc), as the sig.* tests of the short check read it. Each check prints a line
; that says what it saw; a check that fails prints "sigtest: FAILED: <check>" and the program exits 1; at the end
; "sigtest: ok".
;   sigtest           handler: SIGUSR1 sent to itself runs its handler, which gets the signal in AX and on the
;                       stack; the registers the program had are all there after it (the frame's own code saves
;                       them, and sigreturn gives IP, the flags and SP back);
;                     mask: a blocked SIGUSR1 stays pending (sigpending says so) and runs when it is unblocked;
;                     timer: a child sends SIGUSR2 while the program loops with no system call: the handler runs
;                       from the timer's interrupt, and the loop's registers are kept;
;                     restart: a read of a pipe that a signal interrupts gives -EINTR, or starts again under
;                       SA_RESTART and gets the bytes written after it;
;                     nanosleep: a sleep cut short by a handler gives -EINTR and the time left in rem;
;                     sigchld: a child's end sends SIGCHLD to its handler;
;                     stop: a child stopped with SIGSTOP is seen by wait4 with WUNTRACED (status 137Fh), goes on
;                       with SIGCONT, and is ended by SIGTERM;
;                     faults: a divide by zero and a protection fault go to handlers for SIGFPE and SIGSEGV (each in
;                       a child, which the handler ends with an exit code), and SIGKILL cannot be caught;
;                     fpu: with a coprocessor, an error it reports goes to a SIGFPE handler with its status word in
;                       DX, and is thrown away (the program goes on) under SIG_IGN;
;                     cloexec: O_CLOEXEC and fcntl's F_GETFD and F_SETFD; execve closes the descriptor ("sigtest
;                       fd N", run by execve, says whether descriptor N is open);
;                     sessions: setsid makes a session (getsid), a second one is refused; TIOCSCTTY is refused to
;                       a process that is not a session's leader.
;   sigtest orphan    forks a child that ends a second later and exits at once: the child is init's to collect
;                     (the shell, on SIGCHLD); the child says "sigtest: orphan ends" before it ends.
;   sigtest fd 9      exits 1 when descriptor 9 is open, 0 when it is closed.

SIGTEST_PAUSE_NS    equ 200000000       ; a fifth of a second
SIGTEST_EXIT_FPE    equ 42              ; the exit codes the fault handlers end their children with
SIGTEST_EXIT_SEGV   equ 43
SIGTEST_EXIT_FPU    equ 44
FPU_CW_UNMASK_ZERO  equ 0x037B          ; the control word: all exceptions masked but zero divide (bit 2 clear)
WAIT_EXIT_SHIFT     equ 8
SIGTEST_FD          equ 9               ; the descriptor dup2 makes for the close-on-exec check
REG_MAGIC           equ 0x5A3C          ; a value the registers hold across a signal

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC nanosleep, getpid, fork, execve, _exit, wait4, kill, signal, sigaction, sigprocmask, setsid, \
                    fcntl, open, close, read, write, ioctl, puts, put_newline, put_udec32, str_match_word, \
                    sysinfo

        section .rodata
path_self           db "/bin/sigtest", 0
path_tty            db "/dev/tty", 0
arg0                db "sigtest", 0
arg_fd              db "fd", 0
arg_orphan          db "orphan", 0
arg_nine            db "9", 0
text_handler        db "sigtest: handler ran for signal ", 0
text_regs           db "sigtest: registers kept across the handler", 13, 10, 0
text_mask           db "sigtest: blocked SIGUSR1 pending, then delivered", 13, 10, 0
text_timer          db "sigtest: SIGUSR2 taken from the timer, loop registers kept", 13, 10, 0
text_eintr          db "sigtest: read interrupted: -4", 13, 10, 0
text_restart        db "sigtest: read started again under SA_RESTART: ", 0
text_sigchld        db "sigtest: SIGCHLD for a child's end", 13, 10, 0
text_stop           db "sigtest: stopped (wait4: ", 0
text_stop_end       db "), continued, then ended by signal ", 0
text_fpe            db "sigtest: divide by zero to the SIGFPE handler: exit ", 0
text_segv           db "sigtest: protection fault to the SIGSEGV handler: exit ", 0
text_kill           db "sigtest: SIGKILL cannot be caught: -22", 13, 10, 0
text_fpu            db "sigtest: FPU error to the SIGFPE handler: exit ", 0
text_fpu_ign        db "sigtest: FPU error under SIG_IGN: the program goes on", 13, 10, 0
text_no_fpu         db "sigtest: no FPU", 13, 10, 0
text_cloexec        db "sigtest: FD_CLOEXEC set and cleared; execve closed it: exit ", 0
text_sessions       db "sigtest: setsid made a session, a second is refused, TIOCSCTTY refused", 13, 10, 0
text_orphan         db "sigtest: orphan ends", 13, 10, 0
text_ok             db "sigtest: ok", 13, 10, 0
text_failed         db "sigtest: FAILED: ", 0
check_handler       db "handler", 0
check_regs          db "registers", 0
check_mask          db "mask", 0
check_timer         db "timer", 0
check_restart       db "restart", 0
check_sigchld       db "sigchld", 0
check_sleep         db "nanosleep", 0
text_sleep          db "sigtest: nanosleep cut short: -4, seconds left: ", 0
check_stop          db "stop", 0
check_faults        db "faults", 0
check_fpu           db "fpu", 0
check_cloexec       db "cloexec", 0
check_sessions      db "sessions", 0
restart_bytes       db "late", 0

        section .data
fd_argv             dw arg0, arg_fd, arg_nine, 0
no_strings          dw 0
pause_time          dd 0, SIGTEST_PAUSE_NS
long_time           dd 2, 0             ; nanosleep's two seconds
; Two sigaction_t: a handler with no flags, and one with SA_RESTART.
act_plain           dw sig_handler, 0
                    dd 0, 0, 0
act_restart         dw sig_handler, 0
                    dd 0, SA_RESTART, 0
mask_usr1           dd 1 << SIGUSR1
act_exit_fpe        dw exit_fpe, 0      ; the fault handlers' sigaction_t
                    dd 0, 0, 0
act_exit_segv       dw exit_segv, 0
                    dd 0, 0, 0
act_exit_fpu        dw exit_fpu, 0
                    dd 0, 0, 0

        section .bss
sig_seen            resw 1              ; the last signal a handler got (AX)
sig_stack_arg       resw 1              ; and the one on its stack
sig_count           resw 1              ; how many times a handler ran
sig_info            resw 1              ; DX: the FPU's status for SIGFPE
saved_regs          resw 6
wait_status         resw 2
pending_set         resd 1
pipe_fds            resw 4
read_buffer         resb 8
sinfo               resb sysinfo_t_size
fpu_cw              resw 1
parent_pid          resw 1
time_left           resb timespec_t_size

        section .text

; main: the checks (the file's header), or one of the other modes its first argument names.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status
main:
        cmp cx, 2
        jb checks
        mov si, [si + 2]
        mov di, arg_orphan
        call str_match_word
        jnc orphan
        mov di, arg_fd
        call str_match_word
        jnc fd_check
checks: call check_handler_run
        call check_mask_run
        call check_timer_run
        call check_restart_run
        call check_sleep_run
        call check_sigchld_run
        call check_stop_run
        call check_faults_run
        call check_fpu_run
        call check_cloexec_run
        call check_sessions_run
        mov si, text_ok
        call puts
        xor ax, ax
        ret

; failed: say which check failed, and exit 1. Does not return.
;   in:  SI = the check's name
failed: push si
        mov si, text_failed
        call puts
        pop si
        call puts
        call put_newline
        mov bx, 1
        call _exit

; sig_handler: the checks' handler: keep the signal (AX, and the stack's first argument) and DX, count the call.
;   in:  AX = the signal, DX = the information (SIGFPE: the FPU's status); [SP + 2] = the signal (cdecl)
;   out: nothing (any register may change)
sig_handler:
        mov [sig_seen], ax
        mov bx, sp
        mov bx, [bx + 2]
        mov [sig_stack_arg], bx
        mov [sig_info], dx
        inc word [sig_count]
        mov ax, 0xFFFF                  ; (the program must not see these)
        mov bx, ax
        mov cx, ax
        mov dx, ax
        mov si, ax
        mov di, ax
        mov bp, ax
        ret

; set_action: sigaction(sig, act, 0).
;   in:  BX = the signal, CX = the sigaction_t
;   out: CF set on failure
set_action:
        xor dx, dx
        jmp sigaction

; check_handler_run: SIGUSR1 to itself runs the handler; every register but AX is as it was.
;   in:  nothing
;   out: nothing
check_handler_run:
        mov bx, SIGUSR1
        mov cx, act_plain
        call set_action
        mov si, check_handler
        jc failed
        mov word [sig_count], 0
        call getpid
        mov bx, ax
        mov cx, SIGUSR1
        mov dx, REG_MAGIC               ; registers the handler changes, the program must find again
        mov si, REG_MAGIC + 1
        mov di, REG_MAGIC + 2
        mov bp, REG_MAGIC + 3
        mov ax, SYS_kill
        int SYSCALL_VECTOR
        cmp dx, REG_MAGIC
        jne .regs
        cmp si, REG_MAGIC + 1
        jne .regs
        cmp di, REG_MAGIC + 2
        jne .regs
        cmp bp, REG_MAGIC + 3
        jne .regs
        cmp cx, SIGUSR1
        jne .regs
        mov si, check_handler
        cmp word [sig_count], 1
        jne failed
        cmp word [sig_seen], SIGUSR1
        jne failed
        cmp word [sig_stack_arg], SIGUSR1
        jne failed
        mov si, text_handler
        call puts
        mov ax, [sig_seen]
        call put_number
        call put_newline
        mov si, text_regs
        jmp puts
.regs:  mov si, check_regs
        jmp failed

; check_mask_run: a blocked SIGUSR1 stays pending, and runs once unblocked.
;   in:  nothing
;   out: nothing
check_mask_run:
        mov word [sig_count], 0
        mov bx, SIG_BLOCK
        mov cx, mask_usr1
        xor dx, dx
        call sigprocmask
        call getpid
        mov bx, ax
        mov cx, SIGUSR1
        call kill
        mov si, check_mask
        cmp word [sig_count], 0
        jne failed
        mov bx, pending_set
        mov ax, SYS_sigpending
        int SYSCALL_VECTOR
        test word [pending_set], 1 << SIGUSR1
        jz failed
        mov bx, SIG_UNBLOCK
        mov cx, mask_usr1
        xor dx, dx
        call sigprocmask
        cmp word [sig_count], 1
        jne failed
        mov si, text_mask
        jmp puts

; check_timer_run: a child sends SIGUSR2 while this process loops without system calls: the handler runs from the
; timer's interrupt, and the loop's registers are kept.
;   in:  nothing
;   out: nothing
check_timer_run:
        mov bx, SIGUSR2
        mov cx, act_plain
        call set_action
        mov word [sig_count], 0
        call getpid
        mov [parent_pid], ax
        call fork
        mov si, check_timer
        jc failed
        test ax, ax
        jnz .loop_start
        call pause_once                 ; the child: let the parent loop, then signal it
        mov bx, [parent_pid]
        mov cx, SIGUSR2
        call kill
        xor bx, bx
        call _exit
.loop_start:
        mov bx, REG_MAGIC
        mov cx, REG_MAGIC + 1
        mov dx, REG_MAGIC + 2
        mov si, REG_MAGIC + 3
        mov di, REG_MAGIC + 4
        mov bp, REG_MAGIC + 5
.spin:  cmp word [sig_count], 0         ; no system call in the loop
        je .spin
        cmp bx, REG_MAGIC
        jne .bad
        cmp cx, REG_MAGIC + 1
        jne .bad
        cmp dx, REG_MAGIC + 2
        jne .bad
        cmp si, REG_MAGIC + 3
        jne .bad
        cmp di, REG_MAGIC + 4
        jne .bad
        cmp bp, REG_MAGIC + 5
        jne .bad
        cmp word [sig_seen], SIGUSR2
        jne .bad
        call reap
        mov si, text_timer
        jmp puts
.bad:   mov si, check_timer
        jmp failed

; check_restart_run: a read of an empty pipe, interrupted by SIGUSR1 from a child: -EINTR with a plain handler; with
; SA_RESTART the read starts again and gets the bytes the child writes after the signal.
;   in:  nothing
;   out: nothing
check_restart_run:
        mov bx, SIGUSR1
        mov cx, act_plain
        call set_action
        call restart_round              ; AX = the read's result
        mov si, check_restart
        cmp ax, -EINTR
        jne failed
        mov si, text_eintr
        call puts
        mov bx, SIGUSR1
        mov cx, act_restart
        call set_action
        call restart_round
        mov si, check_restart
        cmp ax, 4
        jne failed
        mov si, text_restart
        call puts
        mov byte [read_buffer + 4], 0
        mov si, read_buffer
        call puts
        jmp put_newline

; restart_round: a pipe, a child that signals this process and then writes "late" into the pipe, and a read of it.
;   out: AX = the read's result
;   in:  nothing
restart_round:
        mov bx, pipe_fds
        mov ax, SYS_pipe
        int SYSCALL_VECTOR
        call getpid
        mov [parent_pid], ax
        call fork
        test ax, ax
        jnz .parent
        call pause_once
        mov bx, [parent_pid]
        mov cx, SIGUSR1
        call kill
        call pause_once
        mov bx, [pipe_fds + 4]
        mov cx, restart_bytes
        mov dx, 4
        call write
        xor bx, bx
        call _exit
.parent:
        mov bx, [pipe_fds]
        mov cx, read_buffer
        mov dx, 4
        call read
        push ax
        call reap
        mov bx, [pipe_fds]
        call close
        mov bx, [pipe_fds + 4]
        call close
        pop ax
        ret

; check_sleep_run: nanosleep(2 s) cut short by SIGUSR1 (a plain handler) after a fifth of a second: -EINTR, and the
; time left (1 s and some) in rem.
;   in:  nothing
;   out: nothing
check_sleep_run:
        mov bx, SIGUSR1
        mov cx, act_plain
        call set_action
        call getpid
        mov [parent_pid], ax
        call fork
        test ax, ax
        jnz .parent
        call pause_once
        mov bx, [parent_pid]
        mov cx, SIGUSR1
        call kill
        xor bx, bx
        call _exit
.parent:
        mov bx, long_time
        mov cx, time_left
        call nanosleep
        push ax
        call reap
        pop ax
        mov si, check_sleep
        cmp ax, -EINTR
        jne failed
        cmp word [time_left + timespec_t.tv_sec], 1
        jne failed
        mov si, text_sleep
        call puts
        mov ax, [time_left + timespec_t.tv_sec]
        call put_number
        jmp put_newline

; check_sigchld_run: a child's end runs SIGCHLD's handler.
;   in:  nothing
;   out: nothing
check_sigchld_run:
        mov bx, SIGCHLD
        mov cx, act_restart
        call set_action
        mov word [sig_count], 0
        call fork
        test ax, ax
        jnz .parent
        xor bx, bx
        call _exit
.parent:
        call reap
        mov si, check_sigchld
        cmp word [sig_count], 1
        jne failed
        cmp word [sig_seen], SIGCHLD
        jne failed
        mov bx, SIGCHLD
        mov cx, SIG_DFL
        call signal
        mov si, text_sigchld
        jmp puts

; check_stop_run: a child stopped by SIGSTOP (wait4 with WUNTRACED sees it), continued, then ended by SIGTERM.
;   in:  nothing
;   out: nothing
check_stop_run:
        call fork
        test ax, ax
        jnz .parent
.child: call pause_once                 ; (sleeps and wakes: a stop takes it between)
        jmp .child
.parent:
        mov di, ax                      ; DI = the child
        mov bx, di
        mov cx, SIGSTOP
        call kill
        mov bx, di
        mov cx, wait_status
        mov dx, WUNTRACED
        xor si, si
        call wait4
        mov si, check_stop
        cmp ax, di
        jne failed
        cmp word [wait_status], SIGSTOP << 8 | WAIT_STOPPED
        jne failed
        mov si, text_stop
        call puts
        mov ax, [wait_status]
        call put_number
        mov bx, di
        mov cx, SIGCONT
        call kill
        mov bx, di
        mov cx, SIGTERM
        call kill
        call reap
        mov si, text_stop_end
        call puts
        mov ax, [wait_status]
        call put_number
        jmp put_newline

; check_faults_run: a divide by zero and a protection fault, each in a child whose handler exits with a code; and
; sigaction refuses SIGKILL.
;   in:  nothing
;   out: nothing
check_faults_run:
        call fork
        test ax, ax
        jnz .fpe_parent
        mov bx, SIGFPE
        mov cx, act_exit_fpe
        call set_action
        xor ax, ax
        xor dx, dx
        xor cx, cx
        div cx                          ; #DE
        xor bx, bx
        call _exit
.fpe_parent:
        call reap
        mov si, text_fpe
        mov cx, SIGTEST_EXIT_FPE
        call say_exit
        call fork
        test ax, ax
        jnz .segv_parent
        mov bx, SIGSEGV
        mov cx, act_exit_segv
        call set_action
        mov ax, 0xFFFF
        mov es, ax                      ; a selector past the LDT's end: #GP (QEMU checks a selector, not a limit)
        xor bx, bx
        call _exit
.segv_parent:
        call reap
        mov si, text_segv
        mov cx, SIGTEST_EXIT_SEGV
        call say_exit
        mov bx, SIGKILL
        mov cx, act_plain
        call set_action
        mov si, check_faults
        cmp ax, -EINVAL
        jne failed
        mov si, text_kill
        jmp puts

; say_exit: the last child's exit code must be CX: say it after the text, or fail.
;   in:  SI = the text, CX = the code wanted
;   out: nothing
say_exit:
        mov ax, [wait_status]
        test al, al
        jnz .bad
        mov al, ah
        xor ah, ah
        cmp ax, cx
        jne .bad
        call puts
        call put_number
        jmp put_newline
.bad:   mov si, check_faults
        jmp failed

; exit_fpe: SIGFPE's handler for the divide error: exit SIGTEST_EXIT_FPE (back at the instruction, it would fault
; again). Does not return.
;   in:  AX = the signal
exit_fpe:
        mov bx, SIGTEST_EXIT_FPE
        call _exit

; exit_segv: SIGSEGV's handler: end the process with SIGTEST_EXIT_SEGV. Does not return.
;   in:  AX = the signal
exit_segv:
        mov bx, SIGTEST_EXIT_SEGV
        call _exit

; exit_fpu: SIGFPE's handler for the FPU's error: exit SIGTEST_EXIT_FPU (with the status word's zero divide flag; one
; more without). Does not return.
;   in:  AX = the signal, DX = the FPU's status word
exit_fpu:
        mov bx, SIGTEST_EXIT_FPU        ; DX: the FPU's status word, with the zero divide's bit (2)
        test dl, 4
        jnz .end
        inc bx
.end:   call _exit

; check_fpu_run: with a 287, a zero divide it reports (its exception unmasked) goes to a SIGFPE handler with the
; status word in DX; under SIG_IGN the program goes on.
;   in:  nothing
;   out: nothing
check_fpu_run:
        mov bx, sinfo
        call sysinfo
        cmp byte [sinfo + sysinfo_t.fpu], 0
        jne .fpu
        mov si, text_no_fpu
        jmp puts
.fpu:   call fork
        test ax, ax
        jnz .parent
        mov bx, SIGFPE
        mov cx, act_exit_fpu
        call set_action
        call fpu_divide
        call pause_once                 ; (the error comes at the next FPU instruction, or its interrupt)
        call fpu_divide
        xor bx, bx
        call _exit
.parent:
        call reap
        mov si, text_fpu
        mov cx, SIGTEST_EXIT_FPU
        call say_exit
        call fork
        test ax, ax
        jnz .ignored
        mov bx, SIGFPE
        mov cx, SIG_IGN
        call signal
        call fpu_divide
        call pause_once
        call fpu_divide
        xor bx, bx
        call _exit
.ignored:
        call reap
        mov si, check_fpu
        cmp word [wait_status], 0
        jne failed
        mov si, text_fpu_ign
        jmp puts

; fpu_divide: 1 / 0 on the FPU with its zero-divide exception unmasked, and FWAIT (the error is reported). The 8087's
; instructions only (docs/CONVENTIONS.md, "Instruction set"); called only once sysinfo has said there is an FPU.
;   in:  nothing
;   out: nothing
fpu_divide:
        fninit
        mov word [fpu_cw], FPU_CW_UNMASK_ZERO
        fldcw [fpu_cw]
        fld1
        fldz
        fdivp st1, st0
        fwait
        fninit
        ret

; check_cloexec_run: O_CLOEXEC sets FD_CLOEXEC, F_SETFD clears and sets it; execve closes it: a child dups it to
; descriptor SIGTEST_FD with the flag and runs "sigtest fd 9", which must find it closed.
;   in:  nothing
;   out: nothing
check_cloexec_run:
        mov bx, path_self
        mov cx, O_RDONLY | O_CLOEXEC
        call open
        mov si, check_cloexec
        jc failed
        mov di, ax                      ; DI = the descriptor
        mov bx, di
        mov cx, F_GETFD
        call fcntl
        cmp ax, FD_CLOEXEC
        jne failed
        mov bx, di
        mov cx, F_SETFD
        xor dx, dx
        call fcntl
        mov bx, di
        mov cx, F_GETFD
        call fcntl
        test ax, ax
        jnz failed
        mov bx, di
        mov cx, F_DUPFD
        mov dx, SIGTEST_FD
        call fcntl                      ; AX = the lowest free from 9: 9
        cmp ax, SIGTEST_FD
        jne failed
        mov bx, SIGTEST_FD
        mov cx, F_SETFD
        mov dx, FD_CLOEXEC
        call fcntl
        call fork
        test ax, ax
        jnz .parent
        mov bx, path_self
        mov cx, fd_argv
        mov dx, no_strings
        call execve
        mov bx, 2
        call _exit
.parent:
        call reap
        mov bx, SIGTEST_FD
        call close
        mov bx, di
        call close
        mov si, text_cloexec
        xor cx, cx                      ; "fd 9" exits 0 when the descriptor is closed
        jmp say_exit

; check_sessions_run: in a child: TIOCSCTTY refused (not a session's leader), setsid makes a session (getsid gives
; its pid), a second setsid is refused (the leader of a group).
;   in:  nothing
;   out: nothing
check_sessions_run:
        call fork
        test ax, ax
        jnz .parent
        mov bx, path_tty
        mov cx, O_RDWR
        call open
        mov bx, ax
        mov cx, TIOCSCTTY
        xor dx, dx
        call ioctl
        mov bx, 1
        cmp ax, -EPERM
        jne .end
        call setsid
        jc .end
        mov dx, ax
        xor bx, bx
        mov ax, SYS_getsid
        int SYSCALL_VECTOR
        mov bx, 2
        cmp ax, dx
        jne .end
        call setsid
        mov bx, 3
        cmp ax, -EPERM
        jne .end
        xor bx, bx
.end:   call _exit
.parent:
        call reap
        mov si, check_sessions
        cmp word [wait_status], 0
        jne failed
        mov si, text_sessions
        jmp puts

; orphan: fork a child that waits a second, says so and ends; exit at once.
;   in:  nothing
;   out: nothing
orphan: call fork
        test ax, ax
        jnz .done
        mov cx, 5
.wait:  call pause_once
        loop .wait
        mov si, text_orphan
        call puts
.done:  xor ax, ax
        ret

; fd_check: "sigtest fd 9": is descriptor 9 open? Exit 1 if so, 0 if not.
;   in:  nothing
;   out: AX = the exit status
fd_check:
        mov bx, SIGTEST_FD
        mov cx, F_GETFD
        call fcntl
        sbb ax, ax
        inc ax                          ; 0: closed (fcntl failed: CF), 1: open
        ret

; reap: wait for any child, its status in wait_status.
;   in:  nothing
;   out: nothing
reap:   push bx
        push cx
        push dx
        push si
        mov bx, -1
        mov cx, wait_status
        xor dx, dx
        xor si, si
        call wait4
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pause_once: sleep a fifth of a second.
;   in:  nothing
;   out: nothing
pause_once:
        push ax
        push bx
        push cx
        mov bx, pause_time
        xor cx, cx
        call nanosleep
        pop cx
        pop bx
        pop ax
        ret

; put_number: AX in decimal.
;   in:  nothing
;   out: nothing
put_number:
        push cx
        push dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc_shared.inc"
