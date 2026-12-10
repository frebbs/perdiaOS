; user/bin/yes.asm: /bin/yes: print a line again and again, for ever: "y", or the arguments.
;
; Job: as UNIX's yes does, write "y" and a newline over and over, or, when it is given arguments, those arguments
; joined by spaces ("yes no thanks" prints "no thanks" lines). It never ends by itself: it stops when a write fails
; (status 1), or when Ctrl+C is typed at the terminal, which makes the kernel end it as SIGINT would (the shell's $?
; is then 130; kernel/syscall/sys_proc.inc). That makes it the program the short check stops with Ctrl+C.
; The line is put together once, in a buffer, and written with one write per line; the terminal turns its LF into
; CR LF. Arguments longer than the buffer are cut short.

YES_LINE_MAX        equ 128             ; the longest line, its newline included
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC write

        section .rodata
yes_default         db "y", 0

        section .bss
yes_line            resb YES_LINE_MAX

        section .text

; main: build the line, then write it until a write fails.
;   in:  CX = argc, SI = argv
;   out: AX = EXIT_FAILURE, when a write failed
main:
        mov bx, si
        add bx, 2                       ; BX walks argv from argv[1]
        mov di, yes_line
        cmp cx, 1
        ja .word
        mov si, yes_default             ; no arguments: "y"
        call yes_append
        jmp .newline
.word:  mov si, [bx]
        test si, si
        jz .newline
        cmp di, yes_line
        je .first
        mov al, ' '
        call yes_put
.first: call yes_append
        add bx, 2
        jmp .word
.newline:
        mov byte [di], 10
        inc di
        mov dx, di
        sub dx, yes_line                ; DX = the line's length
        mov bx, STDOUT
        mov cx, yes_line
.again: call write
        jnc .again
        mov ax, EXIT_FAILURE
        ret

; yes_append: copy a string to the end of the line, as much of it as fits.
;   in:  SI = the string, DI = the end of the line so far
;   out: DI = the end of the line
yes_append:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call yes_put
        jmp .next
.done:  pop si
        pop ax
        ret

; yes_put: add one character to the line, unless only the newline's room is left.
;   in:  AL = the character, DI = the end of the line so far
;   out: DI = the end of the line
yes_put:
        cmp di, yes_line + YES_LINE_MAX - 1
        jae .full
        stosb
.full:  ret

%include "user/libc/libc_shared.inc"
