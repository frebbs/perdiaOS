; user/sh/jobs.inc: jobs and job control: "command &", Ctrl+Z, fg, bg and jobs, and the children that end.
;
; Job: the shell's JOBS, as UNIX shells keep them. A JOB is what one line starts: a program, or a pipeline's programs
; (user/sh/pipe.inc), in a process group of its own (the first program's pid). It is in the FOREGROUND (the
; terminal's foreground group, which Ctrl+C, Ctrl+\ and Ctrl+Z reach: the shell waits for it) or in the BACKGROUND
; (a line ending in "&": the shell says "[1] 3", its number and its last program's pid, and prompts again at once).
; Decided 2026-12-10 (TECH_DEBT.md TD-083, paid): job control as on UNIX:
;   - Ctrl+Z (SIGTSTP) STOPS the foreground job; the shell, which waits with WUNTRACED, takes the terminal back and
;     says "[1]+ Stopped spin"; $? is 128 + the signal (148);
;   - "fg [n]" gives job n (or the last one) the terminal, continues it (SIGCONT to its group) and waits for it;
;     "bg [n]" continues a stopped job in the background; "jobs" lists them: "[1] Stopped spin", "[2] Running cat";
;   - a background job that reads the terminal (or sets its modes) is stopped by the kernel (SIGTTIN, SIGTTOU:
;     kernel/syscall/sys_tty.inc), and the shell says so before its next prompt.
; The shell itself ignores SIGINT, SIGQUIT, SIGTSTP, SIGTTIN and SIGTTOU (a background shell would otherwise be stopped
; when it takes its terminal back), and its children take their default actions again before execve.
; CHILDREN THAT END are collected (wait4) in three places: the foreground's wait; before each prompt, which says how
; the background jobs ended ("[1]+ Done", "[1]+ Exit 3", "[1]+ Terminated"); and in SIGCHLD's handler, which runs
; only while the shell reads a line (SIGCHLD is blocked the rest of the time, so the handler never changes the job
; table under the shell's feet). Decided 2026-12-10 (TD-177, paid): so init (pid 1, the console's shell) collects the
; orphans the kernel gives it as soon as they end, even while it waits at its prompt, not only before the next one.
; A job's number is its place in a small table (SH_JOBS_MAX); a background job started when the table is full runs
; unnumbered ("[0]"), and is collected without a word.

SH_JOBS_MAX         equ 8               ; numbered jobs (a foreground job finds a place in one more)
SH_JOB_NAME         equ 16              ; a job's name: its first command's name, its zero included
WAIT_EXIT_SHIFT     equ 8               ; the wait status: an exit code in bits 8-15
JOB_RUNNING         equ 1               ; sh_job_t.state (0: a free place)
JOB_STOPPED         equ 2
JOB_DONE            equ 3
JOB_TOLD            equ 0x80            ; sh_job_t.state's flag: its stop has been said

; One job.
struc sh_job_t
    .state      resb 1                  ; JOB_RUNNING, JOB_STOPPED, JOB_DONE (and JOB_TOLD), or 0
    .pad        resb 1
    .pgid       resw 1                  ; its process group
    .pids       resw SH_STAGES          ; its programs not yet ended (0: none there)
    .last       resw 1                  ; the last program's pid: its status is the job's
    .status     resw 1                  ; that status, once it has ended
    .name       resb SH_JOB_NAME
endstruc

        section .rodata
job_open            db "[", 0
job_close           db "] ", 0
job_ended           db "]+ ", 0
job_done            db "Done", 0
job_exit            db "Exit ", 0
job_signal          db "Signal ", 0
job_stopped         db "Stopped ", 0
job_running         db "Running ", 0
job_amp             db " &", 13, 10, 0
job_none            db "sh: no such job", 13, 10, 0
sh_chld_set         dd 1 << SIGCHLD     ; sigprocmask's set
sh_chld_action      dw sh_sigchld, 0    ; sigaction_t: SIGCHLD's handler,
                    dd 0                ;   no other signal blocked while it runs,
                    dd SA_RESTART       ;   and an interrupted read or wait4 starts again
                    dd 0
sh_ignored          db SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, 0    ; what the shell ignores (its children not)

        section .bss
sh_jobs             resb (SH_JOBS_MAX + 1) * sh_job_t_size
sh_jobs_end:
sh_job              resw 1              ; the job being started or waited for
sh_job_last         resw 1              ; the job fg and bg take when none is named
sh_background       resb 1              ; 1 when the line being run ended in "&"
sh_job_status       resw 2              ; wait4's int

        section .text

; sh_job_signals: the shell's own signals: SIGCHLD's handler (blocked but while a line is read) and the job-control
; signals ignored.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI changed
sh_job_signals:
        mov bx, SIGCHLD
        mov cx, sh_chld_action
        xor dx, dx
        call sigaction
        mov bx, SIG_BLOCK
        call sh_chld_mask
        mov cx, SIG_IGN
        jmp sh_child_signals.next

; sh_child_signals: a child's signals before execve: the job-control signals' default actions, SIGCHLD not blocked.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI changed
sh_child_signals:
        mov bx, SIG_UNBLOCK
        call sh_chld_mask
        mov cx, SIG_DFL
.next:  mov si, sh_ignored
.each:  lodsb
        test al, al
        jz .done
        xor ah, ah
        mov bx, ax
        call signal
        jmp .each
.done:  ret

; sh_chld_mask: block or unblock SIGCHLD.
;   in:  BX = SIG_BLOCK or SIG_UNBLOCK
;   out: nothing; AX changed
sh_chld_mask:
        push cx
        push dx
        mov cx, sh_chld_set
        xor dx, dx
        call sigprocmask
        pop dx
        pop cx
        ret

; sh_sigchld: SIGCHLD's handler: collect the children that have ended or stopped (it runs while a line is read).
;   in:  AX = the signal
;   out: nothing (any register changed, as a handler may)
sh_sigchld:
        jmp sh_collect

; sh_check_background: does a line end in "&"? If so take it off (and the spaces before it), and say so in
; sh_background.
;   in:  SI = the line (zero-terminated; it may be changed)
;   out: nothing
sh_check_background:
        push ax
        push cx
        push di
        mov byte [sh_background], 0
        call str_len                    ; CX = its length
        mov di, si
        add di, cx                      ; DI = its zero
.back:  cmp di, si
        je .done
        cmp byte [di - 1], ' '
        jne .last
        dec di
        jmp .back
.last:  cmp byte [di - 1], '&'
        jne .done
        mov byte [sh_background], 1
        dec di
.trim:  mov byte [di], 0
        cmp di, si
        je .done
        cmp byte [di - 1], ' '
        jne .done
        dec di
        jmp .trim
.done:  pop di
        pop cx
        pop ax
        ret

; sh_job_new: a place for the job a line starts: the first free one (a background job only among the numbered ones),
; named after the command, with no program yet.
;   in:  SI = the command's name (its first word)
;   out: [sh_job] = the job, or 0 when there is no place; AX, BX, CX, DI changed
sh_job_new:
        mov bx, sh_jobs
        mov cx, sh_jobs_end - sh_job_t_size     ; (the extra place: a foreground job's only)
        cmp byte [sh_background], 0
        jne .find
        mov cx, sh_jobs_end
.find:  cmp byte [bx + sh_job_t.state], 0
        je .free
        add bx, sh_job_t_size
        cmp bx, cx
        jb .find
        xor bx, bx
        cmp byte [sh_background], 0
        jne .done                       ; a background job: unnumbered
        mov bx, sh_jobs_end - sh_job_t_size     ; a foreground one takes the extra place in any case
.free:  lea di, [bx + sh_job_t.pgid]
        mov cx, sh_job_t.name - sh_job_t.pgid
        xor al, al
        rep stosb
        mov byte [bx + sh_job_t.state], JOB_RUNNING
        push si
        mov cx, SH_JOB_NAME - 1
.name:  lodsb
        cmp al, ' '
        je .named
        test al, al
        jz .named
        stosb
        loop .name
.named: mov byte [di], 0
        pop si
.done:  mov [sh_job], bx
        ret

; sh_job_add: a program of the job being started: its pid (the first one's is the job's group).
;   in:  AX = the pid, DI = the program's place (0, 2, 4 ...)
;   out: nothing
sh_job_add:
        push bx
        mov bx, [sh_job]
        test bx, bx
        jz .done
        mov [bx + sh_job_t.pids + di], ax
        mov [bx + sh_job_t.last], ax
        cmp word [bx + sh_job_t.pgid], 0
        jne .done
        mov [bx + sh_job_t.pgid], ax
.done:  pop bx
        ret

; sh_job_started: the job just started in the background: say its number and its last program's pid, "[1] 3"; $?
; is 0.
;   in:  [sh_job] (or 0: unnumbered), [sh_child_pid] = the pid
;   out: nothing
sh_job_started:
        mov bx, [sh_job]
        call sh_job_number              ; AX = its number
        mov [sh_job_last], bx
        mov si, job_open
        call puts
        call sh_put_number
        mov si, job_close
        call puts
        mov ax, [sh_child_pid]
        call sh_put_number
        call put_newline
        mov byte [sh_status], 0
        ret

; sh_job_number: a job's number (its place in the table from 1), or 0 for none.
;   in:  BX = the job, or 0
;   out: AX = the number
sh_job_number:
        xor ax, ax
        test bx, bx
        jz .done
        push dx
        push cx
        mov ax, bx
        sub ax, sh_jobs
        xor dx, dx
        mov cx, sh_job_t_size
        div cx
        inc ax
        pop cx
        pop dx
.done:  ret

; sh_foreground: give the job the terminal and wait until it has ended or stopped (WUNTRACED), then take the
; terminal back. An ended job's status is $? (sh_take_status says a signal's message) and its place is free; a
; stopped one is said ("[1]+ Stopped spin") and kept, and $? is 128 + the signal.
;   in:  [sh_job] = the job (not 0)
;   out: nothing
sh_foreground:
        mov bx, STDIN
        mov si, [sh_job]
        mov cx, [si + sh_job_t.pgid]
        call tcsetpgrp                  ; Ctrl+C and Ctrl+Z reach it now
.wait:  mov si, [sh_job]
        cmp byte [si + sh_job_t.state], JOB_RUNNING
        jne .over
        mov bx, [si + sh_job_t.pgid]
        neg bx                          ; any of its group
        mov cx, sh_job_status
        mov dx, WUNTRACED
        push si
        xor si, si
        call wait4
        pop si
        jc .gone                        ; (no child of the group is left)
        call sh_job_note
        jmp .wait
.gone:  mov byte [si + sh_job_t.state], JOB_DONE
.over:  call getpid                     ; the shell's own group is its pid
        mov cx, ax
        mov bx, STDIN
        call tcsetpgrp                  ; and the shell again
        mov bx, [sh_job]
        cmp byte [bx + sh_job_t.state], JOB_STOPPED
        je .stopped
        mov byte [bx + sh_job_t.state], 0
        mov ax, [bx + sh_job_t.status]
        mov [sh_wait_status], ax
        jmp sh_take_status              ; (user/sh/exec.inc)
.stopped:
        or byte [bx + sh_job_t.state], JOB_TOLD
        mov [sh_job_last], bx
        mov ax, [bx + sh_job_t.status]
        mov al, ah                      ; the stop's signal
        add al, EXIT_BY_SIGNAL
        mov [sh_status], al
        jmp sh_job_say

; sh_job_note: a child has ended or stopped (wait4 said so): find its job and keep that: a stop stops the job; an
; end takes the program off, and the job is done when none is left (its status the last program's). A child of no
; job (an orphan given to init) needs nothing more.
;   in:  AX = the pid, sh_job_status = its wait status
;   out: nothing; AX, BX, CX, DI changed
sh_job_note:
        mov bx, sh_jobs
.job:   cmp byte [bx + sh_job_t.state], 0
        je .next
        xor di, di
.pid:   cmp [bx + sh_job_t.pids + di], ax
        je .found
        add di, 2
        cmp di, SH_STAGES * 2
        jb .pid
.next:  add bx, sh_job_t_size
        cmp bx, sh_jobs_end
        jb .job
        ret
.found: mov cx, [sh_job_status]
        cmp cl, WAIT_STOPPED
        jne .ended
        mov [bx + sh_job_t.status], cx
        mov byte [bx + sh_job_t.state], JOB_STOPPED
        ret
.ended: mov word [bx + sh_job_t.pids + di], 0
        cmp ax, [bx + sh_job_t.last]
        jne .left
        mov [bx + sh_job_t.status], cx
.left:  xor di, di
.alive: cmp word [bx + sh_job_t.pids + di], 0
        jne .running
        add di, 2
        cmp di, SH_STAGES * 2
        jb .alive
        mov byte [bx + sh_job_t.state], JOB_DONE
        ret
.running:
        mov al, [bx + sh_job_t.state]
        and al, ~JOB_TOLD & 0xFF
        cmp al, JOB_STOPPED
        je .done                        ; (still stopped: one ended, the others wait)
        mov byte [bx + sh_job_t.state], JOB_RUNNING
.done:  ret

; sh_collect: collect, without waiting, every child that has ended or stopped (sh_job_note each).
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
sh_collect:
        mov bx, -1                      ; any child
        mov cx, sh_job_status
        mov dx, WNOHANG | WUNTRACED
        xor si, si
        call wait4
        jc .done                        ; no children at all
        test ax, ax
        jz .done                        ; none has ended or stopped yet
        call sh_job_note
        jmp sh_collect
.done:  ret

; sh_reap_jobs: before a prompt: collect the children (sh_collect), and say what has become of the background jobs:
; those that ended ("[1]+ Done", "[1]+ Exit 3", or the signal's message: "[1]+ Terminated"; their places are free
; then) and those that stopped since the last prompt ("[1]+ Stopped cat").
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
sh_reap_jobs:
        call sh_collect
        mov bx, sh_jobs
.job:   mov al, [bx + sh_job_t.state]
        cmp al, JOB_DONE
        je .done
        cmp al, JOB_STOPPED
        jne .next
        or byte [bx + sh_job_t.state], JOB_TOLD
        call sh_job_say
        jmp .next
.done:  mov byte [bx + sh_job_t.state], 0
        mov si, job_open
        call puts
        call sh_job_number
        call sh_put_number
        mov si, job_ended
        call puts
        mov ax, [bx + sh_job_t.status]
        mov [sh_job_status], ax
        call sh_job_how
        call put_newline
.next:  add bx, sh_job_t_size
        cmp bx, sh_jobs_end
        jb .job
        ret

; sh_job_say: a job's line: "[1]+ Stopped spin" (or "Running").
;   in:  BX = the job
;   out: nothing; AX, SI changed
sh_job_say:
        mov si, job_open
        call puts
        call sh_job_number
        call sh_put_number
        mov si, job_ended
        call puts
        mov si, job_running
        mov al, [bx + sh_job_t.state]
        and al, ~JOB_TOLD & 0xFF
        cmp al, JOB_STOPPED
        jne .say
        mov si, job_stopped
.say:   call puts
        lea si, [bx + sh_job_t.name]
        call puts
        jmp put_newline

; sh_job_how: how a job ended, from its wait status: "Done", "Exit 3", or the signal's message ("Signal 6").
;   in:  sh_job_status = the wait status
;   out: nothing; AX, SI changed
sh_job_how:
        mov ax, [sh_job_status]
        test al, WAIT_SIGNAL_MASK
        jnz .signal
        mov al, ah
        xor ah, ah
        mov si, job_done
        test ax, ax
        jz .say
        mov si, job_exit
        call puts
        jmp sh_put_number
.signal:
        and al, WAIT_SIGNAL_MASK
        call sh_signal_text
        jnc .say
        mov si, job_signal
        call puts
        xor ah, ah
        jmp sh_put_number
.say:   jmp puts

; sh_job_find: the job "fg", "bg" and "kill %n"'s argument names: its number ("2" or "%2"), or with none the last
; one started or stopped; it must be there.
;   in:  SI = the arguments
;   out: CF clear and BX = the job; or CF set when there is none ("sh: no such job" said)
sh_job_find:
        cmp byte [si], '%'
        jne .number
        inc si
.number:
        mov bx, [sh_job_last]
        cmp byte [si], 0
        je .check
        call str_parse_uint             ; AX = the number
        jc .none
        dec ax
        cmp ax, SH_JOBS_MAX
        jae .none
        mov cx, sh_job_t_size
        mul cx
        add ax, sh_jobs
        mov bx, ax
.check: test bx, bx
        jz .none
        mov al, [bx + sh_job_t.state]
        and al, ~JOB_TOLD & 0xFF
        cmp al, JOB_RUNNING
        je .found
        cmp al, JOB_STOPPED
        je .found
.none:  mov si, job_none
        call puts
        stc
        ret
.found: clc
        ret

; sh_fg: fg [n]: continue job n (or the last one) in the foreground, and wait for it.
;   in:  SI = the arguments
;   out: nothing
sh_fg:
        call sh_job_find                ; BX = the job
        jc .done
        mov [sh_job], bx
        lea si, [bx + sh_job_t.name]
        call puts
        call put_newline
        call sh_job_continue
        jmp sh_foreground
.done:  ret

; sh_bg: bg [n]: continue job n (or the last one) in the background.
;   in:  SI = the arguments
;   out: nothing
sh_bg:
        call sh_job_find
        jc .done
        call sh_job_continue
        mov si, job_open
        call puts
        call sh_job_number
        call sh_put_number
        mov si, job_ended
        call puts
        lea si, [bx + sh_job_t.name]
        call puts
        mov si, job_amp
        call puts
.done:  ret

; sh_job_continue: send a job's group SIGCONT; it is running again.
;   in:  BX = the job
;   out: nothing; AX, CX changed
sh_job_continue:
        mov byte [bx + sh_job_t.state], JOB_RUNNING
        mov [sh_job_last], bx
        push bx
        mov bx, [bx + sh_job_t.pgid]
        neg bx
        mov cx, SIGCONT
        call kill
        pop bx
        ret

; sh_jobs_list: jobs: list the jobs that run or are stopped, "[1]+ Stopped spin".
;   in:  SI = the arguments (none)
;   out: nothing
sh_jobs_list:
        call sh_collect
        mov bx, sh_jobs
.job:   mov al, [bx + sh_job_t.state]
        and al, ~JOB_TOLD & 0xFF
        cmp al, JOB_RUNNING
        je .say
        cmp al, JOB_STOPPED
        jne .next
.say:   call sh_job_say
.next:  add bx, sh_job_t_size
        cmp bx, sh_jobs_end - sh_job_t_size
        jb .job
        ret

; sh_put_number: a number in decimal on standard output.
;   in:  AX = the number
;   out: nothing
sh_put_number:
        push cx
        push dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        ret
