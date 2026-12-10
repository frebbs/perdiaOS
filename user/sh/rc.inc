; user/sh/rc.inc: /etc/rc, the commands the first shell runs when the system starts.
;
; Job: let the system be set up at start by a file, as a UNIX's /etc/rc does. The first process (pid 1, the shell on
; the console) reads /etc/rc once, before its first prompt, and runs each of its lines as if it had been typed.
; Empty lines and lines that start with "#" are passed over. A missing file is not an error. The file is read whole,
; SH_RC_MAX bytes at most; a line longer than the shell's own (SH_LINE_MAX) is cut.
; Two built-in commands make it a small script language (decided 2026-12-10: the smallest that serves; there are no
; variables, a line is a command and the file's own start-up is the one thing a script has to decide):
;   ifexists FILE COMMAND...   runs the command line only when FILE can be opened (a file or a directory), so a
;                              line can depend on what is on the disk: "ifexists /etc/chime play /etc/chime"
;   ifmissing FILE COMMAND...  runs it only when FILE cannot be opened (decided 2026-12-10, step 11e): /etc/rc mounts
;                              the applications disk on /apps only when /apps/bin is not there already, so the
;                              copy an installed hard disk holds is not covered: "ifmissing /apps/bin mount ..."
;   rc [FILE]                  runs the lines of FILE (default /etc/rc) as the start-up does, as often as wanted; it
;                              does not nest (a script's "rc" says so), and a "<<" here-document is refused in it
; The start-up chime is one such line (docs/SOUND.md): /etc/rc as shipped has it commented out, so the system
; starts silent.

SH_RC_MAX           equ 1024
SH_RC_COMMENT       equ '#'
SH_RC_LF            equ 10
SH_RC_CR            equ 13

        COMMAND "rc",       sh_rc_command,   "run the lines of a file as /etc/rc is: rc [file] (none: /etc/rc)"
        COMMAND "ifexists", sh_ifexists,     "run a command when a file exists: ifexists <file> <command>"
        COMMAND "ifmissing", sh_ifmissing,   "run a command when a file is missing: ifmissing <file> <command>"

        section .rodata
sh_rc_path          db "/etc/rc", 0
sh_msg_rc_nested    db "sh: rc: a script is running already", 13, 10, 0
sh_msg_ifexists     db "ifexists: usage: ifexists <file> <command>", 13, 10, 0
sh_msg_ifmissing    db "ifmissing: usage: ifmissing <file> <command>", 13, 10, 0

        section .bss
sh_rc_next          resw 1              ; the next line to run
sh_rc_end           resw 1              ; the end of what was read
sh_if_missing       resb 1              ; 1 in ifmissing: the command runs when the file cannot be opened
sh_rc_text          resb SH_RC_MAX

        section .text

; sh_rc_command: the built-in "rc": run the lines of a file.
;   in:  SI = its argument: the file, or empty for /etc/rc
;   out: nothing
sh_rc_command:
        cmp byte [sh_in_rc], 0
        je .free
        mov si, sh_msg_rc_nested
        call puts
        ret
.free:  cmp byte [si], 0
        je sh_rc
        mov bx, si
.end:   inc si                          ; the file's name ends at a space
        cmp byte [si], ' '
        je .cut
        cmp byte [si], 0
        jne .end
.cut:   mov byte [si], 0
        jmp sh_run_file

; sh_ifmissing: the built-in "ifmissing": run the rest of the line when the file cannot be opened.
;   in:  SI = the arguments, as sh_ifexists's
;   out: nothing
sh_ifmissing:
        mov byte [sh_if_missing], 1
        jmp sh_if_file

; sh_ifexists: the built-in "ifexists": run the rest of the line when the file can be opened.
;   in:  SI = the arguments: a file name, spaces, a command line (quoted characters are still hidden: sh_builtin
;        leaves this command's text as it is, the file name is given back here)
;   out: nothing
sh_ifexists:
        mov byte [sh_if_missing], 0

; sh_if_file: the work of ifexists and ifmissing: run the rest of the line when the file's state is the one wanted.
;   in:  SI = the arguments, as sh_ifexists's; sh_if_missing = 1 to run it when the file cannot be opened, 0 when it can
;   out: nothing
sh_if_file:
        cmp byte [si], 0
        je .usage
        mov bx, si
.end:   inc si
        cmp byte [si], ' '
        je .named
        cmp byte [si], 0
        jne .end
.named: cmp byte [si], 0
        je .usage                       ; no command after the name
        mov byte [si], 0
        inc si
        call str_skip_spaces
        cmp byte [si], 0
        je .usage
        push si
        mov si, bx
        call sh_unprotect
        xor cx, cx                      ; O_RDONLY
        call open
        pop si
        jc .missing
        mov bx, ax
        call close
        xor al, al                      ; AL = 0: the file is there
        jmp .test
.missing:
        mov al, 1                       ; AL = 1: it cannot be opened
.test:  cmp al, [sh_if_missing]
        jne .no
        jmp sh_execute                  ; (a line of its own: pipes, redirections and here-documents too)
.no:    ret
.usage: mov si, sh_msg_ifexists
        cmp byte [sh_if_missing], 0
        je .say
        mov si, sh_msg_ifmissing
.say:   call puts
        ret

; sh_rc: run the lines of /etc/rc, if the file is there.
;   in:  nothing
;   out: nothing
sh_rc:
        mov bx, sh_rc_path
; sh_run_file: run the lines of a file as /etc/rc's are run, if the file is there.
;   in:  BX = the file's name
;   out: nothing
sh_run_file:
        mov byte [sh_in_rc], 1
        call sh_run_lines
        mov byte [sh_in_rc], 0
        ret

; sh_run_lines: the work of sh_run_file.
;   in:  BX = the file's name
;   out: nothing
sh_run_lines:
        xor cx, cx                      ; O_RDONLY
        call open
        jc .done
        mov bx, ax
        mov cx, sh_rc_text
        mov dx, SH_RC_MAX
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .done
        add ax, sh_rc_text
        mov [sh_rc_end], ax
        mov word [sh_rc_next], sh_rc_text
.line:  mov si, [sh_rc_next]
        cmp si, [sh_rc_end]
        jae .done
        mov di, sh_line
.copy:  cmp si, [sh_rc_end]
        jae .ended
        lodsb
        cmp al, SH_RC_LF
        je .ended
        cmp al, SH_RC_CR
        je .copy
        cmp di, sh_line + SH_LINE_MAX
        jae .copy                       ; too long: the rest of the line is dropped
        stosb
        jmp .copy
.ended: mov byte [di], 0
        mov [sh_rc_next], si
        mov si, sh_line
        call str_skip_spaces
        cmp byte [si], SH_RC_COMMENT
        je .line
        call sh_expand
        call sh_check_background
        call sh_execute                 ; (an empty line does nothing)
        jmp .line
.done:  ret
