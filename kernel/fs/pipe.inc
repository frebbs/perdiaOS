; kernel/fs/pipe.inc: pipes: a ring of bytes in the kernel with a descriptor at each end.
;
; Job: the system call pipe (42, Linux's number): pipe(fds) makes a PIPE and two descriptors for it, fds[0] its READ
; END and fds[1] its WRITE END (two ints, 4 bytes each, as Linux writes them). What is written into one end is read
; from the other, in order, as UNIX's pipes do; a shell joins two programs with one ("ls | wc": user/sh/pipe.inc),
; each having one end as its standard output or input after fork and dup2.
;   READ waits while the pipe is empty and a write end is still open; it gives what is there, up to the count asked
;   (it does not wait to fill the count); once the pipe is empty and every write end is closed, it gives 0: the end
;   of the file, which is how "wc" learns that "ls" has finished.
;   WRITE puts in what fits and waits for room until all of it is in. When no read end is open any more, the writer
;   is sent SIGPIPE (whose default action ends it, as on UNIX: "cat big | head" ends cat once head has gone) and the
;   write gives EPIPE, or the bytes it put in before that.
;   A read or write that waits is interrupted by a signal (EINTR; a write that has put bytes in gives their count).
; Each end is ONE open file (kernel/fs/files.inc): fork and dup only count it, so "an end is open" is exactly "its
; open file has not been closed for the last time"; the close hook (pipe_close, from dev_close) marks the end
; closed and wakes whoever waits at the other. The pipe is free once both ends are.
; Decided 2026-12-10: PIPE_MAX pipes of PIPE_SIZE (512) bytes, POSIX's smallest PIPE_BUF, in the kernel's tables
; (KTAB_SEG): 4 KB there, 64 bytes of records in the kernel's segment. A three-program pipeline uses two. Linux's
; pipes hold 64 KB; a smaller ring only means more turns between writer and reader. A write of PIPE_SIZE bytes or
; fewer goes in whole or waits, but may still be split by another writer between two waits (POSIX keeps such writes
; whole); nothing here writes to one pipe from two programs at once.
; Readers and writers of a pipe sleep on its record (an empty and a full ring cannot both wait); every change wakes
; CHAN_POLL too, so poll (kernel/syscall/sys_poll.inc) sees a read end become readable.

NODE_PIPE           equ 23              ; the kind of node (kernel/fs/vfs.inc): file_t.cluster is the pipe's record
PIPE_MAX            equ 8
PIPE_SIZE           equ 512             ; a power of two
PIPE_MASK           equ PIPE_SIZE - 1
PIPE_READER         equ 0x01            ; pipe_t.ends: the read end is open,
PIPE_WRITER         equ 0x02            ;   the write end is open (both clear: the record is free)
PIPE_INT_SIZE       equ 4               ; pipe's ints

; A pipe's record.
struc pipe_t
    .head       resw 1                  ; the next byte to read: its offset in the ring
    .count      resw 1                  ; the bytes in the ring
    .ring       resw 1                  ; the ring's offset in the kernel's tables
    .ends       resb 1                  ; PIPE_READER, PIPE_WRITER
    .pad        resb 1
endstruc

        SYSCALL SYS_pipe, sys_pipe

        section .bss
        alignb 2
pipe_table          resb PIPE_MAX * pipe_t_size
pipe_table_end:
pipe_fds            resb 2 * PIPE_INT_SIZE  ; the two descriptors, on their way to the caller

        section .ktab
pipe_rings          resb PIPE_MAX * PIPE_SIZE

        section .text

; sys_pipe: pipe(fds): a new pipe; fds[0] its read end, fds[1] its write end (the file's header).
;   in:  BX = fds, two ints in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = ENFILE (no pipe or open file free) or EMFILE
sys_pipe:
        mov dx, bx                      ; DX = fds
        mov si, pipe_table
        mov di, pipe_rings
.free:  cmp byte [si + pipe_t.ends], 0
        je .found
        add si, pipe_t_size
        add di, PIPE_SIZE
        cmp si, pipe_table_end
        jb .free
        mov ax, ENFILE
        stc
        ret
.found: xor ax, ax
        mov [si + pipe_t.head], ax
        mov [si + pipe_t.count], ax
        mov [si + pipe_t.ring], di
        mov byte [si + pipe_t.ends], PIPE_READER | PIPE_WRITER
        mov di, vfs_node                ; the node both ends are opened on
        mov cx, file_t_size
        rep stosb
        mov byte [vfs_node + file_t.kind], NODE_PIPE
        mov [vfs_node + file_t.cluster], si
        mov di, pipe_fds
        mov cx, 2 * PIPE_INT_SIZE / 2
        rep stosw
        mov cx, O_RDONLY
        call vfs_install                ; AX = the read end's descriptor
        jc .none
        mov [pipe_fds], ax
        mov cx, O_WRONLY
        call vfs_install
        jc .half
        mov [pipe_fds + PIPE_INT_SIZE], ax
        mov si, pipe_fds
        mov di, dx
        mov cx, 2 * PIPE_INT_SIZE
        call copy_to_user
        xor ax, ax
        clc
        ret
.half:  push ax
        mov bx, [pipe_fds]
        call sys_close                  ; the read end again
        pop ax
.none:  mov byte [si + pipe_t.ends], 0
        stc
        ret

; pipe_read: read(fd, buffer, count) on a pipe: what waits, up to count; waiting while the pipe is empty and its
; write end open; 0 once it is empty and closed.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read; or CF set and AX = EBADF (the write end) or EINTR
pipe_read:
        mov si, [bx + file_t.cluster]   ; SI = the pipe
        test byte [bx + file_t.flags], O_ACCMODE
        jnz pipe_badf
        mov di, cx                      ; DI = where in the caller's buffer
        xor ax, ax
        test dx, dx
        jz .done
.look:  cli                             ; from the look to the sleep: no wakeup missed
        cmp word [si + pipe_t.count], 0
        jne .some
        test byte [si + pipe_t.ends], PIPE_WRITER
        jz .end                         ; (AX = 0: the end of the file)
        call proc_signalled
        jc pipe_intr
        mov ax, si
        call proc_sleep
        sti
        xor ax, ax
        jmp .look
.some:  sti
        cmp dx, [si + pipe_t.count]
        jbe .sized
        mov dx, [si + pipe_t.count]
.sized: mov bp, dx                      ; BP = the bytes given
        push es
        push KTAB_SEG
        pop es
.piece: mov cx, PIPE_SIZE               ; at most to the ring's end
        sub cx, [si + pipe_t.head]
        cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push si
        mov ax, [si + pipe_t.head]
        mov si, [si + pipe_t.ring]
        add si, ax
        call copy_to_user_es
        pop si
        add di, cx
        add ax, cx
        and ax, PIPE_MASK
        mov [si + pipe_t.head], ax
        sub [si + pipe_t.count], cx
        sub dx, cx
        jnz .piece
        pop es
        mov ax, si
        call proc_wakeup                ; a writer waiting for room
        mov ax, bp
.end:   sti
.done:  clc
        ret

; pipe_write: write(fd, buffer, count) on a pipe: every byte, waiting for room as needed (the file's header).
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written; or CF set and AX = EBADF (the read end), EPIPE (no reader: SIGPIPE
;        sent), EINTR or EFAULT (a bad buffer, nothing written)
pipe_write:
        mov si, [bx + file_t.cluster]   ; SI = the pipe
        test byte [bx + file_t.flags], O_ACCMODE
        jz pipe_badf
        mov bp, cx                      ; BP = where in the caller's buffer
        xor bx, bx                      ; BX = the bytes written
.look:  test dx, dx
        jz .done
        cli
        test byte [si + pipe_t.ends], PIPE_READER
        jz .broken
        mov cx, PIPE_SIZE
        sub cx, [si + pipe_t.count]     ; CX = the room
        jnz .room
        call proc_signalled
        jc .intr
        mov ax, si
        call proc_sleep
        sti
        jmp .look
.room:  sti
        cmp cx, dx
        jbe .tail
        mov cx, dx
.tail:  mov di, [si + pipe_t.head]      ; DI = where the next byte goes: after the bytes in the ring
        add di, [si + pipe_t.count]
        and di, PIPE_MASK
        mov ax, PIPE_SIZE               ; at most to the ring's end
        sub ax, di
        cmp cx, ax
        jbe .copy
        mov cx, ax
.copy:  add di, [si + pipe_t.ring]
        push es
        push si
        push KTAB_SEG
        pop es
        mov si, bp
        call copy_from_user             ; into ES:DI, the ring
        pop si
        pop es
        jc .fault                       ; a bad pointer: the ring's count is not moved
        add bp, cx
        add [si + pipe_t.count], cx
        add bx, cx
        sub dx, cx
        call pipe_wake
        jmp .look
.broken:
        sti
        test bx, bx
        jnz .done                       ; what went in before the reader went
        push bx
        mov bx, [proc_current]
        mov al, SIGPIPE
        call proc_signal_post
        pop bx
        mov ax, EPIPE
        stc
        ret
.fault: mov ax, bx
        jmp user_fault_after            ; the bytes written before it, or EFAULT
.intr:  test bx, bx
        jz pipe_intr
.done:  sti
        mov ax, bx
        clc
        ret

; pipe_intr: a pipe's read or write is stopped by a signal (a tail of both).
;   in:  interrupts off
;   out: CF set and AX = EINTR
pipe_intr:
        sti
        mov ax, EINTR
        stc
        ret

; pipe_badf: a read of the write end, or a write of the read end (a tail of both).
;   in:  nothing
;   out: CF set and AX = EBADF
pipe_badf:
        mov ax, EBADF
        stc
        ret

; pipe_wake: something changed in a pipe: wake its sleepers, and the pollers.
;   in:  SI = the pipe
;   out: nothing; every register kept
pipe_wake:
        push ax
        mov ax, si
        call proc_wakeup
        mov ax, CHAN_POLL
        call proc_wakeup
        pop ax
        ret

; pipe_close: the last reference to a pipe's end is gone (dev_close, kernel/fs/dev.inc): the end is closed, and the
; other end's sleepers see it.
;   in:  BX = the open file (NODE_PIPE)
;   out: nothing; AL changed
pipe_close:
        push si
        mov si, [bx + file_t.cluster]
        mov al, ~PIPE_READER & 0xFF
        test byte [bx + file_t.flags], O_ACCMODE
        jz .end
        mov al, ~PIPE_WRITER & 0xFF
.end:   and [si + pipe_t.ends], al
        call pipe_wake
        pop si
        ret

; pipe_poll: what poll sees on a pipe's end: the read end is readable while bytes wait, and once the write end is
; closed (POLLHUP too, as on Linux); the write end is always writable (poll gives POLLOUT for everything).
;   in:  BX = the open file (NODE_PIPE)
;   out: AX = POLLIN, POLLOUT and POLLHUP bits
pipe_poll:
        push si
        mov si, [bx + file_t.cluster]
        mov ax, POLLOUT
        test byte [bx + file_t.flags], O_ACCMODE
        jnz .done                       ; the write end
        test byte [si + pipe_t.ends], PIPE_WRITER
        jnz .open
        mov ax, POLLIN | POLLHUP
.open:  cmp word [si + pipe_t.count], 0
        je .done
        or ax, POLLIN
.done:  pop si
        ret
