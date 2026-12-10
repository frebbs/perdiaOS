; user/bin/filetest.asm: /bin/filetest, a test program: open files shared and counted, pipes, lseek, /tmp's names.
;
; Job: let the short check see, from a program, what kernel/fs/files.inc, kernel/fs/pipe.inc and kernel/fs/ramfs.inc
; promise. Each step prints "filetest: <step> ok", or "BAD" (and the program's status is then 1):
;   dup      two descriptors of one open file (dup) share its position;
;   fork     a child's read moves the parent's position: fork shares the open file;
;   lseek    SEEK_SET, SEEK_CUR and SEEK_END on a file of /tmp; a write past the end leaves zeros before it;
;   append   O_APPEND writes at the end, wherever the position was;
;   unlink   a file unlinked while open is gone by name but still read through its descriptor;
;   rename   a file of /tmp renamed is found by its new name only; a new name outside /tmp is EXDEV;
;   pipe     a child's write comes out of the read end, then the end of the file once the writers are gone;
;            lseek on a pipe is ESPIPE, and fstat says it is a FIFO;
;   sigpipe  a write to a pipe nobody reads ends the writer by SIGPIPE;
;   fd0      /dev/fd0 read at 510 (lseek) gives the boot sector's last two bytes, 55h AAh;
;   fchdir   an open directory ("/ETC") read by getdents first becomes the current one, named as its entry spells it
;            ("/etc");
;   fatend   a read at the end of a file of the floppy, and one past it, gives 0 bytes (no disk bytes);
;   slash    a path that ends in "/" after a file is ENOTDIR ("/etc/motd/"), after a directory it is fine ("/etc/").
; The calls the C library does not export (dup, pipe, lseek, unlink, rename) are made with INT 80h here.

EXIT_FAILURE        equ 1
FT_BUFFER           equ 32
FT_DENTS            equ 128             ; room for a few directory entries (getdents)
FT_PAST_END         equ 100             ; how far past a file's end the fatend step seeks
FT_INT_SIZE         equ 4
FT_HOLE             equ 20              ; where the lseek step writes past the end
WAIT_SIGNAL_MASK    equ 0x7F
BOOT_SIGNATURE      equ 0xAA55          ; a boot sector's last word
BOOT_SIGNATURE_AT   equ 510

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, fstat, fork, _exit, wait4, puts, getcwd, chdir, getdents, stat

        section .rodata
; Pairs of (the step's name, its routine: CF set when it failed); the list ends with 0.
ft_steps:
        dw name_dup,     step_dup
        dw name_fork,    step_fork
        dw name_lseek,   step_lseek
        dw name_append,  step_append
        dw name_unlink,  step_unlink
        dw name_rename,  step_rename
        dw name_pipe,    step_pipe
        dw name_sigpipe, step_sigpipe
        dw name_fd0,     step_fd0
        dw name_fchdir,  step_fchdir
        dw name_fatend,  step_fatend
        dw name_slash,   step_slash
        dw 0
name_dup            db "dup", 0
name_fork           db "fork", 0
name_lseek          db "lseek", 0
name_append         db "append", 0
name_unlink         db "unlink", 0
name_rename         db "rename", 0
name_pipe           db "pipe", 0
name_sigpipe        db "sigpipe", 0
name_fd0            db "fd0", 0
name_fchdir         db "fchdir", 0
name_fatend         db "fatend", 0
name_slash          db "slash", 0
path_motd_slash     db "/etc/motd/", 0
path_etc_slash      db "/etc/", 0
path_etc            db "/ETC", 0
path_root           db "/", 0
text_etc            db "/etc", 0
TEXT_ETC_SIZE       equ $ - text_etc
text_step           db "filetest: ", 0
text_ok             db " ok", 13, 10, 0
text_bad            db " BAD", 13, 10, 0
path_motd           db "/etc/motd", 0
path_file           db "/tmp/ft", 0
path_old            db "/tmp/ft-old", 0
path_new            db "/tmp/ft-new", 0
path_outside        db "/etc/ft", 0
path_fd0            db "/dev/fd0", 0
digits              db "0123456789"
DIGITS_SIZE         equ $ - digits
text_ping           db "ping"
PING_SIZE           equ $ - text_ping

        section .bss
ft_status           resw 1
ft_fd               resw 1
ft_fd2              resw 1
ft_fds              resb 2 * FT_INT_SIZE
ft_wait             resw 2
ft_buffer           resb FT_BUFFER
ft_stat             resb stat_t_size
ft_dents            resb FT_DENTS

        section .text

; main: run every step and say how each went.
;   in:  nothing
;   out: AX = the exit status: 0, or 1 when a step failed
main:
        mov bx, ft_steps
.step:  mov si, [bx]
        test si, si
        jz .done
        push bx
        call [bx + 2]
        pop bx
        pushf
        push si
        mov si, text_step
        call puts
        pop si
        mov si, [bx]
        call puts
        mov si, text_ok
        popf
        jnc .say
        mov si, text_bad
        mov word [ft_status], EXIT_FAILURE
.say:   call puts
        add bx, 4
        jmp .step
.done:  mov ax, [ft_status]
        ret

; ft_lseek: lseek(fd, offset, whence), by INT 80h.
;   in:  BX = the descriptor, DX:CX = the offset, SI = whence
;   out: DX:AX = the new position (DX negative: -errno in AX)
ft_lseek:
        mov ax, SYS_lseek
        int SYSCALL_VECTOR
        ret

; ft_where: a descriptor's position (lseek by 0 from SEEK_CUR).
;   in:  BX = the descriptor
;   out: AX = the position's low word; CF set when its high word is not 0 (or it failed)
ft_where:
        push cx
        push dx
        push si
        xor cx, cx
        xor dx, dx
        mov si, SEEK_CUR
        call ft_lseek
        test dx, dx
        pop si
        pop dx
        pop cx
        jnz ft_bad
        ret

; ft_bad: a step's failure (a tail of each).
;   in:  nothing
;   out: CF set
ft_bad:
        stc
        ret

; ft_open: open a path, kept in ft_fd.
;   in:  BX = the path, CX = the flags
;   out: CF clear and AX = ft_fd = the descriptor; or CF set
ft_open:
        call open
        mov [ft_fd], ax
        ret

; step_dup: two descriptors of one open file share its position.
;   in:  nothing
;   out: CF set when it failed
step_dup:
        mov bx, path_motd
        xor cx, cx
        call ft_open
        jc .done
        mov bx, ax
        mov ax, SYS_dup
        int SYSCALL_VECTOR
        mov [ft_fd2], ax
        test ax, ax
        js .close
        mov cx, ft_buffer
        mov dx, 5
        call read                       ; 5 bytes through the first,
        mov bx, [ft_fd2]
        call read                       ; 5 through the second:
        call ft_where                   ; it is at 10
        jc .close2
        cmp ax, 10
        je .close2
        stc
.close2:
        pushf
        call close
        popf
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; step_fork: a forked child's read moves its parent's position.
;   in:  nothing
;   out: CF set when it failed
step_fork:
        mov bx, path_motd
        xor cx, cx
        call ft_open
        jc .done
        call fork
        jc .close
        test ax, ax
        jnz .parent
        mov bx, [ft_fd]                 ; the child reads 7 bytes and ends
        mov cx, ft_buffer
        mov dx, 7
        call read
        xor bx, bx
        call _exit
.parent:
        call ft_reap
        mov bx, [ft_fd]
        call ft_where
        jc .close
        cmp ax, 7
        je .close
        stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; ft_reap: wait for the child just made.
;   in:  AX = its pid
;   out: ft_wait = its wait status
ft_reap:
        push bx
        push cx
        push dx
        push si
        mov bx, ax
        mov cx, ft_wait
        xor dx, dx
        xor si, si
        call wait4
        pop si
        pop dx
        pop cx
        pop bx
        ret

; step_lseek: SEEK_SET, SEEK_END and a write past the end, on a new file of /tmp.
;   in:  nothing
;   out: CF set when it failed
step_lseek:
        mov bx, path_file
        mov cx, O_RDWR | O_CREAT | O_TRUNC
        call ft_open
        jc .done
        mov bx, ax
        mov cx, digits
        mov dx, DIGITS_SIZE
        call write                      ; "0123456789"
        mov cx, 3                       ; at 3 from the start: "34"
        xor dx, dx
        mov si, SEEK_SET
        call ft_read2
        cmp word [ft_buffer], "34"
        jne .bad
        mov cx, -2                      ; 2 before the end: "89"
        mov dx, -1
        mov si, SEEK_END
        call ft_read2
        cmp word [ft_buffer], "89"
        jne .bad
        mov cx, FT_HOLE                 ; past the end: a byte at 20,
        xor dx, dx
        mov si, SEEK_SET
        call ft_lseek
        mov cx, digits
        mov dx, 1
        call write
        mov cx, FT_HOLE - 2             ; and zeros before it
        xor dx, dx
        mov si, SEEK_SET
        call ft_read2
        cmp word [ft_buffer], 0
        jne .bad
        mov cx, ft_stat
        call fstat
        cmp word [ft_stat + stat_t.size], FT_HOLE + 1
        je .close
.bad:   stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; ft_read2: move ft_fd's position and read 2 bytes there into ft_buffer.
;   in:  DX:CX = the offset, SI = whence
;   out: nothing; AX, CX, DX changed
ft_read2:
        push bx
        mov bx, [ft_fd]
        call ft_lseek
        mov cx, ft_buffer
        mov dx, 2
        call read
        pop bx
        ret

; step_append: a write with O_APPEND goes to the end, though the position was moved to the start.
;   in:  nothing
;   out: CF set when it failed
step_append:
        mov bx, path_file
        mov cx, O_RDWR | O_APPEND
        call ft_open
        jc .done
        xor cx, cx
        xor dx, dx
        mov si, SEEK_SET
        call ft_read2                   ; (at 2 now)
        mov bx, [ft_fd]
        mov cx, digits + 9
        mov dx, 1
        call write                      ; "9", at the end: at 21
        call ft_where
        jc .close
        cmp ax, FT_HOLE + 2
        je .close
        stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; step_unlink: a file unlinked while open is gone by name, and still read through its descriptor.
;   in:  nothing
;   out: CF set when it failed
step_unlink:
        mov bx, path_file
        xor cx, cx
        call ft_open
        jc .done
        mov bx, path_file
        mov ax, SYS_unlink
        int SYSCALL_VECTOR
        test ax, ax
        jnz .bad
        mov bx, path_file
        xor cx, cx
        call open
        jnc .bad                        ; (found: it should not be)
        cmp ax, -ENOENT
        jne .bad
        mov cx, 5
        xor dx, dx
        mov si, SEEK_SET
        call ft_read2
        cmp word [ft_buffer], "56"
        je .close
.bad:   stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; step_rename: a file renamed in /tmp is found by its new name only; a new name outside /tmp is EXDEV.
;   in:  nothing
;   out: CF set when it failed
step_rename:
        mov bx, path_old
        mov cx, O_WRONLY | O_CREAT
        call ft_open
        jc .done
        mov bx, ax
        call close
        mov bx, path_old
        mov cx, path_new
        mov ax, SYS_rename
        int SYSCALL_VECTOR
        test ax, ax
        jnz .bad
        mov bx, path_old
        xor cx, cx
        call open
        jnc .bad
        mov bx, path_new
        mov cx, path_outside
        mov ax, SYS_rename
        int SYSCALL_VECTOR
        cmp ax, -EXDEV
        jne .bad
        mov bx, path_new
        mov ax, SYS_unlink
        int SYSCALL_VECTOR
        test ax, ax
        jz .done                        ; (CF clear)
.bad:   stc
.done:  ret

; step_pipe: what a child writes into a pipe is read from it, then its end; a pipe has no position, and is a FIFO.
;   in:  nothing
;   out: CF set when it failed
step_pipe:
        call ft_pipe
        jc .done
        call fork
        jc .bad
        test ax, ax
        jnz .parent
        mov bx, [ft_fds + FT_INT_SIZE]  ; the child writes "ping" and ends
        mov cx, text_ping
        mov dx, PING_SIZE
        call write
        xor bx, bx
        call _exit
.parent:
        call ft_reap
        mov bx, [ft_fds + FT_INT_SIZE]
        call close                      ; no writer left
        mov bx, [ft_fds]
        mov cx, ft_buffer
        mov dx, FT_BUFFER
        call read
        cmp ax, PING_SIZE
        jne .bad
        cmp word [ft_buffer], "pi"
        jne .bad
        call read                       ; the end of the file
        test ax, ax
        jnz .bad
        xor cx, cx
        xor dx, dx
        mov si, SEEK_CUR
        call ft_lseek
        cmp ax, -ESPIPE
        jne .bad
        mov cx, ft_stat
        call fstat
        mov ax, [ft_stat + stat_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFIFO
        je .close
.bad:   stc
.close: pushf
        mov bx, [ft_fds]
        call close
        popf
.done:  ret

; ft_pipe: a pipe, its descriptors in ft_fds.
;   in:  nothing
;   out: CF set when it failed
ft_pipe:
        mov bx, ft_fds
        mov ax, SYS_pipe
        int SYSCALL_VECTOR
        test ax, ax
        jnz ft_bad
        ret

; step_sigpipe: a child that writes to a pipe whose read end is closed is ended by SIGPIPE.
;   in:  nothing
;   out: CF set when it failed
step_sigpipe:
        call ft_pipe
        jc .done
        mov bx, [ft_fds]
        call close                      ; nobody will read
        call fork
        jc .bad
        test ax, ax
        jnz .parent
        mov bx, [ft_fds + FT_INT_SIZE]
        mov cx, text_ping
        mov dx, PING_SIZE
        call write                      ; SIGPIPE ends it here
        xor bx, bx
        call _exit
.parent:
        call ft_reap
        mov ax, [ft_wait]
        and ax, WAIT_SIGNAL_MASK
        cmp ax, SIGPIPE
        je .close
.bad:   stc
.close: pushf
        mov bx, [ft_fds + FT_INT_SIZE]
        call close
        popf
.done:  ret

; step_fd0: the boot floppy's block device, read at 510: the boot sector's signature.
;   in:  nothing
;   out: CF set when it failed
step_fd0:
        mov bx, path_fd0
        xor cx, cx
        call ft_open
        jc .done
        mov cx, BOOT_SIGNATURE_AT
        xor dx, dx
        mov si, SEEK_SET
        call ft_read2
        cmp word [ft_buffer], BOOT_SIGNATURE
        je .close
        stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; step_fchdir: an open directory becomes the current one; getcwd names it as its entry does.
;   in:  nothing
;   out: CF set when it failed
step_fchdir:
        mov bx, path_etc
        xor cx, cx
        call ft_open
        jc .done
        mov bx, ax
        mov cx, ft_dents                ; one getdents first: the open directory's position is not 0 any more
        mov dx, FT_DENTS
        call getdents
        jc .bad
        test ax, ax
        jz .bad
        mov bx, [ft_fd]
        mov ax, SYS_fchdir
        int SYSCALL_VECTOR
        test ax, ax
        jnz .bad
        mov bx, ft_buffer
        mov cx, FT_BUFFER
        call getcwd
        mov si, ft_buffer
        mov di, text_etc
        mov cx, TEXT_ETC_SIZE
        repe cmpsb
        je .close
.bad:   stc
.close: pushf
        mov bx, [ft_fd]
        call close
        mov bx, path_root
        call chdir
        popf
.done:  ret

; step_fatend: a file of the floppy read at its end, and past it, gives no bytes (a position past the size once read the
; disk's bytes: kernel/fs/vfs.inc, the read's remaining length).
;   in:  nothing
;   out: CF set when it failed
step_fatend:
        mov bx, path_motd
        xor cx, cx
        call ft_open
        jc .done
        xor cx, cx                      ; at the end: the offset 0 from SEEK_END
        xor dx, dx
        mov si, SEEK_END
        call ft_read2
        test ax, ax
        jnz .bad
        mov cx, FT_PAST_END             ; and past it
        xor dx, dx
        mov si, SEEK_END
        call ft_read2
        test ax, ax
        jz .close
.bad:   stc
.close: pushf
        mov bx, [ft_fd]
        call close
        popf
.done:  ret

; step_slash: a "/" after the last name asks for a directory: a file is ENOTDIR, a directory is found.
;   in:  nothing
;   out: CF set when it failed
step_slash:
        mov bx, path_motd_slash
        mov cx, ft_stat
        call stat
        jnc .bad                        ; (it must fail, with -ENOTDIR)
        cmp ax, -ENOTDIR
        jne .bad
        mov bx, path_etc_slash
        mov cx, ft_stat
        call stat
        ret                             ; (CF as stat left it)
.bad:   stc
        ret

%include "user/libc/libc_shared.inc"
