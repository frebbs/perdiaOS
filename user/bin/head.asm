; user/bin/head.asm: /bin/head: print the first lines of a file, or of standard input.
;
; Job: what UNIX's head does: "head [-n count] [file]" prints the first count lines (10 when not given), whole, and
; stops. With no file it reads its standard input; in a pipeline ("cat big | head -n 3") its end closes the pipe, and
; the program writing into it is ended by SIGPIPE (kernel/fs/pipe.inc). The exit status is 1 when the arguments are
; wrong or the file cannot be read.

HEAD_CHUNK          equ 512
HEAD_DEFAULT        equ 10
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, puts, complain, str_equal_nocase, str_parse_uint

        section .rodata
head_name           db "head", 0
head_stdin          db "-", 0
head_opt_lines      db "-n", 0
head_usage          db "head: usage: head [-n <lines>] [file]", 13, 10, 0

        section .bss
head_left           resw 1              ; the lines still to print
head_path           resw 1
head_fd             resw 1
head_buffer         resb HEAD_CHUNK

        section .text

; main: head [-n count] [file].
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        mov word [head_left], HEAD_DEFAULT
        mov word [head_path], head_stdin
        mov word [head_fd], STDIN
        add si, 2                       ; SI = the arguments after the name
        cmp word [si], 0
        je .read
        push si
        mov si, [si]
        mov di, head_opt_lines
        call str_equal_nocase
        pop si
        jc .file
        mov ax, [si + 2]                ; "-n count"
        test ax, ax
        jz .usage
        push si
        mov si, ax
        call str_parse_uint             ; AX = the count
        pop si
        jc .usage
        mov [head_left], ax
        add si, 4
.file:  mov bx, [si]
        test bx, bx
        jz .read
        cmp word [si + 2], 0
        jne .usage                      ; one file at most
        mov [head_path], bx
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov [head_fd], ax
.read:  cmp word [head_left], 0
        je .done
        mov bx, [head_fd]
        mov cx, head_buffer
        mov dx, HEAD_CHUNK
        call read                       ; AX = the bytes read
        jc .failed
        test ax, ax
        jz .done
        mov cx, ax                      ; how much of it to print: up to the last line wanted
        mov si, head_buffer
.byte:  lodsb
        cmp al, 10
        jne .next
        dec word [head_left]
        jz .cut
.next:  loop .byte
.cut:   mov dx, si
        sub dx, head_buffer             ; DX = the bytes to print
        mov bx, STDOUT
        mov cx, head_buffer
        call write
        jnc .read
.done:  xor ax, ax
        ret
.failed:
        mov si, [head_path]
        mov di, head_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, head_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
