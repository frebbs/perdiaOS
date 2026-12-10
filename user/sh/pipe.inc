; user/sh/pipe.inc: pipelines and redirections: "|", "<", ">" and ">>".
;
; Job: join commands and files as UNIX shells do, with the descriptors the kernel shares (dup2, pipe:
; kernel/fs/files.inc, kernel/fs/pipe.inc):
;   cmd < file      the command's standard input is the file
;   cmd > file      its standard output is the file, made or emptied first (O_CREAT, O_TRUNC); files can be written
;                   in /tmp ("echo hello > /tmp/note")
;   cmd >> file     the same, but what it writes goes to the file's end (O_APPEND)
;   a | b | c       each command's standard output is the next one's standard input, through a pipe; all of them run
;                   at once, in one process group (the first's pid) in the terminal's foreground, so Ctrl+C stops
;                   them all; the shell waits for every one, and $? is the last one's status
; A redirection may stand anywhere among a command's words ("echo a > /tmp/f b" writes "a b"), with or without a
; space after its sign; sh_redirections cuts it out of the text, which is then split into words as before.
; In a pipeline EVERY command runs in a child of the shell, a built-in one too ("echo hi | wc"; a "cd" there changes
; only its child's directory, as in other shells). A built-in command alone runs in the shell itself: when it has
; redirections, the shell's own standard input and output are kept (dup) and put back after it (dup2). A program's
; redirections are made in its child, after fork and before execve (user/sh/exec.inc, sh_child). A file that cannot
; be opened is reported as "sh: /nope: No such file or directory", and the command does not run ($? is 1).
; "2> file" and "2>> file" do the same for the standard error (descriptor 2), and "2>&1" makes it the same as the
; standard output (dup2 after the files are made, so "cmd > f 2>&1" sends both to f; the order the words are
; written in is not kept). The "2" must start a word: "echo 2>f" redirects, "echo a2>f" writes "a2" to f.
; Not here: other descriptor numbers, a pipeline of more than SH_STAGES commands, the middle commands of a
; background pipeline being jobs of their own (a job is its last command).

SH_STAGES           equ 8               ; commands in one pipeline
SH_REDIR_MAX        equ 64              ; a redirection's file name, its zero included
SH_INT_SIZE         equ 4               ; pipe's ints
EXIT_REDIRECT       equ 1               ; $? when a redirection's file cannot be opened
EXIT_SYNTAX         equ 2               ; $? for a line the shell cannot read, as other shells give
NO_PIPE             equ -1              ; sh_pipe_in: no read end waits

        section .rodata
sh_msg_redirect     db "sh: syntax error: a redirection without a file", 13, 10, 0
sh_msg_pipeline     db "sh: syntax error: an empty command in a pipeline", 13, 10, 0
sh_msg_stages       db "sh: a pipeline of more than 8 commands", 13, 10, 0

        section .bss
sh_redir_in         resb SH_REDIR_MAX   ; "<": the file, or empty
sh_redir_out        resb SH_REDIR_MAX   ; ">" or ">>": the file, or empty
sh_redir_flags      resw 1              ; open's flags for sh_redir_out
sh_redir_err        resb SH_REDIR_MAX   ; "2>" or "2>>": the file, or empty
sh_redir_eflags     resw 1              ; open's flags for sh_redir_err
sh_redir_dup        resb 1              ; 1 for "2>&1"
sh_saved            resw 3              ; a built-in command's standard input, output and error while redirected
sh_stages           resw SH_STAGES      ; each command of a pipeline
sh_stage_pids       resw SH_STAGES
sh_stage_count      resw 1
sh_stage            resw 1              ; the command being started: its index times 2
sh_group            resw 1              ; the pipeline's process group: its first command's pid (0 before it)
sh_pipe_in          resw 1              ; the read end the next command takes as its standard input, or NO_PIPE
sh_pipe_fds         resb 2 * SH_INT_SIZE

        section .text

; sh_redirections: take a command's redirections out of its text into sh_redir_in and sh_redir_out: each sign, its
; name and the spaces before it are cut out, so that what is left is the command and its words as if they had
; never been there ("echo a > /tmp/f b" becomes "echo a b").
;   in:  SI = the command (zero-terminated; changed)
;   out: CF clear; or CF set when a sign has no file after it (said, and sh_status = EXIT_SYNTAX); AX, BX, CX, DI
;        changed
sh_redirections:
        mov byte [sh_redir_in], 0
        mov byte [sh_redir_out], 0
        mov byte [sh_redir_err], 0
        mov byte [sh_redir_dup], 0
        mov bx, si
.scan:  mov al, [bx]
        test al, al
        jz .done
        cmp al, '<'
        je .found
        cmp al, '>'
        je .found
        inc bx
        jmp .scan
.found: push bx                         ; where the redirection starts
        cmp al, '<'
        je .in
        cmp bx, si
        je .out
        cmp byte [bx - 1], '2'
        jne .out
        mov cx, bx
        dec cx                          ; CX = the "2" before the sign
        cmp cx, si
        je .err
        mov di, cx
        cmp byte [di - 1], ' '
        jne .out                        ; (not a word of its own: "a2>f")
.err:   pop ax
        push cx                         ; the redirection starts at the "2"
        cmp byte [bx + 1], '&'
        je .dup
        mov di, sh_redir_err
        mov word [sh_redir_eflags], O_WRONLY | O_CREAT | O_TRUNC
        cmp byte [bx + 1], '>'
        jne .sign
        inc bx                          ; "2>>"
        mov word [sh_redir_eflags], O_WRONLY | O_CREAT | O_APPEND
        jmp .sign
.dup:   cmp byte [bx + 2], '1'
        jne .bad                        ; only "2>&1"
        mov byte [sh_redir_dup], 1
        add bx, 3
        pop di
        jmp .back
.bad:   pop di
        jmp .missing
.in:    mov di, sh_redir_in
        jmp .sign
.out:   mov di, sh_redir_out
        mov word [sh_redir_flags], O_WRONLY | O_CREAT | O_TRUNC
        cmp byte [bx + 1], '>'
        jne .sign
        inc bx                          ; ">>"
        mov word [sh_redir_flags], O_WRONLY | O_CREAT | O_APPEND
.sign:  inc bx
.space: cmp byte [bx], ' '
        jne .name
        inc bx
        jmp .space
.name:  mov cx, SH_REDIR_MAX - 1        ; CX = the room left for the name
.char:  mov al, [bx]
        test al, al
        jz .named
        cmp al, ' '
        je .named
        cmp al, '<'
        je .named
        cmp al, '>'
        je .named
        jcxz .next                      ; too long: the rest is not kept (the open then fails)
        mov [di], al
        inc di
        dec cx
.next:  inc bx
        jmp .char
.named: mov byte [di], 0
        pop di                          ; DI = where the redirection started
        cmp cx, SH_REDIR_MAX - 1
        je .missing
.back:  cmp di, si                      ; the spaces before it go too
        je .cut
        cmp byte [di - 1], ' '
        jne .cut
        dec di
        jmp .back
.cut:   push si                         ; the rest of the line moves down over it
        mov si, bx
        mov bx, di                      ; (the scan goes on from there)
.move:  lodsb
        mov [di], al
        inc di
        test al, al
        jnz .move
        pop si
        jmp .scan
.missing:
        push si
        mov si, sh_msg_redirect
        call puts
        pop si
        mov byte [sh_status], EXIT_SYNTAX
        stc
        ret
.done:  clc
        ret

; sh_redirect: open the files sh_redirections found and make them the standard input and output (dup2) of the
; process that runs the command.
;   in:  nothing (sh_redir_in, sh_redir_out, sh_redir_flags)
;   out: CF clear; or CF set when a file cannot be opened (said: "sh: /nope: No such file or directory"); AX, BX, CX,
;        DX, SI, DI changed
sh_redirect:
        mov si, sh_redir_in
        xor cx, cx                      ; O_RDONLY
        mov dx, STDIN
        call .one
        jc .done
        mov si, sh_redir_out
        mov cx, [sh_redir_flags]
        mov dx, STDOUT
        call .one
        jc .done
        mov si, sh_redir_err
        mov cx, [sh_redir_eflags]
        mov dx, STDERR
        call .one
        jc .done
        cmp byte [sh_redir_dup], 0
        je .done                        ; (CF is clear)
        mov bx, STDOUT                  ; "2>&1": the error goes where the output goes
        mov cx, STDERR
        call dup2
        clc
        ret
.one:   cmp byte [si], 0
        je .none
        call sh_unprotect               ; a quoted name's spaces and signs
        mov bx, si
        call open                       ; AX = the descriptor
        jc .failed
        cmp ax, dx
        je .none                        ; (opened as that descriptor already)
        mov bx, ax
        mov cx, dx
        call dup2
        call close                      ; (BX: the descriptor open gave)
.none:  clc
.done:  ret
.failed:
        mov di, sh_name
        call complain                   ; "sh: <file>: <the error>"
        stc
        ret

; sh_builtin: run a built-in command in the shell itself, with its redirections around it: the shell's standard input
; and output kept (dup), the files put in their place, the command run, and the kept ones put back (dup2).
;   in:  BX = its command table entry, SI = its arguments
;   out: nothing (registers are not kept: commands may change any)
sh_builtin:
        mov al, [sh_redir_in]
        or al, [sh_redir_out]
        or al, [sh_redir_err]
        or al, [sh_redir_dup]
        jnz .redirected
        call sh_unprotect_args          ; (quoted characters back as they were typed)
        jmp [bx + command.handler]
.redirected:
        push bx
        push si
        mov bx, STDIN
        call dup
        mov [sh_saved], ax
        jc .cannot
        mov bx, STDOUT
        call dup
        mov [sh_saved + 2], ax
        jc .cannot_out
        mov bx, STDERR
        call dup
        mov [sh_saved + 4], ax
        jc .cannot_err
        call sh_redirect
        pop si
        pop bx
        mov byte [sh_status], EXIT_REDIRECT
        jc .restore
        mov byte [sh_status], 0
        call sh_unprotect_args
        call [bx + command.handler]
.restore:
        mov bx, [sh_saved]
        mov cx, STDIN
        call dup2
        call close
        mov bx, [sh_saved + 2]
        mov cx, STDOUT
        call dup2
        call close
        mov bx, [sh_saved + 4]
        mov cx, STDERR
        call dup2
        call close
        ret
.cannot_err:
        push ax
        mov bx, [sh_saved + 2]
        call close
        pop ax
.cannot_out:
        push ax
        mov bx, [sh_saved]
        call close
        pop ax
.cannot:
        pop si
        pop bx
        mov si, [bx + command.name]
        mov di, sh_name
        call complain                   ; "sh: echo: Too many open files"
        mov byte [sh_status], EXIT_REDIRECT
        ret

; sh_pipeline: run a line of commands joined by "|" (the file's header).
;   in:  SI = the line
;   out: nothing (sh_status = the last command's status)
sh_pipeline:
        mov di, sh_stages               ; cut the line at each "|"
        xor cx, cx
.stage: cmp cx, SH_STAGES
        jae .too_many
        mov [di], si
        add di, 2
        inc cx
        call str_skip_spaces
        cmp byte [si], 0
        je .empty
        cmp byte [si], '|'
        je .empty
.find:  lodsb
        cmp al, '|'
        je .cut
        test al, al
        jnz .find
        mov [sh_stage_count], cx
        jmp .start
.cut:   mov byte [si - 1], 0
        jmp .stage
.too_many:
        mov si, sh_msg_stages
        jmp .refuse
.empty: mov si, sh_msg_pipeline
.refuse:
        call puts
        mov byte [sh_status], EXIT_SYNTAX
        ret
.start: mov word [sh_pipe_in], NO_PIPE
        mov si, [sh_stages]
        call sh_job_new                 ; the pipeline is a job (user/sh/jobs.inc)
        xor ax, ax
        mov [sh_group], ax
        mov [sh_stage], ax
.next:  mov word [sh_pipe_fds], NO_PIPE
        mov word [sh_pipe_fds + SH_INT_SIZE], NO_PIPE
        call sh_stage_last
        je .fork                        ; the last command: no pipe after it
        mov bx, sh_pipe_fds
        call pipe
        jc .failed
.fork:  call fork
        jc .failed
        test ax, ax
        jz sh_stage_child               ; the child: it never comes back here
        mov di, [sh_stage]
        mov [sh_stage_pids + di], ax
        call sh_job_add
        cmp word [sh_group], 0
        jne .join
        mov [sh_group], ax              ; the first command leads the group
.join:  mov bx, ax
        mov cx, [sh_group]
        call setpgid                    ; (the child does the same: whichever runs first)
        call sh_pipe_in_close           ; the read end it took: the shell's copy goes
        call sh_stage_last
        je .started
        mov bx, [sh_pipe_fds + SH_INT_SIZE]
        call close                      ; the write end is the command's alone
        mov ax, [sh_pipe_fds]
        mov [sh_pipe_in], ax            ; and the read end the next one's
        add word [sh_stage], 2
        jmp .next
.failed:
        mov di, [sh_stage]              ; a pipe or a fork failed: "sh: <command>: <the error>", and the commands
        mov si, [sh_stages + di]        ; started so far are waited for
        mov di, sh_name
        call complain
        call sh_pipe_in_close
        mov ax, [sh_pipe_fds]           ; a pipe made for a child not started
        mov [sh_pipe_in], ax
        call sh_pipe_in_close
        mov ax, [sh_pipe_fds + SH_INT_SIZE]
        mov [sh_pipe_in], ax
        call sh_pipe_in_close
        mov ax, [sh_stage]
        shr ax, 1
        mov [sh_stage_count], ax
        test ax, ax
        jnz .wait_all
        mov bx, [sh_job]                ; no command started: the job's place is free again
        test bx, bx
        jz .none
        mov byte [bx + sh_job_t.state], 0
.none:  mov byte [sh_status], EXIT_CANNOT_RUN
        ret
.started:
        cmp byte [sh_background], 0
        je .wait_all
        mov di, [sh_stage]              ; "&": the last command is the job, not waited for (user/sh/jobs.inc)
        mov ax, [sh_stage_pids + di]
        mov [sh_child_pid], ax
        jmp sh_job_started
.wait_all:
        jmp sh_foreground               ; until all have ended, or the job stops (user/sh/jobs.inc)

; sh_stage_last: is the command being started the pipeline's last?
;   in:  nothing (sh_stage, sh_stage_count)
;   out: ZF set when it is; AX changed
sh_stage_last:
        mov ax, [sh_stage_count]
        dec ax
        shl ax, 1
        cmp ax, [sh_stage]
        ret

; sh_pipe_in_close: close the read end waiting for the next command, if there is one.
;   in:  nothing
;   out: nothing; AX, BX changed
sh_pipe_in_close:
        mov bx, [sh_pipe_in]
        test bx, bx
        js .none
        call close
        mov word [sh_pipe_in], NO_PIPE
.none:  ret

; sh_stage_child: a pipeline's child: the read end before it as standard input, the write end after it as standard
; output (dup2), its process group, the job-control signals' default actions, its own redirections; then the command: a built-in one
; runs here and the child exits; a program replaces the child (sh_exec). Does not return.
;   in:  sh_stage, sh_stages, sh_pipe_in, sh_pipe_fds
sh_stage_child:
        mov bx, [sh_pipe_in]
        test bx, bx
        js .output
        mov cx, STDIN
        call dup2
        call close
.output:
        call sh_stage_last
        je .group
        mov bx, [sh_pipe_fds]
        call close                      ; the read end is the next command's
        mov bx, [sh_pipe_fds + SH_INT_SIZE]
        mov cx, STDOUT
        call dup2
        call close
.group: xor bx, bx
        mov cx, [sh_group]
        call setpgid                    ; the first command's group (the first: its own)
        call sh_child_signals           ; the signals the shell ignores, their defaults (user/sh/jobs.inc)
        mov di, [sh_stage]
        mov si, [sh_stages + di]
        call sh_redirections
        jc .failed
        push si
        call sh_redirect
        pop si
        jc .failed
        call str_skip_spaces
        call sh_find
        jc .program
        call str_skip_spaces
        call sh_unprotect_args
        call [bx + command.handler]
        xor bx, bx
        call _exit
.program:
        call sh_split
        call sh_program_path
        jmp sh_exec                     ; (user/sh/exec.inc)
.failed:
        mov bx, EXIT_REDIRECT
        call _exit
