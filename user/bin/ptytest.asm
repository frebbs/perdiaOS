; user/bin/ptytest.asm: /bin/ptytest: run a shell on a pseudo-terminal and talk to it, as a terminal emulator does.
;
; Job: test /dev/ptmx and the terminals it gives (kernel/fs/pty.inc), as the pty.* test of the short check reads it.
;   ptytest         opens /dev/ptmx, says which terminal it got ("ptytest: /dev/tty2"), sets its size to 24 x 60,
;                   and forks a child that makes that terminal its controlling terminal (TIOCSCTTY), opens it as
;                   descriptors 0-2 and runs /bin/sh. The parent then types at the shell through the master and prints
;                   everything the shell writes back: "echo hello"; "ptytest size" (the shell's child reads the size);
;                   Up and Enter (the line editor's history, from an escape sequence); "yes", whose output it reads
;                   and drops, then Ctrl+C (03h), which must stop yes and bring the prompt back. Last it closes the
;                   master: the terminal hangs up, and the shell must end by SIGHUP (signal 1). It ends with
;                   "ptytest: ok", or "ptytest: FAILED" and exit status 1.
;   ptytest size    prints the size of the terminal on descriptor 0 (TIOCGWINSZ): "ptytest: 24 rows, 60 columns".
; The parent reads only when FIONREAD says there is something (poll would wait for it: kernel/syscall/sys_poll.inc), and takes the shell's output as
; finished once nothing has come for PTYTEST_QUIET_TICKS.

EXIT_FAILURE        equ 1
STDIN_FILENO        equ 0
STDOUT_FILENO       equ 1
STDERR_FILENO       equ 2
PTYTEST_ROWS        equ 24
PTYTEST_COLS        equ 60
PTYTEST_QUIET_TICKS equ 30              ; 0.3 s with nothing from the shell: it has finished
PTYTEST_TICK_NS     equ 10000000        ; a jiffy
PTYTEST_YES_BYTES   equ 1024            ; yes's output read and dropped before Ctrl+C
PTYTEST_BUFFER      equ 256
WAIT_SIGNAL_MASK    equ 0x7F
SIGHUP_NUMBER       equ 1
ESC                 equ 0x1B
CTRL_C              equ 0x03

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, fork, execve, _exit, wait4, nanosleep, puts, put_udec32, \
                    complain, str_match_word, setsid

        section .rodata
arg_size            db "size", 0
path_ptmx           db "/dev/ptmx", 0
path_sh             db "/bin/sh", 0
arg_sh              db "sh", 0
ptytest_name        db "ptytest", 0
text_got            db "ptytest: ", 0
text_rows           db " rows, ", 0
text_cols           db " columns", 13, 10, 0
text_newline        db 13, 10, 0
text_ended          db "ptytest: the shell ended by signal ", 0
text_ok             db "ptytest: ok", 13, 10, 0
text_failed         db "ptytest: FAILED", 13, 10, 0
; What the parent types, each a counted string: the length, then the bytes.
type_echo           db .end - $ - 1, "echo hello", 13
.end:
type_size           db .end - $ - 1, "ptytest size", 13
.end:
type_again          db .end - $ - 1, ESC, "[A", 13
.end:
type_yes            db .end - $ - 1, "yes", 13
.end:
type_intr           db .end - $ - 1, CTRL_C
.end:

        section .data
sh_argv             dw arg_sh, 0
no_strings          dw 0
size_wanted         dw PTYTEST_ROWS, PTYTEST_COLS, 0, 0
tick                dd 0, PTYTEST_TICK_NS

        section .bss
master              resw 1
child               resw 1
number              resd 1
status              resd 1
winsize             resw 4
slave_path          resb 16             ; "/dev/ttyn"
buffer              resb PTYTEST_BUFFER

        section .text

; main: the test the first argument names (none: the shell on a pseudo-terminal).
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        cmp cx, 2
        jb ptytest_shell
        mov si, [si + 2]
        mov di, arg_size
        call str_match_word
        jnc ptytest_size
        jmp ptytest_shell

; ptytest_size: print the size of the terminal on descriptor 0.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
ptytest_size:
        mov bx, STDIN_FILENO
        mov cx, TIOCGWINSZ
        mov dx, winsize
        call ioctl
        jc ptytest_fail
        mov si, text_got
        call puts
        mov ax, [winsize + winsize_t.row]
        call put_number
        mov si, text_rows
        call puts
        mov ax, [winsize + winsize_t.col]
        call put_number
        mov si, text_cols
        call puts
        xor ax, ax
        ret

; ptytest_fail: say why the last call failed and end with EXIT_FAILURE.
;   in:  AX = -errno
;   out: AX = EXIT_FAILURE
ptytest_fail:
        mov si, ptytest_name
        mov di, ptytest_name
        call complain
        mov si, text_failed
        call puts
        mov ax, EXIT_FAILURE
        ret

; ptytest_shell: the shell on a pseudo-terminal (the file's header).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
ptytest_shell:
        mov bx, path_ptmx
        mov cx, O_RDWR
        call open
        jc ptytest_fail
        mov [master], ax
        mov bx, ax
        mov cx, TIOCGPTN
        mov dx, number
        call ioctl
        jc ptytest_fail
        mov bx, [master]
        mov cx, TIOCSWINSZ
        mov dx, size_wanted
        call ioctl
        jc ptytest_fail
        call make_slave_path
        mov si, text_got
        call puts
        mov si, slave_path
        call puts
        mov si, text_newline
        call puts
        call fork
        jc ptytest_fail
        test ax, ax
        jz ptytest_child
        mov [child], ax
        call drain                      ; the prompt
        mov si, type_echo
        call type_and_drain
        mov si, type_size
        call type_and_drain
        mov si, type_again
        call type_and_drain
        mov si, type_yes
        call type
        call drop_output
        mov si, type_intr
        call type_and_drain
        mov bx, [master]
        call close                      ; the terminal hangs up
        mov bx, [child]
        mov cx, status
        xor dx, dx
        xor si, si
        call wait4
        jc ptytest_fail
        mov si, text_ended
        call puts
        mov ax, [status]
        and ax, WAIT_SIGNAL_MASK
        push ax
        call put_number
        mov si, text_newline
        call puts
        pop ax
        cmp ax, SIGHUP_NUMBER
        jne .failed
        mov si, text_ok
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov ax, EXIT_FAILURE
        ret

; ptytest_child: the forked child: the terminal as descriptors 0-2 and as its controlling terminal, then /bin/sh.
; Does not return.
;   in:  slave_path, master
ptytest_child:
        mov bx, STDIN_FILENO
        call close
        mov bx, STDOUT_FILENO
        call close
        mov bx, STDERR_FILENO
        call close
        call setsid                     ; a session of its own, so it may take the terminal (TIOCSCTTY)
        mov cx, 3
.open:  push cx
        mov bx, slave_path
        mov cx, O_RDWR
        call open                       ; the lowest free descriptor: 0, then 1, then 2
        pop cx
        jc .failed
        loop .open
        mov bx, STDIN_FILENO
        mov cx, TIOCSCTTY
        xor dx, dx
        call ioctl
        jc .failed
        mov bx, [master]
        call close                      ; (a copy: the master stays open, its owner is the parent)
        mov bx, path_sh
        mov cx, sh_argv
        mov dx, no_strings
        call execve
.failed:
        mov bx, EXIT_FAILURE
        call _exit

; make_slave_path: "/dev/tty" and the number TIOCGPTN gave (1-9), into slave_path.
;   in:  number
;   out: slave_path; AX, CX, SI, DI changed
make_slave_path:
        mov si, path_ptmx
        mov di, slave_path
        mov cx, 5                       ; "/dev/"
        rep movsb
        mov ax, "tt"
        stosw
        mov al, "y"
        stosb
        mov al, [number]
        add al, "0"
        stosb
        mov byte [di], 0
        ret

; put_number: AX in decimal.
;   in:  AX = the number
;   out: nothing
put_number:
        push cx
        push dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        ret

; type: write a counted string to the master.
;   in:  SI = the string (its length first)
;   out: AX, BX, CX, DX changed
type:
        mov bx, [master]
        mov dl, [si]
        xor dh, dh
        lea cx, [si + 1]
        call write
        ret

; type_and_drain: type, then print the shell's answer.
;   in:  SI = the string (its length first)
;   out: AX, BX, CX, DX, BP changed
type_and_drain:
        call type
        jmp drain

; drain: print what the shell writes until it has been quiet for PTYTEST_QUIET_TICKS.
;   in:  nothing
;   out: AX, BX, CX, DX, BP changed
drain:
        xor bp, bp                      ; BP = the quiet ticks so far
.look:  call waiting                    ; AX = the bytes waiting
        test ax, ax
        jz .quiet
        mov dx, ax
        cmp dx, PTYTEST_BUFFER
        jbe .read
        mov dx, PTYTEST_BUFFER
.read:  mov bx, [master]
        mov cx, buffer
        call read
        jc .done
        mov dx, ax
        mov bx, STDOUT_FILENO
        mov cx, buffer
        call write
        xor bp, bp
        jmp .look
.quiet: inc bp
        cmp bp, PTYTEST_QUIET_TICKS
        jae .done
        mov bx, tick
        xor cx, cx
        call nanosleep
        jmp .look
.done:  ret

; drop_output: read PTYTEST_YES_BYTES of the shell's output and print none of it (yes's lines).
;   in:  nothing
;   out: AX, BX, CX, DX, BP changed
drop_output:
        xor bp, bp                      ; BP = the bytes dropped
.read:  mov bx, [master]
        mov cx, buffer
        mov dx, PTYTEST_BUFFER
        call read
        jc .done
        add bp, ax
        cmp bp, PTYTEST_YES_BYTES
        jb .read
.done:  ret

; waiting: the bytes the master has to read (FIONREAD).
;   in:  nothing
;   out: AX = the count (0 when the call fails)
waiting:
        mov bx, [master]
        mov cx, FIONREAD
        mov dx, number
        call ioctl
        mov ax, 0
        jc .done
        mov ax, [number]
.done:  ret

%include "user/libc/libc_shared.inc"
