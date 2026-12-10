; kernel/syscall/sys_proc.inc: processes: fork (2), vfork (190), exit (1), wait4 (114), getpid (20), getppid (64),
; setpgid (57), sched_yield (158).
;
; Job: the system calls that make and end processes (docs/PROCESSES.md; the table is kernel/proc/proc.inc).
;   fork makes a child: a new entry in the process table with a COPY of the caller's memory (its whole block: the
;     image and the libraries' instance data, into a block of its own), of its open files and current directory, its
;     process group and its ignored signals. The
;     child starts from the same system call, with its own registers on its own kernel stack; it gets 0, the parent
;     the child's pid. -EAGAIN when the table is full, -ENOMEM when no block of the size is free.
;   vfork is fork, and the parent then sleeps until the child calls execve or exits, as Linux's vfork. Linux's
;     child borrows the parent's memory; here it has a copy (safer, and cheap: an image is at most 64 KB).
;   exit ends the caller: its files are closed, its memory freed and its shared libraries let go; it becomes a ZOMBIE that keeps only its wait
;     status (the exit code shifted left 8 bits, as Linux encodes it; or the number of the signal that ended it)
;     until its parent collects it with wait4. Its children are given to init (pid 1). init itself cannot end: a
;     kernel panic, as on Linux.
;   wait4 sleeps until a child (the pid asked for, -1 for any, 0 for one in the caller's process group, -n for one
;     in group n) has ended, gives its status and frees its entry. With WUNTRACED a child that has stopped is said
;     too, once (its status: the signal << 8 | 7Fh), and stays. With WNOHANG it does not wait (0: none yet);
;     -ECHILD when there is no such child; -EINTR when a signal came first.
;   getpid, getppid: the caller's pid, its parent's. setpgid(pid, pgid) puts the caller, or one of its children, in
;     a process group (0 for either: the process's own pid), as a shell does with each job. sched_yield lets the
;     other runnable processes go first.
; The library's vfork (user/libc/syscalls.inc) keeps its return address in DX, for a child that shares the
; parent's stack; here the child has its own copy of the stack, so that is no longer needed, but does no harm.

EXIT_CODE_SHIFT     equ 8               ; the wait status: the exit code in bits 8-15 (Linux's WEXITSTATUS)

        SYSCALL SYS_fork,        sys_fork
        SYSCALL SYS_vfork,       sys_vfork
        SYSCALL SYS_exit,        sys_exit
        SYSCALL SYS_wait4,       sys_wait4
        SYSCALL SYS_getpid,      sys_getpid
        SYSCALL SYS_getppid,     sys_getppid
        SYSCALL SYS_setpgid,     sys_setpgid
        SYSCALL SYS_sched_yield, sys_sched_yield

        section .rodata
msg_init_exited     db "Attempted to kill init!", 0
msg_zombie_ran      db "a process ran after its exit", 0

        section .bss
proc_wait_status    resd 1              ; wait4's status, as the int (32 bits) it gives the caller

        section .text

; sys_fork: fork(): a new process, the caller's child, running the same program from the same point.
;   in:  nothing
;   out: CF clear and AX = the child's pid (in the parent; the child gets 0); or CF set and AX = EAGAIN or ENOMEM
sys_fork:
        call proc_alloc                 ; BX = the child's entry
        jc .done
        call proc_fork_entry
        jc .done
        mov ax, [bx + proc_t.pid]
.done:  ret

; proc_child_start: where a new child first runs, from the switch frame proc_child_stack laid out: it returns from
; its parent's fork or vfork with 0. Does not return.
;   in:  nothing (the child's own kernel stack and user frame)
proc_child_start:
        xor ax, ax
        jmp syscall_resume

; sys_vfork: vfork(): fork, then sleep until the child has called execve or exited.
;   in:  nothing
;   out: CF clear and AX = the child's pid (the child gets 0); or CF set and AX = EAGAIN or ENOMEM
sys_vfork:
        call proc_alloc
        jc .done
        call proc_fork_entry
        jc .done
        or byte [bx + proc_t.flags], PROC_VFORK ; (the child cannot run before the parent sleeps)
        mov dx, [bx + proc_t.pid]
        mov ax, [proc_current]          ; the parent sleeps on its own entry, as for wait4
        cli
.wait:  cmp [bx + proc_t.pid], dx       ; (the entry is the child's until the parent reaps it)
        jne .released
        test byte [bx + proc_t.flags], PROC_VFORK
        jz .released
        call proc_sleep
        jmp .wait
.released:
        sti
        mov ax, dx
        clc
.done:  ret

; proc_release_vfork: the running process has called execve or is ending: if its parent waits in vfork, wake it.
;   in:  nothing
;   out: nothing
proc_release_vfork:
        push ax
        push bx
        mov bx, [proc_current]
        test byte [bx + proc_t.flags], PROC_VFORK
        jz .done
        and byte [bx + proc_t.flags], ~PROC_VFORK
        call proc_wake_parent
.done:  pop bx
        pop ax
        ret

; proc_wake_parent: wake the parent of a process, which may sleep in wait4 or vfork on its own entry.
;   in:  BX = the process's entry
;   out: nothing
proc_wake_parent:
        push ax
        push bx
        mov ax, [bx + proc_t.ppid]
        call proc_find
        jc .done
        mov ax, bx
        call proc_wakeup
.done:  pop bx
        pop ax
        ret

; sys_exit: exit(code): end the calling process.
;   in:  BX = the exit code (its low 8 bits are kept)
;   out: does not return
sys_exit:
        mov ah, bl
        xor al, al                      ; the wait status: code << EXIT_CODE_SHIFT
        jmp proc_exit

; proc_exit: end the running process with a wait status: close its files, free its memory, give its children to
; init, become a ZOMBIE, wake its parent, and switch to another process for good. Does not return.
;   in:  AX = the wait status (an exit code shifted left 8 bits, or the number of the signal that ended it)
proc_exit:
        mov bx, [proc_current]
        cmp word [bx + proc_t.pid], PID_INIT
        jne .not_init
        mov si, msg_init_exited
        jmp kernel_panic
.not_init:
        mov [bx + proc_t.status], ax
        call fpu_drop                   ; its FPU state, if it had one (kernel/proc/fpu.inc)
        push bx
        mov bx, proc_vfs                ; its view of the files is the running one
        call vfs_ctx_close
        pop bx
        mov ax, MEM_NONE
        xchg ax, [bx + proc_t.mem]
        call mem_free                   ; (its LDT still names the block, but it never runs at ring 3 again)
        xor al, al
        call lib_commit                 ; its shared libraries: one user fewer each
        call exec_collect               ; (not while an execve is loading: kernel/syscall/sys_exec.inc)
        call proc_release_vfork
        call proc_give_children
        cli
        mov byte [bx + proc_t.state], PROC_ZOMBIE
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        xor ah, ah
        call proc_signal_parent         ; SIGCHLD, and a parent in wait4 wakes (kernel/syscall/sys_signal.inc)
        call sched_switch               ; a zombie is never chosen again
        mov si, msg_zombie_ran
        jmp kernel_panic

; proc_give_children: an ending process's children become init's (pid 1), as on UNIX; init is sent SIGCHLD (and
; woken) when one of them has already ended, so it can collect it (TD-177: the shell, as init, reaps on SIGCHLD); a
; stopped one is sent SIGHUP and SIGCONT, as Linux does to an orphaned group that is stopped: nothing would ever
; continue it.
;   in:  BX = the ending process's entry
;   out: nothing
proc_give_children:
        push ax
        push dx
        push si
        mov dx, [bx + proc_t.pid]
        mov si, proc_table
.next:  cmp byte [si + proc_t.state], PROC_FREE
        je .skip
        cmp [si + proc_t.ppid], dx
        jne .skip
        mov word [si + proc_t.ppid], PID_INIT
        push bx
        cmp byte [si + proc_t.state], PROC_STOPPED
        jne .ended
        mov bx, si
        mov al, SIGHUP
        call proc_signal_post
        mov al, SIGCONT
        call proc_signal_post
.ended: cmp byte [si + proc_t.state], PROC_ZOMBIE
        jne .given
        mov bx, si
        xor ah, ah
        call proc_signal_parent         ; init's SIGCHLD (its entry is the first: made first, it never ends)
.given: pop bx
.skip:  add si, proc_t_size
        cmp si, proc_table_end
        jb .next
        pop si
        pop dx
        pop ax
        ret

; sys_wait4: wait4(pid, status, options, rusage): wait for a child to end, and collect it.
;   in:  BX = which child (n > 0: pid n; -1: any; 0: any in the caller's process group; -n: any in group n),
;        CX = where to put its status (an int, 4 bytes; 0: nowhere), DX = options (WNOHANG), SI = rusage (not
;        filled in)
;   out: CF clear and AX = the child's pid (0 with WNOHANG when none has ended yet); or CF set and AX = ECHILD
;        (no such child) or EINTR (a signal came while it waited)
sys_wait4:
        mov si, [proc_current]
        mov bp, dx                      ; BP = the options (proc_wait_find reads WUNTRACED)
        cli
.look:  call proc_wait_find             ; DI = an ended child; or CF set, AL = whether there is any child
        jnc .reap
        test al, al
        jz .no_child
        test dx, WNOHANG
        jnz .not_yet
        call proc_signalled
        jc .interrupted
        mov ax, si
        call proc_sleep                 ; until a child ends (proc_exit wakes the parent's entry)
        jmp .look
.reap:  sti
        mov ax, [di + proc_t.status]
        mov [proc_wait_status], ax
        mov word [proc_wait_status + 2], 0
        cmp byte [di + proc_t.state], PROC_ZOMBIE
        jne .stopped
        mov byte [di + proc_t.state], PROC_FREE
        jmp .status
.stopped:
        and byte [di + proc_t.flags], ~PROC_STOP_NEWS & 0xFF   ; said once
.status:
        jcxz .collected
        push di
        mov di, cx
        push si
        mov si, proc_wait_status
        mov cx, 4
        call copy_to_user
        pop si
        pop di
.collected:
        mov ax, [di + proc_t.pid]
        clc
        ret
.not_yet:
        sti
        xor ax, ax
        clc
        ret
.no_child:
        sti
        mov ax, ECHILD
        stc
        ret
.interrupted:
        sti
        mov ax, EINTR
        stc
        ret

; proc_wait_find: look for a child of the caller that wait4's pid argument matches, and that has ended (or, with
; WUNTRACED, stopped and not yet said).
;   in:  SI = the caller's entry, BX = wait4's pid argument, BP = its options
;   out: CF clear and DI = an ended (or stopped) child's entry; or CF set and AL = 1 when there are matching children
;        (none ended yet), 0 when there are none
proc_wait_find:
        push dx
        xor al, al
        mov di, proc_table
.next:  cmp byte [di + proc_t.state], PROC_FREE
        je .skip
        mov dx, [si + proc_t.pid]
        cmp [di + proc_t.ppid], dx
        jne .skip
        mov dx, [di + proc_t.pid]       ; which number to compare: a pid, or a process group
        cmp bx, 0
        jg .compare
        mov dx, [di + proc_t.pgid]
        cmp bx, -1
        je .match                       ; -1: any child
        jl .compare_group
        cmp dx, [si + proc_t.pgid]      ; 0: the caller's group
        je .match
        jmp .skip
.compare_group:
        neg dx                          ; -n: group n
.compare:
        cmp dx, bx
        jne .skip
.match: mov al, 1
        cmp byte [di + proc_t.state], PROC_ZOMBIE
        je .found
        test bp, WUNTRACED
        jz .skip
        test byte [di + proc_t.flags], PROC_STOP_NEWS
        jnz .found
.skip:  add di, proc_t_size
        cmp di, proc_table_end
        jb .next
        pop dx
        stc
        ret
.found: pop dx
        clc
        ret

; sys_getpid: getpid(): the calling process's number.
;   in:  nothing
;   out: CF clear and AX = the pid
sys_getpid:
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        clc
        ret

; sys_getppid: getppid(): the calling process's parent's number (1 once its parent has ended: init adopts it).
;   in:  nothing
;   out: CF clear and AX = the parent's pid
sys_getppid:
        mov bx, [proc_current]
        mov ax, [bx + proc_t.ppid]
        clc
        ret

; sys_setpgid: setpgid(pid, pgid): put a process in a process group.
;   in:  BX = the process (0: the caller), which must be the caller or its child; CX = the group (0: the process's
;        own pid)
;   out: CF clear and AX = 0; or CF set and AX = ESRCH (no such process, or not the caller's) or EINVAL (a negative
;        group)
sys_setpgid:
        mov si, [proc_current]
        test cx, cx
        js .invalid
        mov ax, bx
        test ax, ax
        jnz .find
        mov ax, [si + proc_t.pid]
.find:  call proc_find                  ; BX = its entry
        jc .no_such
        cmp bx, si
        je .found
        mov dx, [si + proc_t.pid]
        cmp [bx + proc_t.ppid], dx
        jne .no_such
.found: jcxz .own
        mov [bx + proc_t.pgid], cx
        jmp .done
.own:   mov ax, [bx + proc_t.pid]
        mov [bx + proc_t.pgid], ax
.done:  xor ax, ax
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

; sys_sched_yield: sched_yield(): let the other runnable processes go first.
;   in:  nothing
;   out: CF clear and AX = 0
sys_sched_yield:
        call sched_yield
        xor ax, ax
        clc
        ret
