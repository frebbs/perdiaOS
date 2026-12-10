; user/bin/chvt.asm: /bin/chvt: switch the screen, as Linux's chvt does.
;
; Job: "chvt 7" shows the window manager's screen, "chvt 1" the full-screen console, through ioctl(0, VT_ACTIVATE, n)
; on the terminal: the same switch as Ctrl+Alt+Fn or Alt+Shift+Fn, for when those keys do not reach perdiaOS (an
; emulator's host may take them). A screen perdiaOS does not have is reported ("chvt: 3: Invalid argument").

EXIT_FAILURE        equ 1
STDIN_FILENO        equ 0

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC ioctl, puts, complain, str_parse_uint

        section .rodata
chvt_name           db "chvt", 0
chvt_usage          db "usage: chvt <n>   (1: the console, 7: the window manager)", 13, 10, 0

        section .text

; main: switch to the screen given.
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        cmp cx, 2
        jne .usage
        mov si, [si + 2]
        push si
        call str_parse_uint             ; AX = n
        pop di
        jc .usage
        cmp byte [si], 0
        jne .usage
        mov si, di                      ; the argument, for the message
        mov dx, ax
        mov bx, STDIN_FILENO
        mov cx, VT_ACTIVATE
        call ioctl
        jc .failed
        xor ax, ax
        ret
.failed:
        mov di, chvt_name
        call complain                   ; "chvt: 3: Invalid argument"
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, chvt_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
