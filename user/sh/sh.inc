; user/sh/sh.inc: the shell.
;
; Job: show a prompt, read a line from standard input, run the command it names, for ever. It is user code: it
; reaches the kernel only through system calls (user/libc). It is built as the program /bin/sh (user/bin/sh.asm),
; which the kernel starts as the first process, pid 1.
;
; A command line is a name and its arguments: "uname -a". The name is looked up, ignoring case, in the command
; table, which the COMMAND macro builds in the .cmdtab section (between sh_commands and sh_commands_end); the rest of
; the line, spaces skipped, is handed to the command. A name that is not in the table is a program: /bin/<name>, or
; the path itself when the name has a "/" in it (user/sh/exec.inc runs it). Before a line runs, "$?" in it becomes
; the last program's exit status, and a "&" at its end runs the program in the background (user/sh/jobs.inc).
; "<", ">", ">>" and "2>" redirect a command's input, output and error to files, and "|" joins commands
; (user/sh/pipe.inc); quotes and "<<" here-documents are in user/sh/quote.inc.
; The prompt is "$ ", after the current directory when that is not the root
; ("/etc$ "). Decided 2026-12-07: the root's prompt stays the plain "$ ", the shell's traditional one, and any other
; directory is named, so the prompt says where relative paths start without growing in the usual case.
;
; A command routine is called with SI = its arguments (zero-terminated, maybe empty) and may change any register.
;
; Ctrl+C. The terminal sends SIGINT to its foreground process group (docs/PROCESSES.md). The shell ignores SIGINT,
; so it is never ended by Ctrl+C: the read, write or sleep it is in fails with -EINTR instead. A command that prints
; in a loop therefore stops when a write fails (user/libc/stdio.inc, ferror_stdout), and the shell goes back to its
; prompt. A program it runs in the foreground has its own process group, made the terminal's foreground group while
; it runs (user/sh/exec.inc): Ctrl+C ends it, and $? is 130; Ctrl+Z stops it (user/sh/jobs.inc: fg, bg, jobs).
;
; The line is typed with the shell's own line editor (user/sh/edit.inc: the arrows, the history), which gives the
; terminal its canonical modes (lines, echoed) back before the line runs, as shells restore a terminal's modes after
; a program: one that read keys one by one (/bin/launch) and was stopped before it set them back leaves it so.
; At the end of its input (Ctrl+D on an empty line, or a terminal that has hung up: its read gives 0) a shell ends,
; as UNIX shells do, but the first one, init, which only prompts again.

SH_LINE_MAX         equ 120
SH_LOGIN_MARK       equ '-'             ; a login shell's argv[0] starts with it

; One command table entry: three pointers.
struc command
    .name       resw 1          ; the name, lower case, zero-terminated
    .help       resw 1          ; one line saying what it does
    .handler    resw 1          ; the routine that runs it
endstruc

; COMMAND name, handler, help: add a command to the table.
%macro COMMAND 3
        section .cmdtab
        dw %%name, %%help, %2
        section .rodata
%%name  db %1, 0
%%help  db %3, 0
        section .text
%endmacro

        section .rodata
sh_prompt           db "$ ", 0
sh_msg_prefix       db "sh: ", 0
sh_msg_not_found    db ": command not found", 13, 10, 0
sh_motd_path        db "/etc/motd", 0

        section .bss
sh_line             resb SH_LINE_MAX + 2
sh_termios          resb termios_t_size ; the terminal's modes for programs (user/sh/edit.inc)
sh_cwd              resb PATH_MAX + 1   ; the current directory, from getcwd

        section .text

; sh_main: the shell's loop: ignore SIGINT, show the message of the day (/etc/motd, if there is one) when it is a
; login shell, then commands. Decided 2026-12-07: as on UNIX, a login shell is one whose name (argv[0]) starts with
; "-": the kernel starts init so ("-sh"), and the shells of the window manager's terminals as "sh", which, as a
; terminal emulator's shell, show only their prompt. Does not return.
;   in:  SI = argv
sh_main:
        mov si, [si]                    ; argv[0]
        push si
        call sh_job_signals             ; Ctrl+C and Ctrl+Z stop what the shell does, never the shell (jobs.inc)
        pop si
        cmp byte [si], SH_LOGIN_MARK
        jne .loop
        mov si, sh_motd_path
        call cat_quiet
        call getpid
        cmp ax, 1
        jne .loop
        call sh_rc                      ; the first shell runs /etc/rc (user/sh/rc.inc)
