; user/crt/crt0.asm: the start of every program written in C: take the arguments as execve leaves them, call main,
; exit with its result.
;
; Job: what user/libc/crt0.inc's _start is for an assembly program, this file is for a C program (docs/C.md). It is
; assembled into an object file (nasm -f obj, the OMF format Open Watcom's linker reads) and linked second, after the
; object tools/mkpex.py makes with the header's room and the import table, and before the program's own objects.
;
; The program lives in one 64 KB segment, CS = DS = ES = SS (docs/EXECUTABLE.md, "In memory"). The C compiler's
; "small" memory model puts code in the segment _TEXT and everything else in the group DGROUP, and expects
; DS = SS = DGROUP; making _TEXT the first member of DGROUP (here and in mkpex's object) gives code and data one
; set of offsets, so a pointer to a function and a pointer to data are both offsets from the start of the file, as
; in an assembly program. The kernel has already done the rest of C's start-up: the bss and the stack are zeroed
; (C's uninitialised variables start at 0), SP is at the top of the stack, the direction flag is clear.
;
; The kernel starts the program here with SP at argc, then argv's string addresses and a 0, then envp's and a 0
; (docs/EXECUTABLE.md, "How a program starts"). Open Watcom's register convention passes a function's first three
; arguments in AX, DX and BX and returns an int in AX, so main(argc, argv, envp) is called with those three loaded,
; and its int result becomes the exit status of the exit system call.

        cpu 286
        bits 16

        section _TEXT class=CODE public align=1 use16
        section CONST class=DATA public align=2 use16
        section CONST2 class=DATA public align=2 use16
        section _DATA class=DATA public align=2 use16
        section _BSS class=BSS public align=2 use16
        group DGROUP _TEXT CONST CONST2 _DATA _BSS

SYS_exit            equ 1               ; kernel/syscall/calls.inc
SYSCALL_VECTOR      equ 0x80

        global _start, _environ
        extern main_                    ; C's main, as wcc names it: the C name and an underscore after it

        section _TEXT

; _start: where a C program starts (the header's entry): call main(argc, argv, envp), then exit with its result.
; Does not return.
;   in:  SS:SP = argc, above it argv's string addresses and a 0, then envp's and a 0; CS = DS = ES = SS
_start:
        mov bx, sp
        mov ax, [bx]                    ; AX = argc
        lea dx, [bx + 2]                ; DX = argv
        mov bx, ax
        shl bx, 1
        add bx, dx
        add bx, 2                       ; BX = envp: past argv's addresses and its 0
        mov [_environ], bx
        call main_
        mov bx, ax                      ; the exit status
        mov ax, SYS_exit
        int SYSCALL_VECTOR

        section _DATA
_environ            dw 0                ; C's environ (user/include/sys.h): the environment's list of strings
