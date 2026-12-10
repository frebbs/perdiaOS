; user/bin/rm.asm: /bin/rm: remove files.
;
; Job: what UNIX's rm does, without its options: "rm file ..." takes each file's name away with the system call
; unlink (10; kernel/fs/ramfs.inc). The files of /tmp and of a pfs volume mounted read-write can be removed
; (kernel/fs/vfs_pfs.inc): elsewhere the disk is read-only (EROFS), and a directory gives EISDIR (rmdir removes one). A file still open in a program goes once the program closes it. Each name that
; cannot be removed is reported ("rm: /tmp/x: No such file or directory"), and the exit status is then 1.

EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, complain

        section .rodata
rm_name             db "rm", 0
rm_usage            db "rm: usage: rm <file> ...", 13, 10, 0

        section .text

; main: rm file ...
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when a file could not be removed
main:
        cmp cx, 2
        jb .usage
        xor dx, dx                      ; DX = the exit status
.next:  add si, 2
        mov bx, [si]
        test bx, bx
        jz .done
        mov ax, SYS_unlink              ; (the C library has no wrapper for it)
        int SYSCALL_VECTOR
        test ax, ax
        jns .next
        push si
        mov si, bx
        mov di, rm_name
        call complain
        pop si
        mov dx, EXIT_FAILURE
        jmp .next
.done:  mov ax, dx
        ret
.usage: mov si, rm_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