.loop:  call clearerr_stdout             ; each command starts with stdout's error indicator clear
        call sh_reap_jobs               ; "[1]+ Done" for background jobs that have ended (user/sh/jobs.inc)
        call sh_show_prompt
        jc .loop                        ; Ctrl+C stopped the prompt itself: ^C was shown, so a fresh one
        call sh_read_line               ; the line, edited (user/sh/edit.inc)
        jnc .run
        test ax, ax
        jnz .loop                       ; -EINTR: Ctrl+C abandoned the line (the kernel showed ^C)
        call getpid
        cmp ax, SH_INIT_PID
        je .loop                        ; the end of the input: init goes on
        mov bl, [sh_status]
        xor bh, bh
        call _exit                      ; a terminal window's shell ends, and its window closes
.run:   mov si, sh_line
        call sh_expand                  ; "$?" becomes the last status (user/sh/exec.inc)
        call sh_check_background        ; a "&" at the end: in the background (user/sh/jobs.inc)
        call sh_execute
        jmp .loop

; sh_show_prompt: the prompt: "$ ", after the current directory unless that is the root ("/etc$ ").
;   in:  nothing
;   out: CF set when Ctrl+C stopped the prompt's last write (puts' CF); AX, BX, CX, SI changed
sh_show_prompt:
        mov bx, sh_cwd
        mov cx, PATH_MAX + 1
        call getcwd
        jc .plain
        cmp word [sh_cwd], '/'          ; "/" and its zero: the root
        je .plain
        mov si, sh_cwd
        call puts
.plain: mov si, sh_prompt
        call puts
        ret

; sh_execute: run one command line: a pipeline when it has a "|", else one command, its redirections taken out
; first (user/sh/pipe.inc).
;   in:  SI = the line (zero-terminated)
;   out: nothing (registers are not kept: commands may change any)
sh_execute:
        call str_skip_spaces
        cmp byte [si], 0
        je .done                        ; an empty line: nothing to do
        call sh_heredoc                 ; "<< WORD": the text typed next is read first (user/sh/quote.inc)
        jc .done
        mov di, si
.bar:   mov al, [di]
        inc di
        cmp al, '|'
        je .pipeline
        test al, al
        jnz .bar
        call sh_redirections            ; "<", ">", ">>" (user/sh/pipe.inc)
        jc .done
        call str_skip_spaces
        cmp byte [si], 0
        je .done                        ; redirections and no command: nothing to run
        call sh_find                    ; BX = the entry, SI past the name
        jc .not_found
        call str_skip_spaces
        jmp sh_builtin                  ; in the shell, its redirections around it
.done:  ret
.not_found:
        jmp sh_run                      ; not built in: a program (user/sh/exec.inc)
.pipeline:
        jmp sh_pipeline

; sh_not_found: "sh: <name>: command not found".
;   in:  SI = the line, at the name
;   out: nothing
sh_not_found:
        push si
        mov si, sh_msg_prefix
        call puts
        pop si
        call sh_put_word
        mov si, sh_msg_not_found
        call puts
        ret

; sh_find: look a command name up in the table.
;   in:  SI = the text: a name, ending at a space or zero
;   out: CF clear, BX = its table entry and SI past the name; or CF set, SI unchanged, when there is none
sh_find:
        push di
        mov bx, sh_commands
.next:  cmp bx, sh_commands_end
        jae .none
        mov di, [bx + command.name]
        call str_match_word
        jnc .found
        add bx, command_size
        jmp .next
.found: pop di
        clc
        ret
.none:  pop di
        stc
        ret

; sh_put_word: print the word at SI (up to a space or the end).
;   in:  SI = the word
;   out: nothing
sh_put_word:
        push ax
        push si
.next:  lodsb
        cmp al, ' '
        je .done
        test al, al
        jz .done
        call putchar
        jmp .next
.done:  pop si
        pop ax
        ret
