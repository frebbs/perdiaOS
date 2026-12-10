; kernel/proc/sched.inc: the scheduler: switching between processes, sleeping and waking up.
;
; Job: share the CPU between the processes of the table (kernel/proc/proc.inc), ROUND ROBIN: each runs in turn for a
; QUANTUM of SCHED_QUANTUM ticks of the timer (50 ms at HZ 100), and a process that must wait (for a key, a tick, a
; child) SLEEPS and lets the others run. docs/PROCESSES.md has the design; in short:
;   - THE KERNEL IS NOT PREEMPTED. A switch happens only inside the kernel, at two kinds of place: where a system
;     call sleeps (proc_sleep), and on the way back to ring 3, from a system call or from the timer's interrupt
;     (proc_user_return, kernel/syscall/sys_signal.inc), when the quantum is used up. So kernel code never finds
;     its data changed under it by another process, and needs no locks; only what interrupt handlers touch (a
;     process's state, its pending signals) is changed with interrupts off.
;   - SLEEP AND WAKEUP, as in UNIX: proc_sleep(channel) marks the running process SLEEPING on a CHANNEL (a number
;     that names what it waits for) and switches; proc_wakeup(channel) makes every process sleeping on it RUNNABLE.
;     A woken process looks again at what it waited for, and sleeps again if it is not there yet; a signal sent to
;     a sleeper wakes it too, so a call can give up (-EINTR). The channels: CHAN_TICK (woken at every tick:
;     nanosleep), CHAN_TTY (a key or a byte on COM1: the terminal's readers), and a process's own entry (its
;     children: wait4; a vfork child that calls execve or exits), CHAN_POLL (something a poll() may wait for has
;     come: a key for the screen's owner, a message for the window server, a terminal's output or input, a
;     window's event: kernel/syscall/sys_poll.inc), and any address of the kernel's data that names one thing (a
;     graphical window's record: its reader, kernel/fs/win.inc).
;   - A TIMED SLEEP (proc_sleep_timed) is a sleep on a channel that also ends by itself after a number of jiffies:
;     the sleeper's entry keeps the jiffy to wake at and PROC_TIMED, and the tick wakes those whose time has come.
;     So a process that waits "for an event, or 250 ms" costs nothing until one of the two happens; before, such a
;     wait slept on CHAN_TICK and woke a hundred times a second to look.
;   - sched_switch saves the running process's registers on its own kernel stack (a switch_frame_t), keeps its
;     stack pointer in its entry, picks the next RUNNABLE entry after it, and loads that one's stack pointer, its
;     LDT (LLDT), its kernel stack top into the TSS (SP0: where its next interrupt from ring 3 lands), the TS bit
;     unless it owns the FPU (kernel/proc/fpu.inc: the FPU's state follows a process only when it is used) and its view
;     of the files (copied between the process area and proc_vfs, kernel/proc/proc.inc). The system call's per-call variables (syscall_user_ds and the rest,
;     kernel/syscall/syscall.inc) are part of the saved frame, since a call that sleeps finds them again.
;   - When nothing is RUNNABLE, sched_switch rests the CPU (STI, HLT) until an interrupt wakes a process: the IDLE
;     loop, run on the stack of whoever switched last. Before each rest it runs the idle hook (the kernel's step,
;     kernel/syscall/tty_session.inc), so that keys typed while every process sleeps are acted on at once.
;   - CPU TIME: each tick of the timer is counted against the running process (proc_t.ticks), or, while the idle
;     loop runs (sched_idle set), against the idle count (sched_idle_ticks), as UNIX counts a process's utime and the
;     idle time. /dev/procs gives both (the idle count as pid 0's record), and /bin/btop shows them as percentages.
;     Decided 2026-12-07: a tick is the unit (10 ms); a process that runs between two ticks and sleeps before the
;     next is not counted, as in early UNIX.

SCHED_QUANTUM       equ 5               ; ticks a process runs before another gets the CPU
SCHED_TTY_POLL      equ 1               ; ticks between wake-ups of the terminal's readers in any case: a byte COM1
                                        ; held without an interrupt (kernel/drivers/serial.inc), and the console's
                                        ; idle work, which runs about HZ times a second while a reader waits
CHAN_TICK           equ 1
CHAN_TTY            equ 2
CHAN_POLL           equ 3
PROC_TIMED          equ 0x02            ; proc_t.flags: the sleep ends at proc_t.wake_at (beside PROC_VFORK)

; What sched_switch leaves on a kernel stack (lowest address first): the system call's variables, the registers
; (PUSHA), the flags, and where it returns.
struc switch_frame_t
    .restart    resw 1
    .faulted    resw 1
    .user_sp    resw 1
    .user_ss    resw 1
    .user_ds    resw 1
    .regs       resw 8
    .flags      resw 1
    .ip         resw 1
endstruc

        section .data
sched_ticks_left    db SCHED_QUANTUM    ; ticks left in the running process's quantum
sched_tty_ticks     db SCHED_TTY_POLL

        section .bss
sched_need_resched  resb 1              ; 1 when the quantum is used up: switch on the way back to ring 3
        alignb 2
sched_favour        resw 1              ; an entry to run next, ahead of the round, once (sched_hand_to), or 0
sched_round         resw 1              ; the entry the round chose last (0: none yet): the next turn is the one after
sched_idle          resb 1              ; 1 while the idle loop runs (no process RUNNABLE): ticks count as idle
        alignb 2
sched_idle_ticks    resd 1              ; the ticks the CPU spent in the idle loop
sched_idle_hook     resw 1              ; run by the idle loop before it rests the CPU, with interrupts on (or 0)
proc_generation     resw 1              ; counts the changes /dev/procs' pollers wait for (proc_changed)

        section .text

; sched_switch: give the CPU to the next RUNNABLE process after the running one (round robin; the running one last,
; when it is still RUNNABLE). Waits, resting the CPU, while there is none. Returns when this process is chosen again.
;   in:  nothing (in the kernel: DS = ES = SS = the kernel's segment)
;   out: nothing; every register kept, the flags too
sched_switch:
        pushf
        cli
        pusha
        push word [syscall_user_ds]
        push word [syscall_user_ss]
        push word [syscall_user_sp]
        push word [syscall_faulted]
        push word [syscall_restart]
        mov bx, [proc_current]
        mov [bx + proc_t.ksp], sp
.pick:  call sched_pick
        jnc .found
        mov byte [sched_idle], 1
        cmp word [sched_idle_hook], 0
        je .rest
        sti
        call [sched_idle_hook]          ; (it may wake a process: look again before resting)
        cli
        call sched_pick
        jnc .found
.rest:  sti                             ; the idle loop: STI lets HLT be woken, and no interrupt comes between them
        hlt
        cli
        jmp .pick
.found: mov byte [sched_idle], 0
        mov si, [proc_current]
        cmp si, bx
        je .same
        call sched_move_files           ; SI's view out, BX's in
.same:  mov [proc_current], bx
        mov sp, [bx + proc_t.ksp]       ; (SS is the process area for every process)
        call sched_load
        pop word [syscall_restart]
        pop word [syscall_faulted]
        pop word [syscall_user_sp]
        pop word [syscall_user_ss]
        pop word [syscall_user_ds]
        popa
        popf
        ret

; sched_pick: the next RUNNABLE entry: the one handed the CPU (sched_favour), if it is RUNNABLE; else the next after
; the entry the round chose last (sched_round), going round the table, that one last.
;   in:  nothing
;   out: CF clear and BX = the entry; or CF set when no process is RUNNABLE
sched_pick:
        push cx
        mov bx, [sched_favour]          ; a process handed the CPU first (sched_hand_to)
        mov word [sched_favour], 0
        test bx, bx
        jz .round
        cmp byte [bx + proc_t.state], PROC_RUNNABLE
        je .found
.round: mov bx, [sched_round]           ; the round goes on from the entry it chose last, not from a process that
        test bx, bx                     ; was handed the CPU out of turn: so hand-offs between two processes (a
        jnz .from                       ; program drawing and the window server) never keep a third from its turn
        mov bx, [proc_current]
.from:  mov cx, PROC_MAX
.next:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .look
        mov bx, proc_table
.look:  cmp byte [bx + proc_t.state], PROC_RUNNABLE
        je .turn
        loop .next
        pop cx
        stc
        ret
.turn:  mov [sched_round], bx
.found: pop cx
        clc
        ret

; sched_move_files: keep the view of the files of the process that stops running in its place in the process area,
; and bring the next one's into proc_vfs, where the VFS works on it.
;   in:  SI = the entry that stops running, BX = the next one
;   out: nothing
sched_move_files:
        pusha
        push es
        mov ax, SEL_PROC
        mov es, ax
        mov di, [si + proc_t.ctx]
        mov si, proc_vfs
        mov cx, vfs_ctx_t_size / 2      ; (an even size: words, half the moves)
        rep movsw                       ; out: proc_vfs to the area
        pop es
        push ds
        mov si, [bx + proc_t.ctx]
        mov di, proc_vfs
        mov cx, vfs_ctx_t_size / 2
        mov ds, ax
        rep movsw                       ; in: the area to proc_vfs
        pop ds
        popa
        ret

; sched_load: make a process the running one as the CPU sees it: its LDT, its kernel stack for interrupts from
; ring 3, the FPU its own or trapping; and a fresh quantum.
;   in:  BX = its entry; interrupts off
;   out: nothing
sched_load:
        push ax
        lldt [bx + proc_t.ldt_sel]
        mov ax, [bx + proc_t.kstack_top]
        mov [pm_tss + tss286_t.sp0], ax
        mov byte [sched_ticks_left], SCHED_QUANTUM
        mov byte [sched_need_resched], 0
        call fpu_switch                 ; the FPU is its own only if it used it last (kernel/proc/fpu.inc)
        pop ax
        ret

; sched_hand_to: let a process run next, ahead of the round: the running one gives the CPU up on its way back to
; ring 3, and the process is chosen then if it is RUNNABLE. A program that hands work to a server (a window's
; drawing to the window server, kernel/fs/win.inc) so lets the server do it at once, as a call into it would.
;   in:  BX = its entry
;   out: nothing
sched_hand_to:
        mov [sched_favour], bx
        mov byte [sched_need_resched], 1
        ret

; sched_yield: let the other RUNNABLE processes run first; the running one stays RUNNABLE and goes on after them.
;   in:  nothing
;   out: nothing; every register kept
sched_yield:
        jmp sched_switch

; proc_sleep: sleep on a channel until a proc_wakeup of it, or a signal, makes the process RUNNABLE again. The
; caller looks again at what it waits for when this returns. To lose no wakeup, it turns interrupts off BEFORE it
; looks the first time: what it waits for then cannot happen between the look and the sleep.
;   in:  AX = the channel
;   out: nothing; every register kept
proc_sleep:
        push bx
        pushf
        cli
        mov bx, [proc_current]
        mov [bx + proc_t.channel], ax
        mov byte [bx + proc_t.state], PROC_SLEEPING
        call sched_switch
        popf
        pop bx
        ret

; proc_sleep_timed: proc_sleep, for a number of jiffies at most: the tick wakes the process when they have passed.
; The caller looks again at what it waits for, and at the time, when this returns.
;   in:  AX = the channel, DX = the jiffies (1 to 32767)
;   out: nothing; every register kept
proc_sleep_timed:
        push bx
        push dx
        pushf
        cli
        mov bx, [proc_current]
        add dx, [pit_jiffy_count]
        mov [bx + proc_t.wake_at], dx
        or byte [bx + proc_t.flags], PROC_TIMED
        call proc_sleep
        and byte [bx + proc_t.flags], ~PROC_TIMED & 0xFF
        popf
        pop dx
        pop bx
        ret

; proc_changed: the processes have changed in a way a reader of /dev/procs would see and wait for: one has ended, or
; become another program (execve), or a terminal's foreground group is another. poll() says so once on each open
; /dev/procs (kernel/syscall/sys_poll.inc), as Linux's poll does for /proc/mounts: the window server learns of its
; windows' ended shells and of the program to name in the bar without looking at every process thirty times a second.
;   in:  nothing
;   out: nothing; every register kept, the flags too
proc_changed:
        pushf
        push ax
        inc word [proc_generation]
        mov ax, CHAN_POLL
        call proc_wakeup
        pop ax
        popf
        ret

; proc_wakeup: make every process sleeping on a channel RUNNABLE. May be called from an interrupt handler.
;   in:  AX = the channel
;   out: nothing; every register kept
proc_wakeup:
        push bx
        pushf
        cli
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_SLEEPING
        jne .skip
        cmp [bx + proc_t.channel], ax
        jne .skip
        mov byte [bx + proc_t.state], PROC_RUNNABLE
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        popf
        pop bx
        ret

; sched_tick: the timer's tick hook (kernel/drivers/pit.inc): count the tick against the running process or the
; idle loop, wake the sleepers on CHAN_TICK, the terminal's readers every SCHED_TTY_POLL ticks and the timed
; sleepers whose time has come, and count the running process's quantum down.
;   in:  nothing (interrupts off, DS = the kernel's segment)
;   out: nothing; every register kept
sched_tick:
        push ax
        push bx
        mov bx, sched_idle_ticks - proc_t.ticks ; (so that [bx + proc_t.ticks] is the idle count)
        cmp byte [sched_idle], 0
        jne .count
        cmp word [proc_current], 0
        je .count                       ; (no process yet: the kernel is starting)
        mov bx, [proc_current]
.count: add word [bx + proc_t.ticks], 1
        adc word [bx + proc_t.ticks + 2], 0
        pop bx
        mov ax, CHAN_TICK
        call proc_wakeup
        dec byte [sched_tty_ticks]
        jnz .quantum
        mov byte [sched_tty_ticks], SCHED_TTY_POLL
        mov ax, CHAN_TTY
        call proc_wakeup
.quantum:
        push bx
        mov bx, proc_table              ; the timed sleeps that end now (proc_sleep_timed)
.timed: test byte [bx + proc_t.flags], PROC_TIMED
        jz .next
        mov ax, [pit_jiffy_count]
        sub ax, [bx + proc_t.wake_at]
        js .next                        ; not yet
        cmp byte [bx + proc_t.state], PROC_SLEEPING
        jne .next
        mov byte [bx + proc_t.state], PROC_RUNNABLE
.next:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .timed
        pop bx
        cmp byte [sched_ticks_left], 0
        je .done
        dec byte [sched_ticks_left]
        jnz .done
        mov byte [sched_need_resched], 1
.done:  pop ax
        ret
