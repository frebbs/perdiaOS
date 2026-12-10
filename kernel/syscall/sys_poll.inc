; kernel/syscall/sys_poll.inc: poll, waiting on several descriptors at once.
;
; Job: the system call poll (168, Linux's number and meaning). A program that serves several sources (the window
; server: the screen's keys, the windows' messages, every terminal window's output) cannot sleep in a read of one of
; them: the others would wait. poll(fds, nfds, timeout) takes a table of pollfd_t (a descriptor and what is wanted of
; it: POLLIN, something to read), and SLEEPS until at least one has it, or timeout milliseconds have passed
; (negative: no limit; 0: only look), or a signal comes (-EINTR). It writes what each has into its revents and
; returns how many have something.
;
; HOW IT WAITS. Whoever makes a descriptor readable wakes CHAN_POLL (kernel/proc/sched.inc): fb_put (a key or a
; screen event for /dev/fb0's owner), the windows' ring (a message for the window server), win_post (an event for a
; window), pty_putc (a pseudo-terminal's first byte of output), tty_input (a key for a terminal), mouse_put (the
; mouse's packet, from its interrupt: kernel/fs/mouse.inc). Every poller wakes
; and looks again at its own table; a look costs a few instructions a descriptor. The look and the sleep happen with
; interrupts off, so nothing comes between them unseen. With a timeout the sleep is a timed one (proc_sleep_timed),
; so a poller costs nothing between its events: no wake at every tick.
;
; WHAT "READY" MEANS, per kind of file: /dev/fb0 an event waits; /dev/win a message (the server's descriptor) or an
; event (a window's; its timer's next tick shortens the sleep); a master (/dev/ptmx) output waits, POLLHUP once its
; terminal has hung up; a terminal when a read would not wait (tty_readable: the rest of a line, or in the canonical
; mode a line's end among the keys typed, in the non-canonical mode VMIN keys; POLLHUP once it has hung up); a pipe's read end bytes wait, or its write end is closed (POLLHUP too); /dev/mouse a packet waits; /dev/procs once after each change of the processes (proc_changed,
; kernel/proc/sched.inc): the look
; itself takes the news, so the next poll waits for the next change); anything else (files, directories, the other
; devices) is always ready, as Linux says of a file whose driver has no poll: that goes for the sound devices and
; the network's (/dev/dsp, /dev/mixer, /dev/eth0, /dev/net ...), whose reads may still wait: a program with one
; of those and a window gives each its own process, or reads with the device's own timeout (TD-230). A negative
; descriptor is skipped, as on Linux. POLLOUT is always given: no
; write here waits for long. Limits: at most FILES_MAX entries; the timeout is 16 bits (32.7 seconds at most).

MSEC_PER_JIFFY      equ 1000 / HZ
POLL_NO_TIMER       equ 0x7FFF          ; poll_soon when no window's timer shortens the sleep

        SYSCALL SYS_poll, sys_poll

        section .bss
poll_soon           resw 1              ; the jiffies to the nearest window timer among the descriptors looked at

        section .text

; sys_poll: poll(fds, nfds, timeout).
;   in:  BX = the table of pollfd_t in the caller's segment, CX = its entries, DX = the timeout in milliseconds
;        (negative: none)
;   out: CF clear and AX = how many entries have something (0: the time passed); or CF set and AX = EINVAL (too many
;        entries) or EINTR
sys_poll:
        cmp cx, FILES_MAX
        ja .invalid
        mov di, dx                      ; DI = the timeout (negative: none)
        test dx, dx
        js .look
        mov ax, dx
        add ax, MSEC_PER_JIFFY - 1      ; rounded up to jiffies
        xor dx, dx
        mov si, MSEC_PER_JIFFY
        div si
        add ax, [pit_jiffy_count]
        mov bp, ax                      ; BP = the jiffy to give up at
.look:  cli                             ; from each look to the sleep: no wakeup missed
        call poll_scan                  ; AX = the ready ones
        test ax, ax
        jnz .done
        cmp [syscall_faulted], ax
        jne .done                       ; a bad table: -EFAULT
        call proc_signalled
        jc .interrupted
        mov dx, [poll_soon]
        test di, di
        js .sleep
        mov si, bp
        sub si, [pit_jiffy_count]       ; SI = the jiffies left
        jle .done                       ; none: AX = 0
        cmp dx, si
        jb .sleep
        mov dx, si
.sleep: mov ax, CHAN_POLL
        cmp dx, POLL_NO_TIMER
        je .untimed
        call proc_sleep_timed
        jmp .look
.untimed:
        call proc_sleep
        jmp .look
.done:  sti
        clc
        ret
.interrupted:
        sti
        mov ax, EINTR
        stc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; poll_scan: one look at a caller's table: each entry's revents set (in the caller's memory), poll_soon set.
;   in:  BX = the table in the caller's segment, CX = its entries (FILES_MAX at most)
;   out: AX = how many entries have something
poll_scan:
        push bx
        push cx
        push dx
        push si
        push di
        mov word [poll_soon], POLL_NO_TIMER
        shl cx, 3                       ; pollfd_t is 8 bytes
        mov si, bx
        mov di, vfs_buffer              ; (free between calls: nothing sleeps with it in use)
        call copy_from_user             ; (a fault reads zeros)
                                        ; (entries for descriptor 0 asking nothing; sys_poll then gives -EFAULT)
        xor dx, dx                      ; DX = the ready ones
        mov si, di
        add di, cx                      ; DI = the entries' end
.entry: cmp si, di
        jae .out
        push bx
        mov bx, [si + pollfd_t.fd]
        call poll_check                 ; AX = what it has
        pop bx
        push cx
        mov cx, [si + pollfd_t.events]
        or cx, POLLERR | POLLHUP | POLLNVAL
        and ax, cx
        pop cx
        mov [si + pollfd_t.revents], ax
        jz .next
        inc dx
.next:  add si, pollfd_t_size
        jmp .entry
.out:   mov si, vfs_buffer
        mov di, bx
        call copy_to_user
        mov ax, dx
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; poll_check: what one descriptor has now (the file's header, "what ready means").
;   in:  BX = the descriptor
;   out: AX = POLLIN, POLLOUT, POLLHUP or POLLNVAL bits
poll_check:
        push bx
        push si
        xor ax, ax
        test bx, bx
        js .done                        ; a negative descriptor: not looked at
        call vfs_file                   ; BX = its file_t
        mov ax, POLLNVAL
        jc .done
        mov al, [bx + file_t.kind]
        cmp al, NODE_PIPE
        je .pipe
        cmp al, NODE_PROCS
        je .procs
        cmp al, NODE_PTMX
        je .master
        cmp al, NODE_TTY
        je .tty
        cmp al, NODE_MOUSE
        je .mouse
%ifndef PERDIA_TEXT_CONSOLE
        cmp al, NODE_FB
        je .fb
        cmp al, NODE_WIN
        je .win
%endif
.ready: mov ax, POLLIN | POLLOUT
.done:  pop si
        pop bx
        ret
.master:
        mov al, [bx + FILE_TTY_UNIT]
        call tty_record                 ; SI = its terminal device
        mov ax, POLLHUP
        test byte [si + tty_t.flags], TTY_PTY
        jz .done
        mov ax, [si + tty_t.out_head]
        cmp ax, [si + tty_t.out_tail]
.some:  jne .ready                      ; (ZF clear: something waits)
        mov ax, POLLOUT
        jmp .done
.pipe:  call pipe_poll                  ; (kernel/fs/pipe.inc)
        jmp .done
.procs: mov ax, [proc_generation]
        cmp ax, [bx + file_t.wtime]     ; (a device's file has no time written: the count seen last is kept there)
        mov [bx + file_t.wtime], ax
        jmp .some
.mouse: cmp byte [mouse_ready], 0       ; a packet waits (kernel/fs/mouse.inc)
        jmp .some
.tty:   call tty_of_file                ; SI = the terminal device (kernel/syscall/sys_tty.inc)
        mov ax, POLLIN | POLLHUP        ; hung up: a read gives the end of file at once
        jc .done
        call tty_readable
        jc .ready
        mov ax, POLLOUT
        jmp .done
%ifndef PERDIA_TEXT_CONSOLE
.fb:    mov al, [fb_head]
        cmp al, [fb_tail]
        jmp .some
.win:   mov ax, [bx + file_t.cluster]
        cmp ax, WIN_SERVER_FILE
        jne .window
        mov ax, [win_ring_head]
        cmp ax, [win_ring_tail]
        jmp .some
.window:
        call win_find                   ; SI = the window's record
        mov ax, POLLHUP
        jc .done
        call win_tick                   ; (its timer's ticks that are due become an event)
        mov al, [si + win_rec_t.head]
        cmp al, [si + win_rec_t.tail]
        jne .ready
        mov ax, POLLOUT
        cmp word [si + win_rec_t.period], 0
        je .done
        mov bx, [si + win_rec_t.next]   ; its timer's next tick shortens the caller's sleep
        sub bx, [pit_jiffy_count]
        cmp bx, [poll_soon]
        jae .done
        mov [poll_soon], bx
        jmp .done
%endif
