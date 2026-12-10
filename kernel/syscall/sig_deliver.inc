; kernel/syscall/sig_deliver.inc: signals acted on: on the way back to ring 3, a signal's default action, a stop, or
; its handler run in the process; sigreturn (119), sigsuspend (72), pause (29).
;
; Job: the second half of signals (kernel/syscall/sys_signal.inc sends them; docs/PROCESSES.md, "Signals"). A pending
; signal that is not blocked is ACTED ON when the process is about to return to ring 3: after every system call, and
; when the timer's interrupt (or the mouse's) comes while it runs at ring 3 (proc_user_return), and after a fault the
; program has a handler for (kernel/pm/idt.inc). So a program in a loop that makes no system call is still reached
; within a tick (this is how Ctrl+C stops it). The ACTIONS:
;   - SIG_DFL: the process ENDS (proc_exit; its wait status is the signal's number, and the shell shows 128 + n as
;     $?), or STOPS (SIGSTOP, SIGTSTP, SIGTTIN, SIGTTOU: proc_stop), or nothing happens (SIGCHLD, SIGCONT, SIGURG,
;     SIGWINCH, which are not even made pending);
;   - a HANDLER: the kernel writes a FRAME (sigframe_t) on the program's stack and returns to ring 3 at its start.
;
; THE FRAME, as Linux's i386 does it, in 16 bits. Linux keeps the interrupted registers in the frame (the kernel has
; them all in one place); here the timer's, the mouse's and a system call's ways into the kernel leave them in
; different places, so the kernel saves only what it changes (IP, CS, FLAGS, SP, and the blocked mask) and the frame
; starts with a few bytes of CODE that save and restore the rest. Decided 2026-12-10: the code is the kernel's own
; (sig_code), copied into each frame, as Linux's early i386 put its sigreturn call on the stack: a program's code and
; data selectors cover the same memory (kernel/proc/proc.inc), so the stack's bytes can be run, and no C library has
; to give a "restorer". (Not in a program of two segments, whose code selector covers its code alone: it may have no
; handlers, sig_handler_check in kernel/syscall/sys_signal.inc, until it needs them and gives a restorer.) The process returns to ring 3 with IP = SP = the frame's start; the code there:
;       PUSHA, PUSH DS, PUSH ES; DS = ES = SS (the program's data);
;       call the handler (near: the program's code) with the signal in AX and on the stack (C's two conventions:
;       Watcom's registers and cdecl's stack), and the FPU's status word for SIGFPE in DX and on the stack after it;
;       POP ES, POP DS, POPA; PUSH AX; AX = SYS_sigreturn; INT 80h.
; sigreturn finds the saved AX at SP and the frame above it: it gives back the interrupted IP, CS (checked: a code
; segment of ring 3), the flags (only the arithmetic ones and DF from the frame) and SP past the frame, the blocked
; mask the frame kept, and AX as its result. The handler runs with its signal blocked (unless SA_NODEFER) and its
; sa_mask; SA_RESETHAND gives SIG_DFL back once it is taken. A frame that does not fit the stack ends the process with
; SIGSEGV.
;
; A CALL THAT A SIGNAL INTERRUPTED (it returned -EINTR) STARTS AGAIN, as Linux's do, when the signal stopped the
; process (it then goes on after SIGCONT), or when its handler has SA_RESTART: the return address is moved back over
; the INT 80h (2 bytes) and AX is the call's number again (syscall_restart, kernel/syscall/syscall.inc). With any
; other handler it returns -EINTR. pause and sigsuspend never start again; nanosleep starts again with its whole time.
;
; A STOPPED process (proc_stop) is PROC_STOPPED: its parent is told (SIGCHLD, unless SA_NOCLDSTOP, and a wait4 with
; WUNTRACED sees it once), and it sleeps in proc_stop until SIGCONT or SIGKILL makes it runnable
; (proc_signal_post). Taking SIGINT, SIGQUIT or SIGTSTP also takes the terminal's pending character, which shows
; "^C", "^\" (1Ch) or "^Z" where it was typed (kernel/syscall/sys_tty.inc).

        SYSCALL SYS_sigreturn,  sys_sigreturn
        SYSCALL SYS_sigsuspend, sys_sigsuspend
        SYSCALL SYS_pause,      sys_pause

SIG_CODE_SIZE       equ 34              ; sig_code's bytes (checked where it is assembled)
SIG_PUSHED          equ 20              ; what sig_code pushes before it reads the frame: PUSHA, DS, ES
SIG_USER_FLAGS      equ 0x0CD5          ; the flags sigreturn takes from the frame: OF, DF, SF, ZF, AF, PF, CF
FLAGS_TF            equ 0x0100
FLAGS_DF            equ 0x0400
IRET_FRAME          equ 10              ; the IP, CS, FLAGS, SP and SS of an entry from ring 3, under the kernel stack's top
PR_AX               equ 18              ; proc_return's frame: the caller's AX, from BP (the local, ES, then PUSHA's)
CHAN_SIGNAL         equ 4               ; pause's and sigsuspend's channel: nothing wakes it but a signal

; A handler's frame on the program's stack, lowest address first (the file's header).
struc sigframe_t
    .code       resb SIG_CODE_SIZE      ; sig_code, run first
    .sig        resw 1                  ; the signal
    .handler    resw 1                  ; its handler
    .info       resw 1                  ; SIGFPE: the FPU's status word (0 for a divide error and other signals)
    .mask       resd 1                  ; the blocked mask to give back
    .ip         resw 1                  ; where the program was interrupted
    .cs         resw 1
    .flags      resw 1
endstruc

        section .rodata
; The frame's code (the file's header), run at ring 3 with SP and IP at the frame's start.
sig_code:
        pusha
        push ds
        push es
        mov bp, sp
        push ss
        pop ds
        push ss
        pop es
        push word [bp + SIG_PUSHED + sigframe_t.info]   ; cdecl's second argument
        mov ax, [bp + SIG_PUSHED + sigframe_t.sig]
        mov dx, [bp + SIG_PUSHED + sigframe_t.info]
        push ax                                         ; and its first
        call [bp + SIG_PUSHED + sigframe_t.handler]
        add sp, 4
        pop es
        pop ds
        popa
        push ax
        mov ax, SYS_sigreturn
        int SYSCALL_VECTOR
        times SIG_CODE_SIZE - ($ - sig_code) db 0       ; (an error when the code is longer)

        section .bss
sig_saved_ax        resw 1              ; sigreturn reads the saved AX and the frame together:
sig_frame           resb sigframe_t_size    ; the frame, built or read here

        section .text

; proc_user_return: the timer's (and the mouse's) user hook (kernel/drivers/pit.inc): no system call is under way, so
; none starts again; then proc_return.
;   in:  nothing (on the running process's kernel stack, DS = the kernel's segment)
;   out: nothing; every register kept (when the process goes on)
proc_user_return:
        mov word [syscall_restart], 0
; proc_return: what happens just before a return to ring 3: the kernel's step runs (the keys typed meanwhile); when
; the quantum is used up, the others run first; then the pending signals are acted on (the file's header), until
; none is left or a handler's frame is made.
;   in:  syscall_restart = the call to start again if it was interrupted, or 0
;   out: nothing; every register kept (but AX when a call starts again)
proc_return:
        pushf
        pusha
        push es
        push ds
        pop es
        cld
        push 0                          ; [BP]: 1 once a stop was taken
        mov bp, sp
        call tty_step                   ; the keys, the windows' shells (kernel/syscall/tty_session.inc)
        cmp byte [sched_need_resched], 0
        je .signals
        call sched_yield
.signals:
        call proc_signal_take           ; AL = the signal to act on
        jc .none
        call proc_signal_act
        jnc .signals
        jmp .done                       ; a handler's frame: the rest wait until it returns
.none:  cmp byte [bp], 0
        je .done
        call proc_restart               ; stopped and gone on: the call it was in starts again
.done:  mov bx, [proc_current]
        test byte [bx + proc_t.flags], PROC_SUSPENDED
        jz .out
        call proc_unsuspend             ; sigsuspend's mask, when no handler has taken it over
.out:   pop ax
        pop es
        popa
        popf
        ret

; proc_signal_act: act on a signal taken off the running process's pending mask: its default action, or its handler.
;   in:  AL = the signal, BP = proc_return's frame
;   out: CF set when a handler's frame was made; CF clear when the process goes on (or the signal is ignored);
;        does not return when the process ends
proc_signal_act:
        pusha
        mov bx, [proc_current]
        call proc_signal_handler        ; CX = the handler, SI = the action
        call proc_signal_bit
        test [bx + proc_t.ignored + di], dl
        jnz .nothing                    ; ignored since it was sent
        cmp cx, SIG_IGN
        jbe .default
        call proc_signal_char
        call proc_signal_frame
        popa
        stc
        ret
.default:
        cmp al, SIGSTOP
        jb .end
        cmp al, SIGTTOU
        ja .end
        call proc_signal_char           ; (Ctrl+Z: "^Z")
        call proc_stop
        mov byte [bp], 1
.nothing:
        popa
        clc
        ret
.end:   call proc_signal_char
        xor ah, ah                      ; the wait status: the signal's number
        jmp proc_exit

; proc_signal_char: a signal the terminal sends (SIGINT, SIGQUIT, SIGTSTP) takes the character pending at the
; process's own terminal: it is shown there ("^C").
;   in:  AL = the signal
;   out: nothing
proc_signal_char:
        cmp al, SIGINT
        je .take
        cmp al, SIGQUIT
        je .take
        cmp al, SIGTSTP
        jne .done
.take:  call tty_intr_take_own
.done:  ret

; proc_stop: stop the running process for a signal: tell its parent, and sleep until SIGCONT or SIGKILL.
;   in:  BX = its entry, AL = the signal
;   out: nothing (once it goes on)
proc_stop:
        push ax
        mov ah, al
        mov al, WAIT_STOPPED            ; the wait status of a stop: the signal << 8 | 7Fh
        pushf
        cli
        mov [bx + proc_t.status], ax
        or byte [bx + proc_t.flags], PROC_STOP_NEWS
        mov byte [bx + proc_t.state], PROC_STOPPED
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        mov ah, 1
        call proc_signal_parent         ; SIGCHLD, and a parent in wait4 wakes
        call sched_switch               ; a stopped process is not chosen until it is RUNNABLE again
        and byte [bx + proc_t.flags], ~PROC_STOP_NEWS & 0xFF    ; a stop not yet reported is old news now
        call proc_changed
        popf
        pop ax
        ret

; proc_restart: make the system call that returned -EINTR start again (the file's header), once.
;   in:  BP = proc_return's frame; syscall_restart
;   out: nothing
proc_restart:
        push ax
        push bx
        push es
        mov ax, [syscall_restart]
        test ax, ax
        jz .done
        mov [bp + PR_AX], ax            ; (BP addresses the kernel stack, through SS)
        mov bx, [proc_current]
        mov bx, [bx + proc_t.kstack_top]
        push SEL_PROC
        pop es
        sub word [es:bx - IRET_FRAME], 2        ; back over the INT 80h
        mov word [syscall_restart], 0
.done:  pop es
        pop bx
        pop ax
        ret

; proc_unsuspend: sigsuspend is over without a handler taking its mask over: the mask before it comes back.
;   in:  BX = the running process's entry
;   out: nothing
proc_unsuspend:
        push ax
        push si
        push es
        push SEL_PROC
        pop es
        mov si, [bx + proc_t.ctx]
        mov ax, [es:si + PROC_SIG_SAVED]
        mov [bx + proc_t.blocked], ax
        mov ax, [es:si + PROC_SIG_SAVED + 2]
        mov [bx + proc_t.blocked + 2], ax
        and byte [bx + proc_t.flags], ~PROC_SUSPENDED & 0xFF
        pop es
        pop si
        pop ax
        ret

; proc_signal_frame: make a handler's frame on the running process's stack and send the process into it (the file's
; header); a frame that does not fit ends the process with SIGSEGV.
;   in:  BX = the entry, AL = the signal, CX = the handler, SI = its action (in the process area), BP = proc_return's
;   out: nothing
proc_signal_frame:
        pusha
        push es
        push SEL_PROC
        pop es
        cmp word [syscall_restart], 0
        je .build
        test byte [es:si + sigact_k_t.flags + 1], SA_RESTART >> 24
        jz .interrupted
        call proc_restart
.interrupted:
        mov word [syscall_restart], 0
.build: xor ah, ah
        mov [sig_frame + sigframe_t.sig], ax
        mov [sig_frame + sigframe_t.handler], cx
        mov di, [bx + proc_t.ctx]
        xor dx, dx
        cmp al, SIGFPE
        jne .info
        mov dx, [es:di + PROC_SIG_INFO]
.info:  mov [sig_frame + sigframe_t.info], dx
        mov ax, [bx + proc_t.blocked]   ; the mask to give back: the blocked one,
        mov dx, [bx + proc_t.blocked + 2]
        test byte [bx + proc_t.flags], PROC_SUSPENDED
        jz .mask
        mov ax, [es:di + PROC_SIG_SAVED]        ; or the one sigsuspend replaced
        mov dx, [es:di + PROC_SIG_SAVED + 2]
        and byte [bx + proc_t.flags], ~PROC_SUSPENDED & 0xFF
.mask:  mov [sig_frame + sigframe_t.mask], ax
        mov [sig_frame + sigframe_t.mask + 2], dx
        mov di, [bx + proc_t.kstack_top]        ; the frame IRET returns to ring 3 with
        mov ax, [es:di - IRET_FRAME]
        mov [sig_frame + sigframe_t.ip], ax
        mov ax, [es:di - IRET_FRAME + 2]
        mov [sig_frame + sigframe_t.cs], ax
        mov ax, [es:di - IRET_FRAME + 4]
        mov [sig_frame + sigframe_t.flags], ax
        cmp word [es:di - 2], SEL_UDATA3
        jne .bad                        ; not on its own stack
        mov dx, [es:di - 4]
        sub dx, sigframe_t_size         ; DX = the frame's place
        jc .bad
        push es
        push si
        push di
        push ds
        pop es
        mov si, sig_code
        mov di, sig_frame
        mov cx, SIG_CODE_SIZE
        rep movsb
        mov word [syscall_user_ds], SEL_UDATA3  ; (no call is under way any more: copy_to_user's segment)
        mov word [syscall_faulted], 0
        mov si, sig_frame
        mov di, dx
        mov cx, sigframe_t_size
        call copy_to_user
        pop di
        pop si
        pop es
        cmp word [syscall_faulted], 0
        jne .bad
        mov [es:di - IRET_FRAME], dx    ; IP and SP: the frame's start
        mov word [es:di - IRET_FRAME + 2], SEL_UCODE3
        and word [es:di - IRET_FRAME + 4], ~(FLAGS_DF | FLAGS_TF) & 0xFFFF
        or word [es:di - IRET_FRAME + 4], FLAGS_IF
        mov [es:di - 4], dx
        mov ax, [es:si + sigact_k_t.mask]       ; blocked while it runs: its mask,
        or [bx + proc_t.blocked], ax
        mov ax, [es:si + sigact_k_t.mask + 2]
        or [bx + proc_t.blocked + 2], ax
        mov al, [sig_frame + sigframe_t.sig]
        test byte [es:si + sigact_k_t.flags + 1], SA_NODEFER >> 24
        jnz .reset
        call proc_signal_bit            ; and the signal itself
        or [bx + proc_t.blocked + di], dl
.reset: test byte [es:si + sigact_k_t.flags + 1], SA_RESETHAND >> 24
        jz .done
        xor cx, cx
        call proc_signal_set            ; taken once: SIG_DFL again
.done:  pop es
        popa
        ret
.bad:   mov ax, SIGSEGV
        jmp proc_exit

; sys_sigreturn: the end of a handler's frame (sig_code's INT 80h): give the interrupted program back its state.
;   in:  the user frame's SP = the saved AX, with the frame above it
;   out: CF clear and AX = the saved AX; does not return (the process ends with SIGSEGV) when the frame is not one
sys_sigreturn:
        push es
        push SEL_PROC
        pop es
        mov di, [syscall_user_sp]       ; the user frame (kernel/syscall/syscall.inc)
        mov si, [es:di + user_frame_t.sp]
        mov ax, [es:di + user_frame_t.ss]
        pop es
        mov [syscall_user_ds], ax       ; read through the stack's segment: DS was the interrupted code's
        mov di, sig_saved_ax
        mov cx, sigframe_t_size + 2
        call copy_from_user
        cmp word [syscall_faulted], 0
        jne .bad
        mov ax, [sig_frame + sigframe_t.cs]
        mov dl, al
        and dl, RPL3
        cmp dl, RPL3
        jne .bad
        lar dx, ax                      ; DH = its access byte: present, DPL 3, code
        jnz .bad
        and dh, 0xF8
        cmp dh, 0xF8
        jne .bad
        mov word [syscall_faulted], 0
        push es
        push SEL_PROC
        pop es
        mov di, [syscall_user_sp]
        mov [es:di + user_frame_t.cs], ax
        mov ax, [sig_frame + sigframe_t.ip]
        mov [es:di + user_frame_t.ip], ax
        mov ax, [sig_frame + sigframe_t.flags]
        and ax, SIG_USER_FLAGS
        and word [es:di + user_frame_t.flags], ~SIG_USER_FLAGS & 0xFFFF
        or [es:di + user_frame_t.flags], ax
        add si, sigframe_t_size + 2
        mov [es:di + user_frame_t.sp], si
        pop es
        mov bx, [proc_current]
        mov ax, [sig_frame + sigframe_t.mask]
        and ax, ~SIG_UNCAUGHT & 0xFFFF
        mov [bx + proc_t.blocked], ax
        mov ax, [sig_frame + sigframe_t.mask + 2]
        and ax, ~(SIG_UNCAUGHT >> 16) & 0xFFFF
        mov [bx + proc_t.blocked + 2], ax
        mov ax, [sig_saved_ax]
        clc
        ret
.bad:   mov ax, SIGSEGV
        jmp proc_exit

; sys_sigsuspend: sigsuspend(mask): block what the mask says and wait for a signal; the mask before comes back when
; the handler returns (or at once, when no handler runs).
;   in:  BX = the mask's address (4 bytes)
;   out: CF set and AX = EINTR
sys_sigsuspend:
        mov si, bx
        mov di, sig_act                 ; (kernel/syscall/sys_signal.inc's buffer)
        mov cx, 4
        call copy_from_user
        jc sys_pause.done               ; a bad pointer: no wait (the call gives -EFAULT)
        mov bx, [proc_current]
        mov di, [bx + proc_t.ctx]
        push es
        push SEL_PROC
        pop es
        mov ax, [bx + proc_t.blocked]
        mov [es:di + PROC_SIG_SAVED], ax
        mov ax, [bx + proc_t.blocked + 2]
        mov [es:di + PROC_SIG_SAVED + 2], ax
        pop es
        or byte [bx + proc_t.flags], PROC_SUSPENDED
        mov ax, [sig_act]
        and ax, ~SIG_UNCAUGHT & 0xFFFF
        mov [bx + proc_t.blocked], ax
        mov ax, [sig_act + 2]
        and ax, ~(SIG_UNCAUGHT >> 16) & 0xFFFF
        mov [bx + proc_t.blocked + 2], ax
; sys_pause: pause(): wait for a signal.
;   in:  nothing
;   out: CF set and AX = EINTR
sys_pause:
        cli
        call proc_signalled
        jc .done
        mov ax, CHAN_SIGNAL
        call proc_sleep
        jmp sys_pause
.done:  sti
        mov ax, EINTR
        stc
        ret
