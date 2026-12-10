; kernel/fs/files.inc: the open files: one table for the whole system, each process's descriptors into it, and
; the system calls on descriptors themselves: close, dup, dup2, lseek, fcntl.
;
; Job: keep every OPEN FILE of every process in one table, as UNIX's file table does. An open file (a file_t in
; ofile_table) is what open made: the node the path's walk reached, the POSITION in it, open's flags (the access
; mode and O_APPEND), and a REFERENCE COUNT: how many descriptors, in all the processes together, name it. A
; process's DESCRIPTORS are its view's table of pointers (vfs_ctx_t.files, kernel/fs/vfs.inc): descriptor n is the
; nth word, the open file's offset in the kernel's data, or 0 when n is closed. So:
;   open      makes a new open file (count 1), and the lowest free descriptor names it (vfs_install);
;   dup, dup2 make another descriptor name the same open file (count + 1): both move the same position, as a
;             shell's "2>&1" needs;
;   fork      gives the child the parent's descriptors (each count + 1, vfs_ctx_share): parent and child share the
;             open files, so what one reads of a file the other no longer reads, and a pipe's end is shared;
;   close     lets one descriptor go (count - 1), as a process's end does with all of its own (vfs_ctx_close).
; CLOSE-ON-EXEC: a descriptor may carry FD_CLOEXEC (open's O_CLOEXEC, or fcntl F_SETFD), a bit of proc_t.cloexec:
; execve closes it (vfs_close_on_exec), so that a program a process starts does not keep its window or its pipe open.
; A descriptor dup, dup2 or F_DUPFD makes does not carry it; fork keeps it.
; FCNTL(fd, cmd, arg): F_DUPFD (the lowest free descriptor from arg on names the same open file), F_GETFD and
; F_SETFD (FD_CLOEXEC), F_GETFL (the open file's flags: the access mode, O_APPEND); others give EINVAL.
; When the LAST reference goes, the open file is closed: its device is told (dev_close, the CLOSE HOOK,
; kernel/fs/dev.inc), a file of /tmp unlinked meanwhile is freed (ramfs_release), and the entry is free again.
; Whatever an open file holds therefore belongs to the open file and not to the process that opened it: /dev/ttyS0,
; a pseudo-terminal's master, a window, a socket and a pipe's end are given back when the last descriptor naming
; them is closed, by whichever process that is.
; Decided 2026-12-10: OFILE_MAX is 44, so the table (22 bytes an entry) stays under the 1 KB the kernel's segment
; allows a table (docs/CONVENTIONS.md, "The kernel's 64 KB"). It is tuned, not derived: the window server with seven
; terminal windows holds about a dozen, each terminal's shell one more (its terminal, on descriptors 0-2 by dup),
; the network stack and its sockets about ten, the windows four. When it is full, open, pipe and the like give
; ENFILE, Linux's "too many open files in the system". Each process still has FILES_MAX descriptors (EMFILE).
;
; LSEEK(fd, offset, whence) moves a position: SEEK_SET from the start, SEEK_CUR from where it is, SEEK_END from the
; file's size; past the end is allowed (a write there fills the gap with zeros, on /tmp), before the start is EINVAL.
; Files that are read from a position can be moved: a file of FAT, pfs or /tmp, /dev/nvram, /dev/rtc, /dev/procs and
; the block devices /dev/fd0 and /dev/fd1 (whose size is not known here: SEEK_END on them is EINVAL) and /dev/hda and
; its partitions (whose size is: kernel/fs/blk.inc); a directory's
; position is the number of the next entry, so lseek(fd, 0, SEEK_SET) reads it again from its first. Anything else
; (a terminal, a pipe, a socket, a window) gives ESPIPE. Linux's offset is 32 bits, which no 16-bit register holds:
; perdiaOS takes it in CX (its low word) and DX (its high word), as a 16-bit C compiler passes a long, and whence in
; SI; the new position comes back in DX:AX, as time's result does (kernel/syscall/sys_clock.inc). A failure gives
; -errno in AX and -1 in DX, so a program tells it from a position by DX's sign.

OFILE_MAX           equ 44              ; open files in the whole system (this file's header)
OFILE_FLAGS         equ O_ACCMODE | O_APPEND    ; the flags of open that an open file keeps
STDIO_FILES         equ 3               ; descriptors 0, 1 and 2: a new process's terminal

        SYSCALL SYS_close, sys_close
        SYSCALL SYS_dup,   sys_dup
        SYSCALL SYS_dup2,  sys_dup2
        SYSCALL SYS_lseek, sys_lseek
        SYSCALL SYS_fcntl, sys_fcntl

        section .rodata
; The kinds of open file lseek moves (this file's header).
ofile_seekable      db NODE_FAT_FILE, NODE_FAT_DIR, NODE_DEV_DIR, NODE_RTC, NODE_NVRAM, NODE_PROCS, NODE_FD0, NODE_FD1, NODE_HD
                    db NODE_PFS_DIR, NODE_PFS_FILE, NODE_RAM_DIR, NODE_RAM_FILE
ofile_seekable_end:

        section .bss
        alignb 2
ofile_table         resb OFILE_MAX * file_t_size    ; every open file; a free entry's kind is NODE_FREE
ofile_table_end:

        section .text

; vfs_ctx_init: a new process's view of the files: descriptors 0, 1 and 2 on a terminal (one open file, named three
; times, as a login program opens the terminal once and dups it), no others, and the root as its current directory.
; When the open file table is full the process starts with no descriptors (never at boot: the table starts empty).
;   in:  BX = the vfs_ctx_t, AL = the terminal's unit (kernel/tty.inc)
;   out: nothing
vfs_ctx_init:
        pusha
        mov si, bx                      ; SI = the view
        mov di, bx
        mov cx, vfs_ctx_t_size
        push ax
        xor al, al
        rep stosb
        mov di, vfs_node
        mov cx, file_t_size
        rep stosb
        pop ax
        mov byte [vfs_node + file_t.kind], NODE_TTY
        mov [vfs_node + FILE_TTY_UNIT], al
        call ofile_free                 ; BX = an entry
        jc .none
        mov cx, O_RDWR
        call ofile_fill
        mov word [bx + file_t.refs], STDIO_FILES
        mov [si + vfs_ctx_t.files + 0], bx
        mov [si + vfs_ctx_t.files + 2], bx
        mov [si + vfs_ctx_t.files + 4], bx
.none:  mov bx, si
        call vfs_cwd_init
        popa
        ret

; vfs_ctx_close: close every descriptor of a view (a process that ends).
;   in:  BX = the vfs_ctx_t
;   out: nothing
vfs_ctx_close:
        push bx
        push cx
        push si
        mov si, bx                      ; (the descriptors are the view's first field)
        mov cx, FILES_MAX
.next:  mov bx, [si]
        mov word [si], 0
        test bx, bx
        jz .skip
        call vfs_file_put
.skip:  add si, 2
        loop .next
        pop si
        pop cx
        pop bx
        ret

; vfs_ctx_share: a fork's child has been given a copy of the running view: each open file it names is named once
; more.
;   in:  nothing (the running view, at vfs_context)
;   out: nothing
vfs_ctx_share:
        push ax
        push bx
        push cx
        push si
        mov si, [vfs_context]
        mov cx, FILES_MAX
.next:  lodsw
        test ax, ax
        jz .skip
        mov bx, ax
        inc word [bx + file_t.refs]
.skip:  loop .next
        pop si
        pop cx
        pop bx
        pop ax
        ret

; ofile_free: a free entry of the open file table (it stays free until ofile_fill: nothing between may sleep).
;   in:  nothing
;   out: CF clear and BX = the entry; or CF set and AX = ENFILE
ofile_free:
        mov bx, ofile_table
.next:  cmp byte [bx + file_t.kind], NODE_FREE
        je .found                       ; (CF clear)
        add bx, file_t_size
        cmp bx, ofile_table_end
        jb .next
        mov ax, ENFILE
        stc
.found: ret

; ofile_fill: make an entry an open file of vfs_node: at position 0, named once, with open's flags.
;   in:  BX = the entry, CX = open's flags
;   out: nothing
ofile_fill:
        push cx
        push si
        push di
        mov di, bx
        mov si, vfs_node
        push cx
        mov cx, file_t_size
        rep movsb
        pop cx
        and cx, OFILE_FLAGS
        mov [bx + file_t.flags], cx
        mov word [bx + file_t.refs], 1
        xor cx, cx
        mov [bx + file_t.pos], cx
        mov [bx + file_t.pos + 2], cx
        pop di
        pop si
        pop cx
        ret

; vfs_install: open vfs_node: a new open file, named by the lowest free descriptor.
;   in:  CX = open's flags, vfs_node
;   out: CF clear, AX = the descriptor and BX = the open file; or CF set and AX = EMFILE or ENFILE
vfs_install:
        push di
        xor ax, ax
        call vfs_fd_free                ; AX = the descriptor, DI = its place
        jc .done
        push ax
        call ofile_free                 ; BX = the entry
        pop di                          ; (DI = the descriptor for a moment)
        jc .done
        call ofile_fill
        mov ax, di
        shl di, 1
        add di, [vfs_context]
        mov [di], bx
        test cx, O_CLOEXEC
        jz .done                        ; (CF clear)
        stc
        call vfs_cloexec
        clc
.done:  pop di
        ret

; vfs_fd_free: the lowest free descriptor of the running view, from a number on.
;   in:  AX = the lowest that may be given
;   out: CF clear, AX = the descriptor and DI = its place in the view; or CF set and AX = EMFILE
vfs_fd_free:
        cmp ax, FILES_MAX
        jae .full
        mov di, ax
        shl di, 1
        add di, [vfs_context]
        cmp word [di], 0
        je .found
        inc ax
        jmp vfs_fd_free
.full:  mov ax, EMFILE
        stc
        ret
.found: clc
        call vfs_cloexec                ; a new descriptor: not closed on exec
        clc
        ret

; vfs_cloexec: set or clear a descriptor's close-on-exec flag (the running process's).
;   in:  AX = the descriptor, CF set to set it, clear to clear it
;   out: nothing; every register kept, the flags not
vfs_cloexec:
        push bx
        push cx
        push dx
        pushf
        mov cl, al
        mov dx, 1
        shl dx, cl
        mov bx, [proc_current]
        popf
        jc .set
        not dx
        and [bx + proc_t.cloexec], dx
        jmp .done
.set:   or [bx + proc_t.cloexec], dx
.done:  pop dx
        pop cx
        pop bx
        ret

; vfs_close_on_exec: close the running process's descriptors that carry FD_CLOEXEC (execve: kernel/syscall/sys_exec.inc).
;   in:  nothing
;   out: nothing
vfs_close_on_exec:
        pusha
        mov si, [proc_current]
        xor dx, dx
        xchg dx, [si + proc_t.cloexec]  ; DX = the descriptors to close
        xor cx, cx                      ; CX = the descriptor
.next:  shr dx, 1
        jnc .skip
        push cx
        push dx
        mov bx, cx
        call sys_close
        pop dx
        pop cx
.skip:  inc cx
        test dx, dx
        jnz .next
        popa
        ret

; vfs_fd_slot: a descriptor's place in the running view, and the open file it names.
;   in:  BX = the descriptor
;   out: CF clear, BX = the open file (a file_t) and DI = the place; or CF set and AX = EBADF (out of range, or
;        not open)
vfs_fd_slot:
        cmp bx, FILES_MAX
        jae .badf
        mov di, bx
        shl di, 1
        add di, [vfs_context]
        mov bx, [di]
        test bx, bx                     ; (CF clear)
        jnz .done
.badf:  mov ax, EBADF
        stc
.done:  ret

; vfs_file: the open file of a descriptor.
;   in:  BX = the descriptor
;   out: CF clear and BX = its file_t; or CF set and AX = EBADF (out of range, or not open)
vfs_file:
        push di
        call vfs_fd_slot
        pop di
        ret

; vfs_file_put: one reference to an open file goes; the last one closes it (this file's header).
;   in:  BX = the open file
;   out: nothing
vfs_file_put:
        dec word [bx + file_t.refs]
        jnz .done
        push ax
        call dev_close                  ; the close hook: what the open file holds is given back (kernel/fs/dev.inc)
        call ramfs_release              ; a file of /tmp unlinked while open is freed (kernel/fs/ramfs.inc)
        call vfs_pfs_release            ; and one of a pfs volume (kernel/fs/vfs_pfs.inc)
        mov byte [bx + file_t.kind], NODE_FREE
        pop ax
.done:  ret

; sys_close: close(fd).
;   in:  BX = the descriptor
;   out: CF clear and AX = 0; or CF set and AX = EBADF
sys_close:
        mov ax, bx
        call vfs_fd_slot                ; BX = the open file, DI = the place
        jc .done
        clc
        call vfs_cloexec                ; (the descriptor is free again)
        mov word [di], 0
        call vfs_file_put
        xor ax, ax
.done:  ret

; sys_dup: dup(fd): the lowest free descriptor becomes another name of fd's open file.
;   in:  BX = the descriptor
;   out: CF clear and AX = the new descriptor; or CF set and AX = EBADF or EMFILE
sys_dup:
        call vfs_file                   ; BX = the open file
        jc .done
        xor ax, ax
        call vfs_fd_free                ; AX = the descriptor, DI = its place
        jc .done
        mov [di], bx
        inc word [bx + file_t.refs]     ; (CF stays clear)
.done:  ret

; sys_dup2: dup2(oldfd, newfd): newfd becomes another name of oldfd's open file; what newfd named before is closed
; first. When the two are the same descriptor, nothing changes.
;   in:  BX = oldfd, CX = newfd
;   out: CF clear and AX = newfd; or CF set and AX = EBADF (oldfd not open, or newfd out of range)
sys_dup2:
        call vfs_file                   ; BX = the open file
        jc .done
        mov ax, EBADF
        cmp cx, FILES_MAX
        jae .error
        mov di, cx
        shl di, 1
        add di, [vfs_context]           ; DI = newfd's place
        mov ax, cx
        cmp [di], bx
        je .done                        ; (CF clear) the same open file already
        inc word [bx + file_t.refs]     ; first: closing newfd must not close the file oldfd names
        clc
        call vfs_cloexec                ; (newfd does not carry FD_CLOEXEC)
        xchg bx, [di]                   ; BX = what newfd named
        test bx, bx
        jz .done                        ; (CF clear)
        call vfs_file_put
        clc
.done:  ret
.error: stc
        ret

; sys_lseek: lseek(fd, offset, whence): move an open file's position (this file's header).
;   in:  BX = the descriptor, DX:CX = the offset (signed), SI = whence: SEEK_SET, SEEK_CUR or SEEK_END
;   out: CF clear, AX = the new position's low word and the caller's DX its high word; or CF set, AX = EBADF,
;        ESPIPE or EINVAL and the caller's DX -1
sys_lseek:
        call vfs_file                   ; BX = the open file
        jc .error
        mov al, [bx + file_t.kind]
        mov di, ofile_seekable
.kind:  cmp al, [di]
        je .seekable
        inc di
        cmp di, ofile_seekable_end
        jb .kind
        mov ax, ESPIPE
        jmp .error
.seekable:
        xor ax, ax                      ; DI:AX = where the offset counts from: the start (SEEK_SET),
        xor di, di
        cmp si, SEEK_CUR
        jb .add
        ja .end
        mov ax, [bx + file_t.pos]       ; the position (SEEK_CUR),
        mov di, [bx + file_t.pos + 2]
        jmp .add
.end:   cmp si, SEEK_END                ; or the size (SEEK_END)
        jne .invalid
        call vfs_file_size
        jc .error
.add:   add ax, cx
        adc di, dx
        js .invalid                     ; before the start
        mov [bx + file_t.pos], ax
        mov [bx + file_t.pos + 2], di
        mov dx, di
        jmp sys_time.result             ; DX into the caller's DX (kernel/syscall/sys_clock.inc)
.invalid:
        mov ax, EINVAL
.error: mov dx, -1
        call sys_time.result            ; -1 into the caller's DX: a failure
        stc
        ret

; vfs_file_size: an open file's size, for SEEK_END: a /tmp file's from its entry, a pfs file's from its inode,
; /dev/nvram's NVRAM_SIZE, the hard disk's or a partition's from its extent (blk_size), any other's from the node (0
; for the other devices).
;   in:  BX = the open file
;   out: CF clear and DI:AX = the size; or CF set and AX = EINVAL (a floppy: its size is not known here), or
;        blk_size's error
vfs_file_size:
        mov ax, [bx + file_t.size]
        mov di, [bx + file_t.size + 2]
        cmp byte [bx + file_t.kind], NODE_RAM_FILE
        jne .nvram
        call ramfs_size                 ; AX = the size (kernel/fs/ramfs.inc)
        xor di, di
.nvram: cmp byte [bx + file_t.kind], NODE_PFS_FILE
        jne .not_pfs
        jmp vfs_pfs_size                ; from its inode (kernel/fs/vfs_pfs.inc)
.not_pfs:
        cmp byte [bx + file_t.kind], NODE_NVRAM
        jne .block
        mov ax, NVRAM_SIZE
.block: cmp byte [bx + file_t.kind], NODE_HD
        jne .floppy
        jmp blk_size                    ; (kernel/fs/blk.inc)
.floppy:
        cmp byte [bx + file_t.kind], NODE_FD0
        je .unknown
        cmp byte [bx + file_t.kind], NODE_FD1
        je .unknown
        clc
        ret
.unknown:
        mov ax, EINVAL
        stc
        ret

; sys_fcntl: fcntl(fd, cmd, arg) (this file's header).
;   in:  BX = the descriptor, CX = the command, DX = its argument
;   out: CF clear and AX = the answer (F_DUPFD: the new descriptor; F_GETFD: FD_CLOEXEC or 0; F_GETFL: the flags;
;        F_SETFD: 0); or CF set and AX = EBADF, EMFILE or EINVAL (another command)
sys_fcntl:
        mov si, bx                      ; SI = the descriptor
        call vfs_file                   ; BX = its open file
        jc .done
        cmp cx, F_DUPFD
        je .dup
        cmp cx, F_GETFD
        je .getfd
        cmp cx, F_SETFD
        je .setfd
        cmp cx, F_GETFL
        jne .invalid
        mov ax, [bx + file_t.flags]
        clc
        ret
.dup:   mov ax, dx
        call vfs_fd_free                ; AX = the descriptor, DI = its place
        jc .done
        mov [di], bx
        inc word [bx + file_t.refs]     ; (CF stays clear)
        ret
.getfd: mov di, [proc_current]
        mov ax, [di + proc_t.cloexec]
        mov cx, si
        shr ax, cl
        and ax, FD_CLOEXEC              ; (CF clear)
        ret
.setfd: mov ax, si
        test dl, FD_CLOEXEC             ; (CF clear)
        jz .flag
        stc
.flag:  call vfs_cloexec
        xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
.done:  ret
