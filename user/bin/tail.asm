; user/bin/tail.asm: /bin/tail: show the last bytes of a file.
;
; Job: what "tail -c N" does: read a file from its start to its end and print only its last N bytes (at most
; TAIL_MAX). Reading the whole file is what makes it useful as a test of the file systems: every block of a long or
; sparse file is read in turn, through the direct, indirect and double indirect pointers of a pfs inode (and its
; holes as zeros), and only the end, which must come out right, is shown. The last TAIL_MAX bytes read are kept in
; a window: each read goes in after them, and the window is moved down when it overflows.
;   tail -c 25 /mnt/sparse.bin
; The exit status is 1 when the file cannot be read or the arguments are wrong.

TAIL_MAX            equ 1024
TAIL_CHUNK          equ 512
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, close, puts, complain, str_equal_nocase, str_parse_uint

        section .rodata
tail_name           db "tail", 0
tail_opt_bytes      db "-c", 0
tail_usage          db "tail: usage: tail -c <bytes> <file> (bytes: 1 to 1024)", 13, 10, 0

        section .bss
tail_count          resw 1              ; the bytes to show
tail_kept           resw 1              ; the bytes in the window
tail_fd             resw 1
tail_window         resb TAIL_MAX + TAIL_CHUNK

        section .text

; main: tail -c <bytes> <file>.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 4
        jne .usage
        push si
        mov si, [si + 2]
        mov di, tail_opt_bytes
        call str_equal_nocase
        pop si
        jc .usage
        push si
        mov si, [si + 4]
        call str_parse_uint             ; AX = the count
        pop si
        jc .usage
        test ax, ax
        jz .usage
        cmp ax, TAIL_MAX
        ja .usage
        mov [tail_count], ax
        mov bx, [si + 6]                ; the file
        push bx
        xor cx, cx                      ; O_RDONLY
        call open
        pop si
        jc .failed
        mov [tail_fd], ax
.read:  mov bx, [tail_fd]
        mov cx, tail_window
        add cx, [tail_kept]
        mov dx, TAIL_CHUNK
        call read                       ; AX = the bytes read
        jc .close_failed
        test ax, ax
        jz .end
        add ax, [tail_kept]
        mov [tail_kept], ax
        sub ax, TAIL_MAX
        jbe .read
        push si                         ; the window overflows: drop AX bytes from its front
        mov si, tail_window
        add si, ax
        mov di, tail_window
        mov cx, TAIL_MAX
        rep movsb
        pop si
        mov word [tail_kept], TAIL_MAX
        jmp .read
.end:   mov bx, [tail_fd]
        call close
        mov dx, [tail_count]            ; print the last bytes: min(count, kept)
        cmp dx, [tail_kept]
        jbe .print
        mov dx, [tail_kept]
.print: mov cx, tail_window
        add cx, [tail_kept]
        sub cx, dx
        mov bx, STDOUT
        call write
        xor ax, ax
        ret
.close_failed:
        push ax
        mov bx, [tail_fd]
        call close
        pop ax
.failed:
        mov di, tail_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, tail_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
