; kernel/syscall/sys_signal.inc: signals sent and their actions: kill (37), signal (48), sigaction (67), sigprocmask
; (126), sigpending (73), getsid (147), setsid (66), getpgid (132).
;
; Job: UNIX's signals (docs/PROCESSES.md, "Signals"), as Linux's i386 has them, in 16 bits. A SIGNAL is a number from
; 1 to NSIG - 1 (Linux's: SIGINT 2, SIGKILL 9, SIGCHLD 17, SIGTSTP 20 ...). Each process keeps three 32-bit masks,
; bit n for signal n: PENDING (sent, not yet acted on), BLOCKED (sigprocmask: they stay pending), IGNORED (thrown away
; when sent: the action is SIG_IGN, or SIG_DFL and the default is to ignore); and an ACTION for each signal, in the
; process area (sigact_k_t, PROC_SIG: kernel/proc/proc.inc): SIG_DFL, SIG_IGN or a HANDLER, an offset in the
; program's code, with the signals to block while it runs and SA_ flags.
; Sending one (proc_signal_post) sets its pending bit, unless it is ignored, and wakes the process if it sleeps and
; the signal is not blocked, so a system call that waits can give up (-EINTR). SIGCONT continues a stopped process
; and throws away a pending stop; a stop signal throws away a pending SIGCONT; SIGKILL wakes a stopped process to end
; it. A pending signal that is not blocked is ACTED ON on the way back to ring 3 (kernel/syscall/sig_deliver.inc):
; its default action, or its handler run in the process. SIGKILL and SIGSTOP cannot be caught, blocked or ignored.
; init (pid 1) gets only the signals it has a handler for, as Linux's init, so nothing ends it.
; Ignored signals stay ignored across fork and execve; handlers stay across fork and go back to SIG_DFL at execve;
; the blocked mask stays across both, as on UNIX.
;   kill(pid, sig): pid n > 0 the process n; 0 every process in the caller's group; -1 every process but init and
;     the caller; -n every process in group n. sig 0 sends nothing but says whether there is such a process.
;   signal(sig, handler): SIG_DFL, SIG_IGN or a handler, as Linux's own signal call: the handler is taken once
;     (SA_RESETHAND) and not blocked while it runs (SA_NODEFER); returns the action before.
;   sigaction(sig, act, oldact): Linux's struct old_sigaction (sigaction_t, kernel/syscall/calls.inc); 0 for
;     either pointer leaves it out.
;   sigprocmask(how, set, oldset): SIG_BLOCK, SIG_UNBLOCK or SIG_SETMASK with a 32-bit set; sigpending(set): the
;     signals pending and blocked.
;   SESSIONS: setsid() makes the caller (not a group's leader) the leader of a new session and a new group, with no
;     controlling terminal; getsid(pid) and getpgid(pid) (0: the caller) read them. A session's leader takes a terminal
;     with TIOCSCTTY (kernel/syscall/sys_tty.inc).
; The faults of kernel/pm/idt.inc (SIGSEGV, SIGILL, SIGFPE) go to a handler when the program has one and does not
; block the signal; otherwise they end the process at once.

        SYSCALL SYS_kill,        sys_kill
        SYSCALL SYS_signal,      sys_signal
        SYSCALL SYS_sigaction,   sys_sigaction
        SYSCALL SYS_sigprocmask, sys_sigprocmask
        SYSCALL SYS_sigpending,  sys_sigpending
        SYSCALL SYS_setsid,      sys_setsid
        SYSCALL SYS_getsid,      sys_getsid
        SYSCALL SYS_getpgid,     sys_getpgid

KILL_ALL            equ -1              ; kill's pid for "everyone but init and me"
SIG_DEFAULT_IGNORE  equ (1 << SIGCHLD) | (1 << SIGCONT) | (1 << SIGURG) | (1 << SIGWINCH)   ; SIG_DFL ignores them
SIG_STOPS           equ (1 << SIGSTOP) | (1 << SIGTSTP) | (1 << SIGTTIN) | (1 << SIGTTOU)   ; SIG_DFL stops
SIG_UNCAUGHT        equ (1 << SIGKILL) | (1 << SIGSTOP) ; never caught, blocked or ignored
SA_KEPT_LOW         equ SA_NOCLDSTOP    ; sigact_k_t.flags: the flags' high word, and this low bit in its bit 0

        section .bss
sig_act             resb sigaction_t_size   ; sigaction's and sigprocmask's structure on its way in or out
sig_old             resb sigaction_t_size

        section .text

; proc_signal_bit: where a signal's bit is in a 32-bit mask: its byte and its bit in that byte.
;   in:  AL = the signal (1 to NSIG - 1)
;   out: DI = the byte (0 to 3), DL = the bit
proc_signal_bit:
        push cx
        mov cl, al
        mov di, cx
        and di, 0x18
        shr di, 3                       ; the byte: signal / 8
        and cl, 7
        mov dl, 1
        shl dl, cl                      ; the bit: signal mod 8
        pop cx
        ret

; proc_sigact: a signal's action, in the process area (SEL_PROC).
;   in:  BX = the process's entry, AL = the signal
;   out: SI = the action's offset in the process area (a sigact_k_t)
proc_sigact:
        push ax
        xor ah, ah
        shl ax, 3                       ; (sigact_k_t_size: 8)
        add ax, [bx + proc_t.ctx]
        add ax, PROC_SIG
        mov si, ax
        pop ax
        ret

; proc_signal_handler: a signal's handler, and its flags.
;   in:  BX = the process's entry, AL = the signal
;   out: CX = the handler (SIG_DFL, SIG_IGN or an offset), SI = the action (as proc_sigact)
proc_signal_handler:
        call proc_sigact
        push es
        push SEL_PROC
        pop es
        mov cx, [es:si + sigact_k_t.handler]
        pop es
        ret

; proc_signals_reset: a process the kernel makes (init, the window server) starts with every action SIG_DFL, nothing
; pending, blocked or to close on execve.
;   in:  BX = the entry
;   out: nothing
proc_signals_reset:
        pusha
        push es
        lea di, [bx + proc_t.pending]
        mov cx, proc_t.sid - proc_t.pending
        xor al, al
        rep stosb                       ; pending, ignored, blocked
        mov word [bx + proc_t.ignored], SIG_DEFAULT_IGNORE & 0xFFFF
        mov word [bx + proc_t.ignored + 2], SIG_DEFAULT_IGNORE >> 16
        push SEL_PROC
        pop es
        mov di, [bx + proc_t.ctx]
        add di, PROC_SIG
        mov cx, NSIG * sigact_k_t_size / 2
        xor ax, ax
        rep stosw
        pop es
        popa
        ret

; proc_signals_fork: a fork's child gets a copy of its parent's (the running process's) signals' actions.
;   in:  BX = the child's entry, SI = the parent's
;   out: nothing
proc_signals_fork:
        pusha
        push ds
        push es
        mov si, [si + proc_t.ctx]
        mov di, [bx + proc_t.ctx]
        add si, PROC_SIG
        add di, PROC_SIG
        mov ax, SEL_PROC
        mov ds, ax
        mov es, ax
        mov cx, NSIG * sigact_k_t_size / 2
        rep movsw
        pop es
        pop ds
        popa
        ret

; proc_signals_exec: the running process becomes another program (execve): each handler goes back to SIG_DFL, as
; the new program has not that code; what is ignored stays ignored.
;   in:  nothing
;   out: nothing
proc_signals_exec:
        pusha
        mov bx, [proc_current]
        mov al, 1
.next:  call proc_signal_handler        ; CX = the handler, SI = the action
        cmp cx, SIG_IGN
        jbe .kept
        xor cx, cx
        call proc_signal_set            ; SIG_DFL
.kept:  inc ax
        cmp al, NSIG
        jb .next
        popa
        ret

; proc_signal_set: give a signal a handler, and keep its ignored bit right (a signal now ignored is no longer
; pending either, as POSIX asks).
;   in:  BX = the entry, AL = the signal, CX = the handler, SI = its action (proc_sigact)
;   out: nothing
proc_signal_set:
        pusha
        push es
        push SEL_PROC
        pop es
        mov [es:si + sigact_k_t.handler], cx
        call proc_signal_bit            ; DI = the byte, DL = the bit
        mov dh, dl
        not dh
        and [bx + proc_t.ignored + di], dh
        cmp cx, SIG_IGN
        je .ignored
        ja .done                        ; a handler
        mov ax, SIG_DEFAULT_IGNORE & 0xFFFF
        mov si, SIG_DEFAULT_IGNORE >> 16
        test di, 2
        jz .word
        mov ax, si
.word:  test di, 1
        jz .byte
        mov al, ah
.byte:  test al, dl                     ; is the default to ignore?
        jz .done
.ignored:
        or [bx + proc_t.ignored + di], dl
        and [bx + proc_t.pending + di], dh
.done:  pop es
        popa
        ret

; proc_signal_post: send a signal to a process (see the file's header). May be called from an interrupt handler.
;   in:  BX = the process's entry, AL = the signal
;   out: nothing; every register kept
proc_signal_post:
        pusha
        pushf
        cli
        cmp byte [bx + proc_t.state], PROC_RUNNABLE
        jb .done                        ; a free entry
        cmp byte [bx + proc_t.state], PROC_ZOMBIE
        je .done
        call proc_signal_bit            ; DI = the byte, DL = the bit
        cmp al, SIGCONT
        jne .not_cont
        and byte [bx + proc_t.pending + 2], ~(SIG_STOPS >> 16) & 0xFF  ; a stop not yet taken is forgotten
.go_on: cmp byte [bx + proc_t.state], PROC_STOPPED
        jne .look
        mov byte [bx + proc_t.state], PROC_RUNNABLE     ; it goes on where it stopped (kernel/syscall/sig_deliver.inc)
        jmp .look
.not_cont:
        cmp al, SIGKILL
        je .go_on                       ; a stopped process wakes to end
        cmp di, 2                       ; (the stops and SIGCONT are all in the third byte)
        jne .look
        test dl, SIG_STOPS >> 16
        jz .look
        and byte [bx + proc_t.pending + 2], ~((1 << SIGCONT) >> 16) & 0xFF   ; a stop forgets a pending SIGCONT
.look:  cmp word [bx + proc_t.pid], PID_INIT
        jne .not_init
        call proc_signal_handler        ; init: only what it has a handler for
        cmp cx, SIG_IGN
        jbe .done
.not_init:
        test [bx + proc_t.ignored + di], dl
        jnz .done
        or [bx + proc_t.pending + di], dl
        test [bx + proc_t.blocked + di], dl
        jnz .done                       ; blocked: it waits, and does not interrupt a call
        cmp byte [bx + proc_t.state], PROC_SLEEPING
        jne .done
        mov byte [bx + proc_t.state], PROC_RUNNABLE
.done:  popf
        popa
        ret

; proc_signal_group: send a signal to every process of a process group.
;   in:  AX = the group, CL = the signal
;   out: nothing; every register kept
proc_signal_group:
        push ax
        push bx
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_FREE
        je .skip
        cmp [bx + proc_t.pgid], ax
        jne .skip
        push ax
        mov al, cl
        call proc_signal_post
        pop ax
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        pop bx
        pop ax
        ret

; proc_signal_parent: tell a process's parent that it has ended or stopped: SIGCHLD (not for a stop when the parent's
; SIGCHLD action has SA_NOCLDSTOP), and wake it, as it may wait in wait4 or vfork on its own entry.
;   in:  BX = the process's entry, AH = 1 for a stop, 0 for an end
;   out: nothing; every register kept
proc_signal_parent:
        pusha
        mov dh, ah
        mov ax, [bx + proc_t.ppid]
        call proc_find                  ; BX = the parent's entry
        jc .done
        mov al, SIGCHLD
        test dh, dh
        jz .post
        call proc_signal_handler        ; SI = its SIGCHLD action
        push es
        push SEL_PROC
        pop es
        test byte [es:si + sigact_k_t.flags], SA_KEPT_LOW
        pop es
        jnz .wake
.post:  call proc_signal_post
.wake:  mov ax, bx
        call proc_wakeup
.done:  popa
        ret

; proc_signal_tty: send a signal to every process whose controlling terminal is a unit (those that have not ended).
;   in:  AL = the terminal's unit, CL = the signal
;   out: CF set when no such process is left; else CF clear; every register kept
proc_signal_tty:
        push ax
        push bx
        push dx
        xor dx, dx                      ; DX = how many
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_RUNNABLE
        jb .skip
        cmp byte [bx + proc_t.state], PROC_ZOMBIE
        je .skip
        cmp [bx + proc_t.tty], al
        jne .skip
        inc dx
        push ax
        mov al, cl
        call proc_signal_post
        pop ax
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        test dx, dx
        pop dx
        pop bx
        pop ax
        jnz .some
        stc
        ret
.some:  clc
        ret

; proc_signalled: has the running process a signal pending that it does not block (one to act on)?
;   in:  nothing
;   out: CF set when it has; CF clear when not
proc_signalled:
        push ax
        push bx
        mov bx, [proc_current]
        mov ax, [bx + proc_t.blocked]
        not ax
        and ax, [bx + proc_t.pending]
        jnz .yes
        mov ax, [bx + proc_t.blocked + 2]
        not ax
        and ax, [bx + proc_t.pending + 2]
        jnz .yes
        pop bx
        pop ax
        clc
        ret
.yes:   pop bx
        pop ax
        stc
        ret

; proc_signal_take: take the running process's lowest pending signal that it does not block off its mask.
;   in:  nothing
;   out: CF clear and AL = the signal; or CF set when there is none
proc_signal_take:
        push bx
        push dx
        push di
        pushf
        cli
        mov bx, [proc_current]
        mov dx, [bx + proc_t.pending]
        or dx, [bx + proc_t.pending + 2]
        jz .none                        ; none pending: the usual case, at every return from a call
        mov al, 1
.next:  call proc_signal_bit
        test [bx + proc_t.pending + di], dl
        jz .skip
        test [bx + proc_t.blocked + di], dl
        jz .found
.skip:  inc ax
        cmp al, NSIG
        jb .next
.none:  popf
        stc
        jmp .done
.found: not dl
        and [bx + proc_t.pending + di], dl
        popf
        clc
.done:  pop di
        pop dx
        pop bx
        ret

; proc_signal_caught: is a signal one the running process has a handler for and does not block? If so it is posted
; (the fault paths: kernel/pm/idt.inc, kernel/proc/fpu.inc).
;   in:  AL = the signal
;   out: CF clear when it is caught (and now pending); CF set when its default action (or SIG_IGN) applies
proc_signal_caught:
        pusha
        mov bx, [proc_current]
        call proc_signal_handler        ; CX = the handler
        cmp cx, SIG_IGN
        jbe .not
        call proc_signal_bit
        test [bx + proc_t.blocked + di], dl
        jnz .not
        call proc_signal_post
        popa
        clc
        ret
.not:   popa
        stc
        ret

; sys_kill: kill(pid, sig): send a signal (see the file's header for which processes pid names).
;   in:  BX = pid, CX = the signal (0: none, only check)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (no such signal) or ESRCH (no such process)
sys_kill:
        cmp cx, NSIG
        jae .invalid
        mov si, [proc_current]
        xor dx, dx                      ; DX = 1 once a process matched
        mov di, proc_table
.next:  cmp byte [di + proc_t.state], PROC_FREE
        je .skip
        mov ax, [di + proc_t.pid]
        cmp bx, 0
        jg .compare
        mov ax, [di + proc_t.pgid]
        je .own_group
        cmp bx, KILL_ALL
        jne .group
        cmp di, si
        je .skip
        cmp word [di + proc_t.pid], PID_INIT
        je .skip
        jmp .match
.own_group:
        cmp ax, [si + proc_t.pgid]
        je .match
        jmp .skip
.group: neg ax
.compare:
        cmp ax, bx
        jne .skip
.match: mov dx, 1
        jcxz .skip
        push bx
        mov bx, di
        mov al, cl
        call proc_signal_post
        pop bx
.skip:  add di, proc_t_size
        cmp di, proc_table_end
        jb .next
        test dx, dx
        jz .no_such
        xor ax, ax
        clc
        ret
.no_such:
        mov ax, ESRCH
        stc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; sig_number: check sigaction's and signal's signal number: 1 to NSIG - 1, and one that may be caught.
;   in:  BX = the number
;   out: CF clear and AL = the signal; or CF set and AX = EINVAL
sig_number:
        mov ax, bx
        test ax, ax
        jz .invalid
        cmp ax, NSIG
        jae .invalid
        cmp al, SIGKILL
        je .invalid
        cmp al, SIGSTOP
        je .invalid
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; sig_handler_check: may the running process be given this action? Not a handler in a program of two segments
; (docs/EXECUTABLE.md, "Two segments"): a handler's frame runs its code on the stack through the code selector
; (kernel/syscall/sig_deliver.inc), which there covers the code alone.
;   in:  CX = SIG_DFL, SIG_IGN or a handler
;   out: CF clear; or CF set and AX = EINVAL
sig_handler_check:
        cmp cx, SIG_IGN
        jbe .ok
        push bx
        mov bx, [proc_current]
        cmp word [bx + proc_t.text], 0
        pop bx
        je .ok
        mov ax, EINVAL
        stc
        ret
.ok:    clc
        ret

; sys_signal: signal(sig, handler): set a signal's action (see the file's header).
;   in:  BX = the signal, CX = SIG_DFL, SIG_IGN or a handler
;   out: CF clear and AX = the handler it had; or CF set and AX = EINVAL (also a handler in a program of two segments)
sys_signal:
        call sig_number                 ; AL = the signal
        jc .done
        call sig_handler_check
        jc .done
        mov bx, [proc_current]
        push cx
        call proc_signal_handler        ; CX = the old one, SI = the action
        mov dx, cx
        pop cx
        call proc_signal_set
        push es
        push SEL_PROC
        pop es
        mov word [es:si + sigact_k_t.flags], (SA_RESETHAND | SA_NODEFER) >> 16
        xor ax, ax
        mov [es:si + sigact_k_t.mask], ax
        mov [es:si + sigact_k_t.mask + 2], ax
        pop es
        mov ax, dx
        clc
.done:  ret

; sys_sigaction: sigaction(sig, act, oldact): read and set a signal's action, as a sigaction_t (the file's header).
;   in:  BX = the signal, CX = the new action (0: none), DX = where the old one goes (0: nowhere)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (no such signal, or SIGKILL or SIGSTOP, or a handler in a
;        program of two segments: nothing is changed or given back)
sys_sigaction:
        call sig_number                 ; AL = the signal
        jc .done
        mov bx, [proc_current]
        call proc_sigact                ; SI = its action
        push ax
        push si
        jcxz .old
        mov si, cx                      ; the new action, in first (act and oldact may be the same)
        mov di, sig_act
        mov cx, sigaction_t_size
        call copy_from_user
        jc .refused                     ; a bad pointer: the action stays (the call gives -EFAULT)
        mov cx, [sig_act + sigaction_t.handler]
        call sig_handler_check
        jc .refused
        mov cx, 1                       ; (CX not 0: there is a new one)
.old:   pop si
        push cx
        push es
        push SEL_PROC
        pop es
        mov ax, [es:si + sigact_k_t.handler]    ; the old action, as a sigaction_t
        mov [sig_old + sigaction_t.handler], ax
        mov ax, [es:si + sigact_k_t.mask]
        mov [sig_old + sigaction_t.mask], ax
        mov ax, [es:si + sigact_k_t.mask + 2]
        mov [sig_old + sigaction_t.mask + 2], ax
        mov ax, [es:si + sigact_k_t.flags]
        pop es
        mov di, ax
        and di, SA_KEPT_LOW
        mov [sig_old + sigaction_t.flags], di
        and al, ~SA_KEPT_LOW & 0xFF
        mov [sig_old + sigaction_t.flags + 2], ax
        pop cx
        test dx, dx
        jz .set
        push cx
        push si
        mov si, sig_old
        mov di, dx
        mov cx, sigaction_t_size
        call copy_to_user
        pop si
        pop cx
.set:   pop ax                          ; AL = the signal
        jcxz .ok
        mov cx, [sig_act + sigaction_t.handler]
        call proc_signal_set
        push es
        push SEL_PROC
        pop es
        mov cx, [sig_act + sigaction_t.flags + 2]
        and cl, ~SA_KEPT_LOW & 0xFF
        mov dx, [sig_act + sigaction_t.flags]
        and dx, SA_KEPT_LOW
        or cx, dx
        mov [es:si + sigact_k_t.flags], cx
        mov ax, [sig_act + sigaction_t.mask]
        mov dx, [sig_act + sigaction_t.mask + 2]
        and ax, ~SIG_UNCAUGHT & 0xFFFF
        and dx, ~(SIG_UNCAUGHT >> 16) & 0xFFFF
        mov [es:si + sigact_k_t.mask], ax
        mov [es:si + sigact_k_t.mask + 2], dx
        pop es
.ok:    xor ax, ax
        clc
.done:  ret
.refused:
        pop si                          ; (the action's place and the signal: AX = EINVAL, CF set)
        pop si
        ret

; sys_sigprocmask: sigprocmask(how, set, oldset): change the blocked mask (SIGKILL and SIGSTOP are never blocked).
;   in:  BX = how (SIG_BLOCK, SIG_UNBLOCK, SIG_SETMASK), CX = the set (0: none, only read), DX = where the old mask
;        goes (0: nowhere)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (another how)
sys_sigprocmask:
        mov si, [proc_current]
        mov ax, [si + proc_t.blocked]
        mov [sig_old], ax
        mov ax, [si + proc_t.blocked + 2]
        mov [sig_old + 2], ax
        jcxz .old
        cmp bx, SIG_SETMASK
        ja .invalid
        push si
        mov si, cx
        mov di, sig_act
        mov cx, 4
        call copy_from_user
        pop si
        jc .invalid                     ; a bad pointer: the mask stays (the call gives -EFAULT)
        mov ax, [sig_act]
        mov cx, [sig_act + 2]
        cmp bx, SIG_UNBLOCK
        jb .block
        je .unblock
        mov [si + proc_t.blocked], ax   ; SIG_SETMASK
        mov [si + proc_t.blocked + 2], cx
        jmp .clean
.block: or [si + proc_t.blocked], ax
        or [si + proc_t.blocked + 2], cx
        jmp .clean
.unblock:
        not ax
        not cx
        and [si + proc_t.blocked], ax
        and [si + proc_t.blocked + 2], cx
.clean: and word [si + proc_t.blocked], ~SIG_UNCAUGHT & 0xFFFF
        and word [si + proc_t.blocked + 2], ~(SIG_UNCAUGHT >> 16) & 0xFFFF
.old:   test dx, dx
        jz .ok
        mov si, sig_old
        mov di, dx
        mov cx, 4
        call copy_to_user
.ok:    xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; sys_sigpending: sigpending(set): the signals that are pending and blocked (a 32-bit mask at set).
;   in:  BX = where the mask goes
;   out: CF clear and AX = 0
sys_sigpending:
        mov si, [proc_current]
        mov ax, [si + proc_t.pending]
        and ax, [si + proc_t.blocked]
        mov [sig_old], ax
        mov ax, [si + proc_t.pending + 2]
        and ax, [si + proc_t.blocked + 2]
        mov [sig_old + 2], ax
        mov si, sig_old
        mov di, bx
        mov cx, 4
        call copy_to_user
        xor ax, ax
        clc
        ret

; sys_setsid: setsid(): a new session, led by the caller, in a new process group of its own, with no controlling
; terminal (as a terminal emulator's child does before it takes its terminal).
;   in:  nothing
;   out: CF clear and AX = the session (the caller's pid); or CF set and AX = EPERM (the caller leads a group already)
sys_setsid:
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        cmp ax, [bx + proc_t.pgid]
        je .perm
        mov [bx + proc_t.pgid], ax
        mov [bx + proc_t.sid], ax
        mov byte [bx + proc_t.tty], TTY_NONE
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        clc
        ret
.perm:  mov ax, EPERM
        stc
        ret

; sys_getsid: getsid(pid): a process's session (pid 0: the caller's).
;   in:  BX = the pid
;   out: CF clear and AX = the session; or CF set and AX = ESRCH
sys_getsid:
        mov cx, proc_t.sid
        jmp sig_proc_word

; sys_getpgid: getpgid(pid): a process's group (pid 0: the caller's).
;   in:  BX = the pid
;   out: CF clear and AX = the group; or CF set and AX = ESRCH
sys_getpgid:
        mov cx, proc_t.pgid
; sig_proc_word: getsid's and getpgid's work: a word of a process's entry.
;   in:  BX = the pid (0: the caller), CX = the word's offset in proc_t
;   out: CF clear and AX = the word; or CF set and AX = ESRCH
sig_proc_word:
        mov ax, bx
        mov bx, [proc_current]
        test ax, ax
        jz .found
        call proc_find
        jc .none
.found: add bx, cx
        mov ax, [bx]
        clc
        ret
.none:  mov ax, ESRCH
        stc
        ret
