; user/wm/term.inc: the terminal windows' sessions: pseudo-terminals, their shells, their keys, their ends.
;
; Job: make each terminal window a TERMINAL EMULATOR on a pseudo-terminal, as a Wayland terminal (foot, kitty) is
; (docs/GUI.md, "A shell in every window"). For a window, the server opens /dev/ptmx (kernel/fs/pty.inc), whose
; terminal is one of /dev/tty2-tty8 (TIOCGPTN gives n: the window is named "ttyn"), and forks a child that closes the
; server's descriptors, starts a session of its own (setsid), opens the terminal as descriptors 0-2, makes it its
; controlling terminal (TIOCSCTTY: its own process group, in the terminal's foreground) and runs /bin/sh as "sh", or
; the command the window was opened for ("exec, launch": its first word is the program, looked for in /bin unless it
; has a "/", its words are argv). The child is the window's FIRST PROCESS; its pid is in vt_t (user/wm/vt.inc).
;
;   OUTPUT: term_read reads every master the server's poll found readable (user/bin/wm.asm, wm_wait) and writes it
;     to the terminal through the ANSI reader (user/wm/ansi.inc), which changes the grid and notes what changed;
;     term_flush then makes the screen match (vt_flush). A FLOOD (a long "cat") is not drawn line by line: a
;     terminal is flushed at once when it has been quiet, but not again until TERM_FLUSH_TICKS jiffies and as long
;     as its last flush took to draw have passed; the server goes on reading meanwhile. So it spends less than half
;     its time drawing a flooding terminal, however slow the machine, and each flush shows all the lines that came
;     since the last (a jump scroll; a whole screen of new text is drawn once, with no scrolling). A typed
;     character is on the screen at once: keys are further apart than flushes.
;   INPUT: term_key writes a key to the focused terminal's master as a terminal sends it: its character (Enter is CR,
;     Ctrl+C 03h: SIGINT from the kernel), or its escape sequence (ESC [ A for Up), which the kernel decodes.
;   THE SIZE: term_size tells the terminal its size in cells (TIOCSWINSZ) each time the window is placed.
;   THE END and THE TITLE: the windows' processes, watched through /dev/procs, are user/wm/term_procs.inc's.

TERM_HOLD           equ 0x01            ; vt_t.session: the first process has ended; the window waits for a key
TERM_KEEP           equ 0x02            ;   opened by a spawn request: it holds whatever its program ended as
TERM_MOUSE          equ 0x04            ;   its program asked for the mouse (ESC [ ? 1000 h; TERM_DRAG and TERM_SGR
                                        ;   beside it: user/wm/term_mouse.inc)
TERM_FILES_MAX      equ 16              ; descriptors a process may have (the kernel's FILES_MAX): the child closes all
TERM_BIN_DIR_SIZE   equ 5               ; "/bin/"
TERM_APPS_SIZE      equ 5               ; "/apps": written before "/bin/" when a program is not in /bin (term_child)
TERM_COMMAND_MAX    equ 127             ; the longest command a window is opened for
TERM_ARGS_MAX       equ 8               ; the words of it passed on as argv
TERM_NO_PROGRAM     equ 127             ; the child's status when its program cannot be run (as the shell's)
TERM_READ_MAX       equ 1024            ; bytes read from a master at a time (the kernel's ring holds as many)
TERM_FLUSH_TICKS    equ 2               ; jiffies from one flush of a terminal to its next, beside what a flush takes
TERM_NO_WAIT        equ 0x7FFF          ; term_flush_wait: no flush is waiting
TERM_KEY_SIZE       equ 5               ; term_keys: a key code and its sequence (4 bytes, zero after a shorter one)
TERM_INT_SIZE       equ 4               ; ioctl's int
ESC                 equ 0x1B

        section .rodata
term_ptmx           db "/dev/ptmx", 0
term_tty            db "/dev/tty"
TERM_TTY_SIZE       equ $ - term_tty
term_sh             db "/bin/sh", 0
term_sh_arg         db "sh", 0
term_bin_dir        db "/bin/"
term_apps           db "/apps"
term_hold_text      db 13, 10, "[press a key to close]", 0
; The keys with no character, as a terminal sends them (the kernel's console reads the same: kernel/console.inc).
term_keys           db WM_KEY_UP, ESC, "[A", 0
                    db WM_KEY_DOWN, ESC, "[B", 0
                    db WM_KEY_RIGHT, ESC, "[C", 0
                    db WM_KEY_LEFT, ESC, "[D", 0
                    db WM_KEY_HOME, ESC, "[1~"
                    db WM_KEY_INSERT, ESC, "[2~"
                    db WM_KEY_DELETE, ESC, "[3~"
                    db WM_KEY_END, ESC, "[4~"
                    db WM_KEY_PGUP, ESC, "[5~"      ; (decided 2026-12-10, step/edit: the editor's keys)
                    db WM_KEY_PGDN, ESC, "[6~"
                    db WM_KEY_F1, ESC, "[P", 0      ; F1-F4 as the console reads them from COM1 (console_esc_final)
                    db WM_KEY_F1 + 1, ESC, "[Q", 0
                    db WM_KEY_F1 + 2, ESC, "[R", 0
                    db WM_KEY_F1 + 3, ESC, "[S", 0
term_keys_end:

        section .data
term_sh_argv        dw term_sh_arg, 0
term_envp           dw 0

        section .bss
term_int            resw 2              ; an ioctl's int (TIOCGPTN, FIONREAD, TIOCGPGRP)
term_status         resw 2              ; wait4's status
term_winsize        resb winsize_t_size
term_slave          resb TERM_TTY_SIZE + 2  ; "/dev/ttyn"
term_path           resw 1              ; the program the child runs,
term_argv           resw 1              ;   and its argv
term_command        resb TERM_APPS_SIZE + TERM_BIN_DIR_SIZE + TERM_COMMAND_MAX + 1  ; room for "/apps", "/bin/", a command
term_name           resb PROC_NAME_MAX  ; term_name_of's answer
term_words          resw TERM_ARGS_MAX + 1
term_buffer         resb TERM_READ_MAX
wm_pollfds          resb (WM_POLL_TERMS + VT_MAX) * pollfd_t_size   ; the server's poll's table, and its answers

        section .text

; term_open: open a terminal window's session: a terminal (vt_open), a pseudo-terminal's master, and the window's
; first process on its terminal (the file's header).
;   in:  DI = the command (zero-terminated, in wm_exec_text), or 0 for a shell
;   out: CF clear and BX = the terminal (its .number is n of ttyn); or CF set when there is no room (no terminal
;        record, no pseudo-terminal, no process or memory)
term_open:
        push ax
        push cx
        push dx
        call vt_open                    ; BX = the terminal
        jc .done
        push bx
        mov bx, term_ptmx
        mov cx, O_RDWR
        call open
        pop bx
        jc .no_master
        mov [bx + vt_t.master], ax
        mov [bx + vt_t.command], di
        push bx
        mov bx, ax
        mov cx, TIOCGPTN
        mov dx, term_int
        call ioctl
        pop bx
        jc .no_child
        mov al, [term_int]
        mov [bx + vt_t.number], al
        call term_program               ; term_path, term_argv
        call term_slave_path
        call fork
        jc .no_child
        test ax, ax
        jz term_child                   ; (the child: it never comes back)
        mov [bx + vt_t.pid], ax
        mov al, [bx + vt_t.number]
        mov ah, 1
        call vt_publish                 ; its grid, for the tests
        clc
        jmp .done
.no_child:
        push bx
        mov bx, [bx + vt_t.master]
        call close
        pop bx
.no_master:
        call vt_close
        stc
.done:  pop dx
        pop cx
        pop ax
        ret

; term_child: the forked child: the terminal as descriptors 0-2 and its controlling terminal, then its program.
; Does not return.
;   in:  term_slave, term_path, term_argv
term_child:
        xor bx, bx
.close: call close                      ; the server's descriptors: not the child's
        inc bx
        cmp bx, TERM_FILES_MAX
        jb .close
        mov ax, SYS_setsid              ; a session of its own, so it may take its terminal (TIOCSCTTY)
        int SYSCALL_VECTOR
        mov bx, term_slave
        mov cx, O_RDWR
        call open                       ; the lowest free descriptor: 0
        jc .failed
        mov cx, 2
.dup:   xor bx, bx
        mov ax, SYS_dup                 ; 1, then 2: the same open file (the C library exports no dup)
        int SYSCALL_VECTOR
        test ax, ax
        js .failed
        loop .dup
        xor bx, bx
        mov cx, TIOCSCTTY
        xor dx, dx
        call ioctl
        jc .failed
        mov bx, [term_path]
        mov cx, [term_argv]
        mov dx, term_envp
        call execve                     ; AX = -errno: it could not be run
        cmp ax, -ENOENT
        jne .complain
        cmp word [term_path], term_command + TERM_APPS_SIZE
        jne .complain                   ; (a path as given: nothing more to try)
        mov si, term_apps               ; not in /bin: "/apps" before it makes /apps/bin/NAME, on the applications disk
        mov di, term_command
        mov cx, TERM_APPS_SIZE
        rep movsb
        mov bx, term_command
        mov cx, [term_argv]
        mov dx, term_envp
        call execve                     ; (the error is said with the path asked for: "/bin/nope")
.complain:
        mov si, [term_path]
        mov di, wm_name
        call complain                   ; "wm: /bin/nope: No such file or directory", in the window
.failed:
        mov bx, TERM_NO_PROGRAM
        call _exit

; term_slave_path: "/dev/ttyn" for a terminal, into term_slave.
;   in:  BX = the terminal
;   out: nothing
term_slave_path:
        push ax
        push cx
        push si
        push di
        mov si, term_tty
        mov di, term_slave
        mov cx, TERM_TTY_SIZE
        rep movsb
        mov al, [bx + vt_t.number]
        add al, '0'
        stosb
        mov byte [di], 0
        pop di
        pop si
        pop cx
        pop ax
        ret

; term_program: the program a window's first process runs: /bin/sh as "sh", or the command its window was opened
; for, its words argv (past TERM_ARGS_MAX dropped) and the first the path, in /bin unless it has a "/" (then /apps/bin).
;   in:  DI = the command, or 0 for a shell
;   out: term_path, term_argv
term_program:
        push ax
        push bx
        push cx
        push si
        push di
        mov word [term_path], term_sh
        mov word [term_argv], term_sh_argv
        test di, di
        jz .done
        mov si, term_bin_dir
        push di
        mov di, term_command + TERM_APPS_SIZE
        mov cx, TERM_BIN_DIR_SIZE
        rep movsb
        pop si                          ; SI = the command
        mov cx, TERM_COMMAND_MAX
        call str_copy                   ; (after "/bin/")
        mov si, term_command + TERM_APPS_SIZE + TERM_BIN_DIR_SIZE
        mov word [term_path], term_command + TERM_APPS_SIZE
        mov word [term_argv], term_words
        mov di, term_words
        mov cx, TERM_ARGS_MAX
.word:  call str_skip_spaces
        cmp byte [si], 0
        je .end
        mov [di], si
        inc di
        inc di
.char:  lodsb
        cmp al, '/'
        jne .cut
        cmp di, term_words + 2
        jne .cut
        mov ax, [term_words]
        mov [term_path], ax             ; a "/" in the first word: the word is the path
.cut:   cmp al, ' '
        je .space
        test al, al
        jnz .char
        jmp .end
.space: mov byte [si - 1], 0
        loop .word
.end:   mov word [di], 0
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; term_close: close a terminal window's session: its master (the terminal hangs up), its grid's entry in the tests'
; table, its record. Its first process, if it still runs, is collected when it ends (term_reap).
;   in:  BX = the terminal (off the screen)
;   out: nothing
term_close:
        push ax
        push bx
        mov al, [bx + vt_t.number]
        xor ah, ah
        call vt_publish
        push bx
        mov bx, [bx + vt_t.master]
        call close
        pop bx
        call vt_close
        pop bx
        pop ax
        ret

; term_size: tell a terminal's pseudo-terminal its size in cells (TIOCSWINSZ), as the window's tile gives it.
;   in:  BX = the terminal
;   out: nothing
term_size:
        push ax
        push bx
        push cx
        push dx
        xor ax, ax
        mov al, [bx + vt_t.rows]
        mov [term_winsize + winsize_t.row], ax
        mov al, [bx + vt_t.cols]
        mov [term_winsize + winsize_t.col], ax
        mov bx, [bx + vt_t.master]
        mov cx, TIOCSWINSZ
        mov dx, term_winsize
        call ioctl
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; term_key: a key for the focused window, when it is a terminal: to its master, as a terminal sends it (the file's
; header). A window that holds closes at any key.
;   in:  AL = the character, AH = the key code
;   out: nothing
term_key:
        pusha
        push ax
        call wm_focused                 ; AL = the window
        mov dx, ax
        pop ax
        jc .done
        push ax
        mov al, dl
        call wm_vt_of                   ; BX = its terminal
        pop ax
        test bx, bx
        jz .done
        test byte [bx + vt_t.session], TERM_HOLD
        jnz .close
        mov si, term_buffer
        mov [si], al
        mov dx, 1                       ; DX = the bytes to send
        test al, al
        jnz .send
        mov si, term_keys               ; no character: its escape sequence
.find:  cmp si, term_keys_end
        jae .done
        cmp [si], ah
        je .found
        add si, TERM_KEY_SIZE
        jmp .find
.found: inc si
        mov dx, TERM_KEY_SIZE - 1
        cmp byte [si + TERM_KEY_SIZE - 2], 0
        jne .send
        dec dx
.send:  mov bx, [bx + vt_t.master]
        mov cx, si
        call write
        jmp .done
.close: call wm_close_terminal
.done:  popa
        ret

; term_read: the output waiting in the terminals' pseudo-terminals the last poll found readable, written to their
; terminals' grids (the file's header, OUTPUT); term_flush shows them.
;   in:  wm_pollfds (the last poll's answers: entry WM_POLL_TERMS + n is terminal n's master), wm_now
;   out: nothing
term_read:
        pusha
        mov bx, vt_table
        mov di, wm_pollfds + WM_POLL_TERMS * pollfd_t_size
.next:  test byte [bx + vt_t.flags], VT_USED
        jz .skip
        test word [di + pollfd_t.revents], POLLIN
        jz .skip
        mov word [di + pollfd_t.revents], 0
        call term_read_one
.skip:  add bx, vt_t_size
        add di, pollfd_t_size
        cmp bx, vt_table_end
        jb .next
        popa
        ret

; term_read_one: the output waiting in one terminal's pseudo-terminal (at most TERM_READ_MAX bytes), written to its grid.
;   in:  BX = the terminal
;   out: CF clear and AX = the bytes taken (0: none was waiting); CF set when its master cannot be read
term_read_one:
        push bx
        push cx
        push dx
        push si
        push di
        push bx
        mov bx, [bx + vt_t.master]
        mov cx, FIONREAD                ; (a look first: a read with nothing there would wait)
        mov dx, term_int
        call ioctl
        pop bx
        jc .done
        xor ax, ax
        mov dx, [term_int]
        test dx, dx
        jz .done                        ; (CF clear)
        cmp dx, TERM_READ_MAX
        jbe .read
        mov dx, TERM_READ_MAX
.read:  push bx
        mov bx, [bx + vt_t.master]
        mov cx, term_buffer
        call read                       ; AX = the bytes
        pop bx
        jc .done
        mov cx, ax
        jcxz .done
        push ax
        PROF_OUTPUT
        mov di, bx                      ; DI = the terminal
        call vt_select
        mov si, term_buffer
.byte:  cmp byte [di + vt_t.ansi_state], ANSI_NORMAL
        jne .slow
        call vt_put_run                 ; plain text, a run at a time (AX = how many it took)
        add si, ax
        sub cx, ax
        jz .fed
.slow:  lodsb
        call ansi_putc
        loop .byte
.fed:   call vt_select                  ; (the one before again)
        pop ax
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; term_flush: make the screen match every terminal that has changed (vt_flush) and whose last flush is long enough
; ago (the file's header, OUTPUT); each flush is timed, for the pace of the next.
;   in:  nothing
;   out: nothing
term_flush:
        push ax
        push bx
        push dx
        mov bx, vt_table
.next:  test byte [bx + vt_t.flags], VT_TOUCHED
        jz .skip
        call wm_jiffies
        call term_flush_due             ; AX = the jiffies until it may be flushed
        test ax, ax
        jg .skip                        ; not yet
        mov dx, [wm_now]
        PROF_FLUSH_BEGIN
        call vt_flush
        PROF_FLUSH_END
        call wm_jiffies
        mov ax, [wm_now]
        mov [bx + vt_t.flushed_at], ax
        sub ax, dx
        mov [bx + vt_t.cost], al        ; (a flush takes far less than 2.5 seconds)
.skip:  add bx, vt_t_size
        cmp bx, vt_table_end
        jb .next
        pop dx
        pop bx
        pop ax
        ret

; term_flush_due: how long until a terminal may be flushed again: its last flush's jiffy and its pace
; (TERM_FLUSH_TICKS and what that flush took), against now.
;   in:  BX = the terminal, wm_now
;   out: AX = the jiffies (0 or less: now)
term_flush_due:
        push dx
        xor ah, ah
        mov al, [bx + vt_t.cost]
        add ax, TERM_FLUSH_TICKS        ; AX = its pace
        mov dx, [wm_now]
        sub dx, [bx + vt_t.flushed_at]  ; DX = the jiffies since (a long time: any large number)
        cmp dx, ax
        jae .now
        sub ax, dx
        pop dx
        ret
.now:   xor ax, ax
        pop dx
        ret

; term_flush_wait: how long until the nearest terminal that has changed may be flushed.
;   in:  wm_now
;   out: AX = the jiffies (0: now), or TERM_NO_WAIT when none has changed
term_flush_wait:
        push bx
        push dx
        mov dx, TERM_NO_WAIT
        mov bx, vt_table
.next:  test byte [bx + vt_t.flags], VT_TOUCHED
        jz .skip
        test byte [bx + vt_t.flags], VT_SHOWN
        jz .skip
        call term_flush_due
        cmp ax, dx
        jae .skip
        mov dx, ax
.skip:  add bx, vt_t_size
        cmp bx, vt_table_end
        jb .next
        mov ax, dx
        pop dx
        pop bx
        ret
