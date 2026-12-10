; user/sh/exec.inc: running programs: a command that is not built in is a program file, run as UNIX shells run one.
;
; Job: when a line's first word is not a built-in command, the shell runs a program. A word with a "/" in it is a
; path ("/bin/hello", "/etc/motd"); any other word is looked for in /bin ("hello" runs /bin/hello), and when it is not
; there, in /apps/bin, the applications disk's programs (docs/DISK.md; "snake" runs /apps/bin/snake). The line's
; words become the program's arguments, argv (argv[0] is the word as typed). The shell:
;   1. calls fork: from then on a child process runs this same code, in a copy of the shell's memory;
;   2. the child puts itself in a process group of its own (setpgid; the parent does the same for it, so it does
;      not matter which runs first), lets SIGINT end it again (the shell ignores it, and that would be inherited),
;      and calls execve, which replaces it with the program;
;   3. the shell makes the child's group the terminal's foreground group (tcsetpgrp), so Ctrl+C reaches the
;      program and not the shell; calls wait4 until the child has ended (its exit status is "$?") or stopped
;      (Ctrl+Z), and takes the terminal back (user/sh/jobs.inc: a job). A program run with "&" is not waited for.
; If execve fails, the child itself says why and exits: "sh: x: command not found" (status 127, as other shells)
; when there is no such file, "sh: x: /lib/libnone.so: No such file or directory" (127, as Linux's loader) when a
; shared library the program imports is missing, "sh: x: Exec format error" (126) when the file is not a program, and the error's
; text (126) for anything else. A program that runs says what it says; the shell adds nothing.
;
; Quotes are taken out of the line by sh_expand too (user/sh/quote.inc). "$?" anywhere in a line is replaced by the
; last command's exit status, in decimal (sh_expand), before the line is run: "false" then "echo $?" prints 1. Built-in commands leave the status as it was.

SH_ARGS_MAX         equ 16              ; words on a line beyond this are not passed on
SH_IMPORTS_MAX      equ 256             ; the header and import table sh_missing_library reads
SH_LIB_DIR_LEN      equ 5               ; "/lib/"
EXIT_NOT_FOUND      equ 127             ; the statuses shells give when a command cannot be run
EXIT_CANNOT_RUN     equ 126
WAIT_SIGNAL_MASK    equ 0x7F            ; the wait status: a signal's number in bits 0-6, else the exit code in 8-15
EXIT_BY_SIGNAL      equ 128             ; $? for a program ended by a signal: 128 + its number

        section .rodata
sh_name             db "sh", 0
sh_bin_dir          db "/bin/", 0
sh_lib_dir          db "/lib/", 0
sh_apps_dir         db "/apps/bin/", 0
sh_envp             dw 0                ; the environment: empty for now

        section .bss
sh_expanded         resb SH_LINE_MAX * 3 / 2 + 2    ; each 2-character "$?" may become 3 digits
sh_argv             resw SH_ARGS_MAX + 1
sh_path             resb SH_LINE_MAX + 11           ; "/bin/" or "/apps/bin/" and a name
sh_apps_tried       resb 1                          ; a child: /apps/bin was tried (sh_apps_path)
sh_imports          resb SH_IMPORTS_MAX             ; a program's header and import table (sh_missing_library)
sh_library          resb SH_LIB_DIR_LEN + PEX_LIBNAME_SIZE  ; "/lib/" and a library's name
sh_wait_status      resw 2              ; wait4's int
sh_child_pid        resw 1
sh_status           resb 1              ; the last command's exit status: $?

        section .text

; sh_expand: copy a line into sh_expanded, with each "$?" replaced by the last command's exit status.
;   in:  SI = the line (zero-terminated)
;   out: SI = the expanded line
sh_expand:
        push ax
        push dx
        push di
        mov di, sh_expanded
        xor dl, dl                      ; DL = the quote that is open: 0, ' or " (user/sh/quote.inc)
.next:  lodsb
        test al, al
        jz .end
        test dl, dl
        jnz .quoted
        cmp al, "'"
        je .open
        cmp al, '"'
        je .open
.dollar:
        cmp al, '$'
        jne .put
        cmp byte [si], '?'
        jne .put
        inc si
        mov al, [sh_status]
        call sh_put_status
        jmp .next
.open:  mov dl, al
        jmp .next
.quoted:
        cmp al, dl
        je .close
        cmp al, '$'
        jne .hide
        cmp dl, '"'
        je .dollar                      ; (inside "..." "$?" still counts)
.hide:  call sh_protect_char            ; a character that would be syntax is kept as a code
.put:   stosb
        jmp .next
.close: xor dl, dl
        jmp .next
.end:   mov byte [di], 0
        mov si, sh_expanded
        test dl, dl
        jz .done
        mov byte [di], 0
        mov byte [sh_expanded], 0       ; an open quote: nothing runs
        mov si, sh_msg_quote
        call puts
        mov byte [sh_status], EXIT_SYNTAX
        mov si, sh_expanded
.done:  pop di
        pop dx
        pop ax
        ret

; sh_put_status: write a number from 0 to 255 in decimal.
;   in:  AL = the number, DI = where the digits go
;   out: DI past the digits
sh_put_status:
        push ax
        push bx
        push cx
        xor ah, ah
        mov bl, 10
        xor cx, cx
.divide:
        div bl                          ; AL = AX / 10, AH = the digit
        mov bl, ah
        add bl, '0'
        push bx                         ; the digits come out last first
        mov bl, 10
        inc cx
        xor ah, ah
        test al, al
        jnz .divide
.digit: pop ax                          ; AL = a digit's character
        stosb
        loop .digit
        pop cx
        pop bx
        pop ax
        ret

; sh_run: run a program: the line's first word names it, and all its words are its arguments.
;   in:  SI = the line, at the program's name
;   out: nothing (sh_status = the program's exit status)
sh_run:
        call sh_split
        call sh_program_path
        mov si, [sh_argv]
        call sh_job_new                 ; the program is a job (user/sh/jobs.inc)
        call fork
        jc .failed
        test ax, ax
        jz sh_child                     ; the child: it never comes back here
        mov [sh_child_pid], ax          ; the parent: AX = the child's pid
        xor di, di
        call sh_job_add
        mov bx, ax
        mov cx, ax
        call setpgid                    ; the child leads a process group of its own
        cmp byte [sh_background], 0
        jne sh_job_started              ; "&": not waited for (user/sh/jobs.inc)
        jmp sh_foreground               ; until it ends or stops
.failed:
        mov bx, [sh_job]                ; its place is free again
        test bx, bx
        jz .said
        mov byte [bx + sh_job_t.state], 0
.said:  mov di, sh_name
        mov si, [sh_argv]
        call complain
        mov byte [sh_status], EXIT_CANNOT_RUN
        ret

; sh_take_status: keep a program's wait status as $?: its exit code, or 128 and the signal that ended it (said, as
; bash says it: sh_signal_message).
;   in:  sh_wait_status
;   out: nothing (sh_status); AX changed
sh_take_status:
        mov ax, [sh_wait_status]
        test al, WAIT_SIGNAL_MASK
        jz .exited
        and al, WAIT_SIGNAL_MASK
        call sh_signal_message
        add al, EXIT_BY_SIGNAL
        mov ah, al
.exited:
        mov [sh_status], ah
        ret

; sh_signal_message: say what ended a program, as bash does ("Segmentation fault"); nothing for SIGINT, whose ^C
; the terminal has already shown.
;   in:  AL = the signal's number
;   out: nothing
sh_signal_message:
        push si
        call sh_signal_text
        jc .done                        ; a signal without a message
        call puts
        call put_newline
.done:  pop si
        ret

; sh_signal_text: bash's message for a signal.
;   in:  AL = the signal's number
;   out: CF clear and SI = the message; or CF set when the signal has none here
sh_signal_text:
        push bx
        mov bx, sh_signal_names
.next:  cmp byte [bx], 0
        je .none
        cmp [bx], al
        je .found
        add bx, 3
        jmp .next
.found: mov si, [bx + 1]
        pop bx
        clc
        ret
.none:  pop bx
        stc
        ret

        section .rodata
; (signal, message) pairs, ending with signal 0: the messages are bash's.
sh_signal_names:
        db 3
        dw sig_quit
        db 4
        dw sig_ill
        db 8
        dw sig_fpe
        db 9
        dw sig_kill
        db 11
        dw sig_segv
        db 15
        dw sig_term
        db 0
sig_quit            db "Quit", 0
sig_ill             db "Illegal instruction", 0
sig_fpe             db "Floating point exception", 0
sig_kill            db "Killed", 0
sig_segv            db "Segmentation fault", 0
sig_term            db "Terminated", 0

        section .text

; sh_child: the child's half of sh_run: a process group of its own, SIGINT's default action back, the line's
; redirections (user/sh/pipe.inc), then become the program, or say why not and exit. Does not return.
;   in:  sh_path, sh_argv = the program and its arguments
sh_child:
        xor bx, bx
        xor cx, cx
        call setpgid                    ; its own group (the parent does the same: whichever runs first)
        call sh_child_signals           ; the shell ignores SIGINT and the job-control signals; the program must not
        call sh_redirect
        mov bx, EXIT_REDIRECT
        jc sh_exec.exit                 ; (said already)
; sh_exec: become the program, or say why not and exit (sh_child's end, and a pipeline child's).
; Does not return.
;   in:  sh_path, sh_argv
sh_exec:
        mov bx, sh_path
        mov cx, sh_argv
        mov dx, sh_envp
        call execve                     ; back here only if it failed: AX = -errno
        mov si, [sh_argv]
        mov bx, EXIT_NOT_FOUND
        cmp ax, -ENOENT
        jne .library
        push ax
        call sh_apps_path
        pop ax
        jnc sh_exec                     ; (the same program in /apps/bin)
        call sh_not_found
        jmp .exit
.library:
        cmp ax, -ELIBACC
        jne .cannot
        call sh_missing_library         ; (127 too, as Linux's loader exits with)
        jmp .exit
.cannot:
        mov bx, EXIT_CANNOT_RUN
        mov di, sh_name
        call complain
.exit:  call _exit

; sh_apps_path: a program that was not in /bin may be on the applications disk: make sh_path /apps/bin/ and the
; word, once, in a child that is going to give up. A word with a "/" in it is a path as given: nothing is tried.
;   in:  sh_path = the program as it was tried, sh_argv = the words
;   out: CF clear when sh_path is the new path to try; CF set when there is nothing more to try
sh_apps_path:
        push cx
        push si
        push di
        cmp byte [sh_apps_tried], 0
        jne .none
        mov byte [sh_apps_tried], 1
        mov si, [sh_argv]
.slash: lodsb
        cmp al, '/'
        je .none
        test al, al
        jnz .slash
        mov di, sh_path
        mov si, sh_apps_dir
        mov cx, SH_LINE_MAX
        call str_copy
        add di, cx
        mov si, [sh_argv]
        mov cx, SH_LINE_MAX
        call str_copy
        clc
        jmp .done
.none:  stc
.done:  pop di
        pop si
        pop cx
        ret

; sh_missing_library: say which library a program could not be started without, as Linux's loader does: read the
; program's import table (docs/LIBRARIES.md) and name the first library that cannot be opened in /lib: "sh: nolib:
; /lib/libnone.so: No such file or directory". When none can be named, the error's own text.
;   in:  sh_path = the program, SI = its name as typed
;   out: nothing
sh_missing_library:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, sh_path                 ; the header and as much of the import table as the buffer holds
        xor cx, cx
        call open
        jc .unknown
        mov bx, ax
        mov cx, sh_imports
        mov dx, SH_IMPORTS_MAX
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .unknown
        mov di, sh_imports              ; DI = the end of the table, or of what was read of it
        add di, ax
        mov ax, [sh_imports + pex_header_t.imports_size]
        add ax, sh_imports + pex_header_t_size
        cmp ax, di
        jae .walk
        mov di, ax
.walk:  mov si, sh_imports + pex_header_t_size
.record:
        lea ax, [si + pex_import_t_size]
        cmp ax, di
        ja .unknown
        call sh_library_path            ; "/lib/" and the record's name, in sh_library
        push si
        mov bx, sh_library
        xor cx, cx
        call open
        jc .missing
        mov bx, ax
        call close
        pop si
        mov ax, [si + pex_import_t.count]
        shl ax, 1
        shl ax, 1
        add si, ax
        add si, pex_import_t_size
        jmp .record
.missing:
        pop si
        push ax
        mov si, sh_name
        call puts
        call put_separator
        pop ax
        mov di, [sh_argv]               ; "sh: nolib: /lib/libnone.so: <the error>"
        mov si, sh_library
        call complain
        jmp .done
.unknown:
        mov ax, ELIBACC
        mov di, sh_name
        mov si, [sh_argv]
        call complain
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; sh_library_path: the file of the library an import record names: "/lib/" and the name, in sh_library.
;   in:  SI = the record
;   out: nothing
sh_library_path:
        push cx
        push si
        push di
        mov di, sh_library
        push si
        mov si, sh_lib_dir
        mov cx, SH_LIB_DIR_LEN
        call str_copy
        add di, cx
        pop si
        mov cx, PEX_LIBNAME_SIZE - 1
        call str_copy
        pop di
        pop si
        pop cx
        ret

; sh_split: cut a line into words in place (a zero after each), and list them in sh_argv, ending with 0.
;   in:  SI = the line (its first word is not empty)
;   out: nothing
sh_split:
        push ax
        push cx
        push si
        push di
        mov di, sh_argv
        mov cx, SH_ARGS_MAX
.word:  call str_skip_spaces
        cmp byte [si], 0
        je .done
        jcxz .done
        mov [di], si
        add di, 2
        dec cx
.chars: lodsb
        test al, al
        jz .last
        cmp al, ' '
        jne .chars
        mov byte [si - 1], 0
        jmp .word
.last:  dec si                          ; back onto the zero
        jmp .word
.done:  mov word [di], 0
        mov di, sh_argv                 ; quoted characters back as typed (user/sh/quote.inc)
.each:  mov si, [di]
        test si, si
        jz .unquoted
        call sh_unprotect
        add di, 2
        jmp .each
.unquoted:
        pop di
        pop si
        pop cx
        pop ax
        ret

; sh_program_path: the file to run, in sh_path: argv[0] itself when it has a "/", else /bin/ and argv[0].
;   in:  nothing (sh_argv is filled)
;   out: nothing
sh_program_path:
        push ax
        push cx
        push si
        push di
        mov di, sh_path
        mov si, [sh_argv]
.slash: lodsb                           ; is there a "/" in the name?
        cmp al, '/'
        je .copy_name
        test al, al
        jnz .slash
        mov si, sh_bin_dir
        mov cx, SH_LINE_MAX
        call str_copy
        add di, cx
.copy_name:
        mov si, [sh_argv]
        mov cx, SH_LINE_MAX
        call str_copy
        pop di
        pop si
        pop cx
        pop ax
        ret
