; user/bin/hello.asm: /bin/hello, the first program: it greets, and shows the arguments it was given.
;
; Job: show that a program file can be loaded and run, and that its arguments reach it as Linux passes them: argc,
; then argv, a list of string addresses (argv[0] is the name it was run by). Run as "hello one two" it prints
;   Hello from /bin/hello
;   argv[0] = hello
;   argv[1] = one
;   argv[2] = two
; and exits with status 0.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_newline, put_udec32

        section .rodata
hello_text          db "Hello from /bin/hello", 0
argv_open           db "argv[", 0
argv_close          db "] = ", 0

        section .text

; main: greet, then print each argument on a line of its own.
;   in:  CX = argc, SI = argv
;   out: AX = 0
main:
        mov bx, si                      ; BX walks argv
        mov si, hello_text
        call puts
        call put_newline
        xor ax, ax                      ; AX = the argument's number
.next:  cmp word [bx], 0
        je .done
        mov si, argv_open
        call puts
        push cx
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop cx
        mov si, argv_close
        call puts
        mov si, [bx]
        call puts
        call put_newline
        add bx, 2
        inc ax
        jmp .next
.done:  xor ax, ax
        ret

%include "user/libc/libc_shared.inc"
