; user/bin/mv.asm: /bin/mv: give a file another name.
;
; Job: what UNIX's mv does for one file: "mv old new" renames it with the system call rename (38;
; kernel/fs/ramfs.inc, kernel/fs/vfs_pfs.inc). The files of /tmp can be renamed within /tmp, and the files and
; directories of a pfs volume mounted read-write within the volume: a new name on another file system gives EXDEV
; (UNIX's mv would copy the file there). A file already called new is replaced (an empty directory by a directory);
; NEW is the whole new name: "mv f dir" with a directory dir gives EISDIR. The exit status is 1 when the file cannot be renamed ("mv: /tmp/x: ...").

EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, complain

        section .rodata
mv_name             db "mv", 0
mv_usage            db "mv: usage: mv <old> <new>", 13, 10, 0

        section .text

; main: mv old new.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 3
        jne .usage
        mov bx, [si + 2]
        mov cx, [si + 4]
        mov ax, SYS_rename              ; (the C library has no wrapper for it)
        int SYSCALL_VECTOR
        test ax, ax
        jns .done
        mov si, bx
        mov di, mv_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.done:  xor ax, ax
        ret
.usage: mov si, mv_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
