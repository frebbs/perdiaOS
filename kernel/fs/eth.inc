; kernel/fs/eth.inc: /dev/eth0, the network card as a file of raw Ethernet frames.
;
; Job: give ONE program, the network stack (/bin/netd, docs/NETWORK.md), the card itself (kernel/drivers/ne2000.inc):
;   read(fd, buffer, n)    one received frame, from its destination address to its last byte (on a real card the
;                          four bytes of its CRC follow), cut to n; when none has arrived the caller SLEEPS until the
;                          card's interrupt wakes it (or a signal: -EINTR). The frame is copied from the card's
;                          memory straight into the caller's buffer;
;   write(fd, frame, n)    sends one frame of ETH_HEADER to ETH_FRAME_MAX bytes (the card adds the CRC, and zeros up
;                          to the shortest frame); while the card is still sending the one before, the caller sleeps;
;   ioctl(fd, ETH_GETMAC, p)    the card's station address, six bytes
;   ioctl(fd, ETH_GETSTATS, p)  its counters (eth_stats_t, kernel/syscall/net_format.inc)
; With no card every open gives -ENODEV; while a process has it open, another's open gives -EBUSY. A child given a
; copy of the descriptor by fork may use it, but its closing does not count.
;
; The sleepers' channel is the address of net_server (kernel/fs/net.inc): the same one the stack rests on, since it
; waits for frames and for programs' requests at once (net_wait).

ETH_RDEV            equ 0x0AF2          ; perdiaOS's own misc device: major 10, minor 242

        section .bss
        alignb 2
eth_owner           resw 1              ; the pid of the process that has the device open, or 0

        section .text

; eth_open: the running process opens /dev/eth0.
;   in:  nothing
;   out: CF clear; or CF set and AX = ENODEV (no card) or EBUSY (another process has it)
eth_open:
        mov ax, ENODEV
        cmp byte [ne_present], 1
        jb .done                        ; (CF set: no card)
        mov ax, EBUSY
        cmp word [eth_owner], 0
        stc
        jne .done
        push bx
        mov bx, [proc_current]
        mov bx, [bx + proc_t.pid]
        mov [eth_owner], bx
        pop bx
        mov word [ne_notify], net_wake  ; the card's events wake the sleepers (interrupts off there)
        clc
.done:  ret

; eth_close: the open file of /dev/eth0 is closed for the last time (the close hook, kernel/fs/files.inc): the
; device is free again.
;   in:  nothing
;   out: nothing
eth_close:
        mov word [eth_owner], 0
        ret

; eth_read: read(fd, buffer, count) on /dev/eth0: the next frame, waiting for one.
;   in:  CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the frame's bytes; or CF set and AX = EFAULT or EINTR
eth_read:
        mov bx, cx
        mov cx, dx
        mov al, USER_WRITE
        call user_check
        jc eth_fault
        mov di, bx
.wait:  cli                             ; from the look to the sleep: no interrupt's wakeup is missed
.look:  call ne_rx_pending
        jnc .got
        call proc_signalled
        jc eth_interrupted
        mov ax, net_server
        call proc_sleep
        jmp .look
.got:   sti
        push cx
        push es
        mov es, [syscall_user_ds]
        call ne_read                    ; CX = the bytes stored
        pop es
        mov ax, cx
        pop cx
        jc .wait                        ; the ring was broken and is empty again
        ret

; eth_interrupted: a sleeping read or write gives up for a signal.
;   in:  nothing (interrupts off)
;   out: CF set and AX = EINTR
eth_interrupted:
        sti
        mov ax, EINTR
        stc
        ret

; eth_fault: the caller's buffer is not all in its segment.
;   in:  nothing
;   out: CF set and AX = EFAULT
eth_fault:
        mov ax, EFAULT
        stc
        ret

; eth_write: write(fd, frame, count) on /dev/eth0: send one frame, once the card has sent the one before.
;   in:  CX = the frame in the caller's segment, DX = count
;   out: CF clear and AX = count; or CF set and AX = EINVAL (not a frame's length), EFAULT or EINTR
eth_write:
        cmp dx, ETH_HEADER
        jb .invalid
        cmp dx, ETH_FRAME_MAX
        ja .invalid
        mov bx, cx
        mov cx, dx
        mov al, USER_READ
        call user_check
        jc eth_fault
        mov si, bx
        cli
.look:  call ne_tx_busy
        jnc .send
        call proc_signalled
        jc eth_interrupted
        mov ax, net_server              ; woken when the card says the frame is out
        call proc_sleep
        jmp .look
.send:  sti
        push es
        mov es, [syscall_user_ds]
        call ne_write
        pop es
        mov ax, dx
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; eth_ioctl: ioctl(fd, request, argument) on /dev/eth0: the station address, or the counters.
;   in:  CX = the request, DX = the argument (an offset in the caller's segment)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL
eth_ioctl:
        mov di, dx
        mov si, ne_mac
        mov ax, ETH_ALEN
        cmp cx, ETH_GETMAC
        je .copy
        cmp cx, ETH_GETSTATS
        jne eth_write.invalid
        call ne_tally
        mov si, ne_stats
        mov ax, eth_stats_t_size
.copy:  mov cx, ax
        call copy_to_user
        xor ax, ax
        ret
