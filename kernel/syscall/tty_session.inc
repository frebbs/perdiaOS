; kernel/syscall/tty_session.inc: the kernel's step: the keyboard's keys, hung-up terminals, the window server.
;
; Job: the work that must happen while programs run, outside any interrupt handler and outside any one process's
; system call: the kernel's STEP (tty_step). The keyboard's interrupt only keeps each key in the keyboard's ring; the
; step takes them out and acts on them, so Alt+F1 / Alt+F7 and Ctrl+C work whatever the processes are doing
; (TECH_DEBT.md TD-041, paid). Decided 2026-12-07: the step is a routine run from three places, not a kernel thread
; (a thread would need a process entry and a stack of its own, and the kernel is not preempted anyway):
;   - on every return to ring 3 (proc_user_return, kernel/syscall/sys_signal.inc): after each system call, and at
;     every tick of the timer that interrupts a program, so a program busy in a loop still lets the keys through
;     within a tick;
;   - in the scheduler's idle loop (kernel/proc/sched.inc), after each interrupt, when every process sleeps;
;   - in console_getkey, before each look for a key (a reader of a terminal waits there).
; Each is a point where no system call is half done in a way the step could disturb: the kernel is not preempted, and
; the step never sleeps. It may draw (the VGA is in its resting state) and make processes. It runs with interrupts on,
; never nested in itself, with tty1 selected so that what the kernel prints goes to the console.
;
; THE STEP'S WORK:
;   1. the keys (kernel/tty.inc, tty_route_keys): the screens' first (kernel/fs/fb.inc), the rest to tty1;
;   2. the HUNG-UP terminals (tty_hangups): a pseudo-terminal whose master has been closed (kernel/fs/pty.inc) sends
;      SIGHUP and SIGCONT to every process whose controlling terminal it is (SIGHUP's default action ends the process;
;      SIGCONT wakes a stopped one to take it), takes the terminal from them (proc_t.tty TTY_NONE) and marks every open
;      file of it hung up (TTY_DEAD: read gives 0, write EIO), as Linux's hangup does; its unit is free for another
;      once no process is in a read of it (tty_t.reader). Decided 2026-12-10 (TD-111): so a process that ignores
;      SIGHUP lives on without keeping the unit;
;   3. the disks' write-back every few seconds (storage_step, kernel/storage/gate.inc: step 11c);
;   4. in the graphical kernel, the graphical windows whose programs have ended (win_step, kernel/fs/win_queue.inc),
;      and /dev/fb0's owner (fb_step, kernel/fs/fb.inc): one slow to give the screen back, and the window server's end.
; The window server's terminal windows are its own (pseudo-terminals, user/wm/term.inc): it starts their shells.

        section .bss
tty_step_busy       resb 1              ; 1 while the step runs (it is never nested)

        section .text

; tty_step: the kernel's step (see the file's header).
;   in:  nothing (DS = ES = the kernel's data)
;   out: nothing; every register kept, the flags too
tty_step:
        cmp byte [tty_step_busy], 0
        jne .busy
        mov byte [tty_step_busy], 1
        pushf
        pusha
        sti
        mov bx, tty_table
        call tty_select                 ; what the kernel prints meanwhile goes to tty1
        push bx
        call tty_route_keys
        call tty_hangups
        call storage_step               ; the timer's write-back of the disks, when due (kernel/storage/gate.inc)
%ifndef PERDIA_TEXT_CONSOLE
        call win_step                   ; graphical windows whose program has ended (kernel/fs/win_queue.inc)
        call fb_step                    ; /dev/fb0's owner slow to give the screen back; the window server's end
%endif
        pop bx
        call tty_select
        popa
        popf
        mov byte [tty_step_busy], 0
.busy:  ret

; tty_hangups: for every terminal that has hung up: SIGHUP and SIGCONT to its processes, which no longer have it,
; its open files hung up, and its unit free once no one reads it (the file's header).
;   in:  nothing
;   out: nothing (registers changed)
tty_hangups:
        mov al, TTY_CONSOLE + 1         ; AL = the unit (tty1 never hangs up)
.next:  call tty_record                 ; SI = its terminal device
        test byte [si + tty_t.flags], TTY_HUNGUP
        jz .step
        mov cl, SIGHUP
        call proc_signal_tty
        mov cl, SIGCONT
        call proc_signal_tty
        mov bx, proc_table              ; the processes lose it
.proc:  cmp [bx + proc_t.tty], al
        jne .other
        mov byte [bx + proc_t.tty], TTY_NONE
.other: add bx, proc_t_size
        cmp bx, proc_table_end
        jb .proc
        mov bx, ofile_table             ; its open files are hung up (kernel/fs/files.inc)
.file:  cmp byte [bx + file_t.kind], NODE_TTY
        jne .not_it
        cmp [bx + FILE_TTY_UNIT], al
        jne .not_it
        mov byte [bx + FILE_TTY_UNIT], TTY_DEAD
.not_it:
        add bx, file_t_size
        cmp bx, ofile_table_end
        jb .file
        cmp word [si + tty_t.reader], 0
        jne .step                       ; a reader still in it: the next step frees it
        mov byte [si + tty_t.flags], 0  ; free for another pseudo-terminal
.step:  inc al
        cmp al, TTY_MAX
        jb .next
        ret
