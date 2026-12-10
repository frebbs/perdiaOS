; kernel/fs/net.inc: /dev/net, the door to the network stack: a relay of requests and replies.
;
; Job: the network stack is a program, /bin/netd (docs/NETWORK.md), as the window server is; the kernel only carries
; what programs ask of it and what it answers (kernel/syscall/net_format.inc has the messages). Each descriptor of
; /dev/net is one SOCKET. The relay is a RENDEZVOUS, with no queue: a program's read, write or ioctl becomes one
; request, put in the socket's RECORD; the program then sleeps until the server has written the reply into the same
; record. So a socket has at most one request under way, and the kernel needs no ring of messages: one buffer of
; NET_DATA_MAX bytes per socket, in the kernel's tables (KTAB_SEG), holds the request's bytes and then the reply's.
;
; A RECORD's state: FREE; IDLE (a socket with nothing under way); PENDING (a request the server has not read);
; TAKEN (read by the server, the program still asleep); REPLIED (the answer is in the record: the program takes it
; and the record is IDLE again); CLOSING (the descriptor was closed: the server reads that as a last request, and
; the record is then FREE). A program woken by a signal gives up (-EINTR) and its record is IDLE: the server's late
; reply is then refused (ESRCH), by the request's number (.seq), so the server knows nobody took it.
;
; A PROGRAM (through user/libnet): open, then ioctl(NET_CTL + NET_OP_SOCKET) and the other requests; a record is
; made at the first one. A descriptor with no record reads as the server's STATE LINE instead (net_state_read).
; THE SERVER makes ioctl(fd, NET_SERVE) on a descriptor of /dev/net (one server at a time: EBUSY), and then:
;   ioctl(fd, NET_WAIT, jiffies)  its rest: until a request waits, or a frame waits in /dev/eth0 (kernel/fs/eth.inc),
;                                 or the time has passed; the result says which (NET_HAS_*)
;   read(fd, buffer, n)           the next waiting request, whole (a net_msg_t and its bytes); 0 when none waits
;   write(fd, reply, n)           a reply: a net_msg_t (the socket, the request's .seq, the result in .arg) and bytes
;   ioctl(fd, NET_POST, text)     the state line
; When the server ends, every sleeping program wakes with -ENETDOWN, and so does every later request.
;
; SLEEPING. A program sleeps on its record's address; the server on net_server's, where the card's interrupt wakes
; it too (net_wake). While the server waits with a time limit it sleeps on CHAN_TICK, as nanosleep does, and
; net_wake wakes that channel as well.
;
; A socket belongs to its open file (kernel/fs/files.inc): a copy given by fork or dup uses the same socket, one
; request at a time (else EBUSY), and the socket ends when the last descriptor naming it is closed (the close hook),
; whichever process closes it; so does the server's. net_rec_t.owner keeps the maker's pid, for the server's eyes.

NODE_ETH            equ 20              ; the kinds of node (kernel/fs/vfs.inc): /dev/eth0 (kernel/fs/eth.inc),
NODE_NET            equ 21              ;   and /dev/net, a socket: file_t.cluster is its number
NET_RDEV            equ 0x0AF3          ; perdiaOS's own misc device: major 10, minor 243
NET_MAX             equ 8               ; sockets at once
NET_SERVER_FILE     equ 0xFFFF          ; file_t.cluster of the server's descriptor (no socket has this number)
NET_FREE            equ 0               ; net_rec_t.state
NET_IDLE            equ 1
NET_PENDING         equ 2
NET_TAKEN           equ 3
NET_REPLIED         equ 4
NET_CLOSING         equ 5

; A socket's record: what the kernel keeps of it.
struc net_rec_t
    .state      resb 1
    .pad        resb 1
    .owner      resw 1                  ; the pid of the process that made it
    .buffer     resw 1                  ; its buffer's offset in the kernel's tables
    .msg        resb net_msg_t_size     ; the request under way, then its reply (.id: the socket's number)
endstruc

        section .rodata
net_state_down      db "down", ASCII_LF, 0

        section .bss
        alignb 2
net_recs            resb NET_MAX * net_rec_t_size
net_recs_end:
net_server          resw 1              ; the server's pid, or 0 (its address: the server's sleeping channel)
net_last_id         resw 1              ; the last socket number given
net_reply           resb net_msg_t_size ; a reply's header on its way in
net_timed           resb 1              ; 1 while the server sleeps on CHAN_TICK (a wait with a time limit)
net_state           resb NET_STATE_SIZE ; the server's state line

        section .ktab
net_buffers         resb NET_MAX * NET_DATA_MAX

        section .text

; net_kind: is a kind of node one of the network's two?
;   in:  AL = the kind
;   out: ZF set when it is NODE_ETH or NODE_NET; every register kept
net_kind:
        cmp al, NODE_ETH
        je .done
        cmp al, NODE_NET
.done:  ret

; net_node_open: open's part for the network devices (any other node passes): /dev/eth0 has one owner; a /dev/net
; descriptor starts with no socket.
;   in:  vfs_node = the node being opened
;   out: CF clear; or CF set and AX = ENODEV or EBUSY (eth_open)
net_node_open:
        cmp byte [vfs_node + file_t.kind], NODE_ETH
        je eth_open
        cmp byte [vfs_node + file_t.kind], NODE_NET
        jne .done
        mov word [vfs_node + file_t.cluster], 0
.done:  clc
        ret

; net_node_close: close's part for the network devices (dev_close: the last descriptor of an open file is gone).
;   in:  BX = the open file (NODE_ETH or NODE_NET)
;   out: nothing
net_node_close:
        cmp byte [bx + file_t.kind], NODE_ETH
        je eth_close
        pusha
        mov ax, [bx + file_t.cluster]
        cmp ax, NET_SERVER_FILE
        je .server
        call net_find                   ; BX = the socket's record
        jc .done
        mov byte [bx + net_rec_t.msg + net_msg_t.op], NET_OP_CLOSE
        mov word [bx + net_rec_t.msg + net_msg_t.len], 0
        mov byte [bx + net_rec_t.state], NET_CLOSING
        cmp word [net_server], 0
        jne .tell
        mov byte [bx + net_rec_t.state], NET_FREE   ; nobody to tell
.tell:  call net_wake
        jmp .done
.server:
        mov word [net_server], 0        ; the server ends: every sleeper wakes and finds it gone
        mov bx, net_recs
.wake:  cmp byte [bx + net_rec_t.state], NET_CLOSING
        jne .sleeper
        mov byte [bx + net_rec_t.state], NET_FREE
.sleeper:
        mov ax, bx
        call proc_wakeup
        add bx, net_rec_t_size
        cmp bx, net_recs_end
        jb .wake
.done:  popa
        ret

; net_find: the record of a socket.
;   in:  AX = its number
;   out: CF clear and BX = its record; or CF set when no socket has that number (0 never has)
net_find:
        mov bx, net_recs
.next:  cmp byte [bx + net_rec_t.state], NET_FREE
        je .skip
        cmp [bx + net_rec_t.msg + net_msg_t.id], ax
        je .found                       ; (CF clear)
.skip:  add bx, net_rec_t_size
        cmp bx, net_recs_end
        jb .next
        stc
.found: ret

; net_record: the record of an open /dev/net, made now when the descriptor has none yet.
;   in:  BX = the open file
;   out: CF clear and BX = its record; or CF set and AX = EBADF (its socket died with an earlier server), ENOMEM
;        (NET_MAX sockets are open) or EBUSY (a request is under way on it: a forked copy's)
net_record:
        push si
        push di
        mov si, bx
        mov ax, [si + file_t.cluster]
        test ax, ax
        jz .new
        call net_find
        mov ax, EBADF
        jc .done
        cmp byte [bx + net_rec_t.state], NET_IDLE
        je .done                        ; (CF clear)
        mov ax, EBUSY
        stc
        jmp .done
.new:   mov bx, net_recs
        mov di, net_buffers
.free:  cmp byte [bx + net_rec_t.state], NET_FREE
        je .make
        add di, NET_DATA_MAX
        add bx, net_rec_t_size
        cmp bx, net_recs_end
        jb .free
        mov ax, ENOMEM
        stc
        jmp .done
.make:  mov [bx + net_rec_t.buffer], di
.number:
        inc word [net_last_id]          ; never 0, never the server's
        mov ax, [net_last_id]
        inc ax
        cmp ax, 1
        jbe .number
        dec ax
        mov [bx + net_rec_t.msg + net_msg_t.id], ax
        mov [si + file_t.cluster], ax
        mov di, [proc_current]
        mov ax, [di + proc_t.pid]
        mov [bx + net_rec_t.owner], ax
        mov byte [bx + net_rec_t.state], NET_IDLE
        clc
.done:  pop di
        pop si
        ret

; net_wake: wake the server: a request waits, or the card's interrupt says a frame arrived or went out (then also
; /dev/eth0's sleepers, on the same channel). Called with interrupts off from the card's handler.
;   in:  nothing
;   out: nothing; every register kept
net_wake:
        push ax
        mov ax, net_server
        call proc_wakeup
        cmp byte [net_timed], 0
        je .done
        mov ax, CHAN_TICK
        call proc_wakeup
.done:  pop ax
        ret

; net_call: make a request of the server and sleep until its reply.
;   in:  BX = the open file, AL = the request (NET_OP_*), DX = its argument, CX = a buffer in the caller's segment,
;        SI = the bytes of it the request carries, DI = the most bytes of the reply it takes back
;   out: CF clear and AX = the reply's result; or CF set and AX = ENETDOWN (no server, or it ended), EBADF, ENOMEM,
;        EBUSY, EFAULT, EINTR, or the errno the server answered
net_call:
        cmp word [net_server], 0
        je .down
        push ax
        call net_record                 ; BX = the socket's record
        pop bp
        jc .done
        xchg ax, bp
        mov [bx + net_rec_t.msg + net_msg_t.op], al
        inc byte [bx + net_rec_t.msg + net_msg_t.seq]
        mov [bx + net_rec_t.msg + net_msg_t.arg], dx
        mov [bx + net_rec_t.msg + net_msg_t.len], si
        mov dx, cx                      ; DX = the caller's buffer, BP = the most to take back
        mov bp, di
        push es
        push KTAB_SEG                   ; (ES is the tables' only around each copy: the scheduler, which a sleep
        pop es                          ; calls, wants ES = the kernel's data like every routine)
        mov cx, si
        mov si, dx
        mov di, [bx + net_rec_t.buffer]
        call copy_from_user
        pop es
        jc .fault
        mov byte [bx + net_rec_t.state], NET_PENDING
        call net_wake
        cli                             ; from each look to the sleep: no wakeup is missed
.wait:  cmp byte [bx + net_rec_t.state], NET_REPLIED
        je .replied
        mov ax, ENETDOWN
        cmp word [net_server], 0
        je .give_up
        mov ax, EINTR
        call proc_signalled
        jc .give_up
        mov ax, bx
        call proc_sleep
        jmp .wait
.replied:
        sti
        mov byte [bx + net_rec_t.state], NET_IDLE
        mov ax, [bx + net_rec_t.msg + net_msg_t.arg]
        test ax, ax
        js .refused
        mov cx, [bx + net_rec_t.msg + net_msg_t.len]
        cmp cx, bp
        jbe .sized
        mov cx, bp
.sized: mov si, [bx + net_rec_t.buffer]
        mov di, dx
        push es
        push KTAB_SEG
        pop es
        call copy_to_user_es
        pop es
        clc
        ret
.refused:
        neg ax
        stc
        ret
.give_up:
        sti
        mov byte [bx + net_rec_t.state], NET_IDLE
        stc
        ret
.fault: mov ax, EFAULT
        stc
.done:  ret
.down:  mov ax, ENETDOWN
        stc
        ret

; net_node_read: read(fd, buffer, count) on a network device: a frame (/dev/eth0); the server's next request; a
; socket's bytes, asked of the server; or, on a descriptor with no socket, the state line.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read; or CF set and AX = an errno (net_call's, eth_read's)
net_node_read:
        cmp byte [bx + file_t.kind], NODE_ETH
        je eth_read
        mov ax, [bx + file_t.cluster]
        cmp ax, NET_SERVER_FILE
        je net_server_read
        test ax, ax
        jz net_state_read
        cmp dx, NET_DATA_MAX
        jbe .sized
        mov dx, NET_DATA_MAX
.sized: mov di, dx
        xor si, si
        mov al, NET_OP_READ
        jmp net_call

; net_node_write: write(fd, buffer, count) on a network device: a frame (/dev/eth0); the server's reply; or bytes
; for a socket, at most NET_DATA_MAX a call (the result says how many were taken).
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written; or CF set and AX = an errno (net_call's, eth_write's)
net_node_write:
        cmp byte [bx + file_t.kind], NODE_ETH
        je eth_write
        cmp word [bx + file_t.cluster], NET_SERVER_FILE
        je net_server_write
        cmp dx, NET_DATA_MAX
        jbe .sized
        mov dx, NET_DATA_MAX
.sized: mov si, dx
        xor di, di
        mov al, NET_OP_WRITE
        jmp net_call

; net_node_ioctl: ioctl(fd, request, argument) on a network device (see the file's header, and kernel/fs/eth.inc).
;   in:  BX = the open file, CX = the request, DX = the argument
;   out: CF clear and AX = the result (0; NET_WAIT: NET_HAS_* bits); or CF set and AX = EINVAL, EBUSY, or an errno of
;        net_call
net_node_ioctl:
        cmp byte [bx + file_t.kind], NODE_ETH
        je eth_ioctl
        cmp cx, NET_SERVE
        je net_serve
        cmp word [bx + file_t.cluster], NET_SERVER_FILE
        je .server
        cmp ch, NET_CTL >> 8
        jne .invalid
        test cl, 0x80                   ; (read, write and close are made by the kernel only)
        jnz .invalid
        mov al, cl
        mov cx, dx
        xor dx, dx
        mov si, NET_CTL_SIZE
        mov di, si
        jmp net_call
.server:
        cmp cx, NET_WAIT
        je net_wait
        cmp cx, NET_POST
        jne .invalid
        mov si, dx
        mov di, net_state
        mov cx, NET_STATE_SIZE
        call copy_string_from_user
        jc .done
        xor ax, ax
.done:  ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; net_serve: NET_SERVE: the caller becomes the network server, this descriptor its own; the sockets of an earlier
; server are gone (their descriptors give EBADF).
;   in:  BX = the open file
;   out: CF clear and AX = 0; or CF set and AX = EBUSY when a server runs
net_serve:
        mov ax, EBUSY
        cmp word [net_server], 0
        stc
        jne .done
        mov word [bx + file_t.cluster], NET_SERVER_FILE
        mov di, net_recs
        mov cx, net_recs_end - net_recs
        xor al, al
        rep stosb
        mov [net_state], al
        mov si, [proc_current]
        mov ax, [si + proc_t.pid]
        mov [net_server], ax
        xor ax, ax
.done:  ret

; net_waiting: the first record with something for the server: a request not read yet, or a close.
;   in:  nothing
;   out: CF clear and BX = the record; or CF set when there is none
net_waiting:
        mov bx, net_recs
.next:  cmp byte [bx + net_rec_t.state], NET_PENDING
        je .found
        cmp byte [bx + net_rec_t.state], NET_CLOSING
        je .found                       ; (CF clear)
        add bx, net_rec_t_size
        cmp bx, net_recs_end
        jb .next
        stc
.found: ret

; net_wait: NET_WAIT: the server's rest, until a request waits, a frame waits in the card, or the time has passed.
;   in:  DX = the jiffies to wait at most (0: no limit)
;   out: CF clear and AX = NET_HAS_REQUEST and NET_HAS_FRAME as they apply (0: the time passed); or CF set and
;        AX = EINTR
net_wait:
        mov bp, dx                      ; BP = the limit (pit_jiffies returns in DX:AX)
        call pit_jiffies
        mov di, ax
        add di, bp                      ; DI = the jiffy (low word) at which the wait ends
        cli
.look:  xor si, si
        call net_waiting
        jc .frame
        or si, NET_HAS_REQUEST
.frame: call ne_rx_pending
        jc .any
        or si, NET_HAS_FRAME
.any:   test si, si
        jnz .out
        call proc_signalled
        jc .intr
        mov ax, net_server
        test bp, bp
        jz .sleep
        call pit_jiffies
        sub ax, di
        jns .out                        ; the time has passed
        mov byte [net_timed], 1
        mov ax, CHAN_TICK
.sleep: call proc_sleep
        mov byte [net_timed], 0
        jmp .look
.out:   sti
        mov ax, si
        clc
        ret
.intr:  sti
        mov ax, EINTR
        stc
        ret

; net_server_read: the server's read: the next waiting request, whole; it never waits.
;   in:  CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0: no request waits); or CF set and AX = EINVAL (the buffer is too small)
net_server_read:
        mov di, cx
        xor ax, ax
        call net_waiting                ; BX = the record
        jc .none
        mov cx, [bx + net_rec_t.msg + net_msg_t.len]
        mov ax, cx
        add ax, net_msg_t_size
        cmp dx, ax
        jb net_node_ioctl.invalid
        push cx
        lea si, [bx + net_rec_t.msg]
        mov cx, net_msg_t_size
        call copy_to_user
        pop cx
        add di, net_msg_t_size
        push es
        push KTAB_SEG
        pop es
        mov si, [bx + net_rec_t.buffer]
        call copy_to_user_es
        pop es
        mov dl, NET_TAKEN               ; the program sleeps on; a closed socket's record is free once read
        cmp byte [bx + net_rec_t.state], NET_PENDING
        je .set
        mov dl, NET_FREE
.set:   mov [bx + net_rec_t.state], dl
.none:  clc
        ret

; net_server_write: the server's write: one reply, put in its socket's record; the program is woken.
;   in:  CX = the reply in the caller's segment (a net_msg_t and its bytes), DX = count
;   out: CF clear and AX = count; or CF set and AX = EINVAL (not a whole reply), EFAULT, or ESRCH: nobody waits for
;        it (the program gave up, or the socket is closed)
net_server_write:
        cmp dx, net_msg_t_size
        jb net_node_ioctl.invalid
        mov si, cx
        mov di, net_reply
        mov cx, net_msg_t_size
        call copy_from_user
        jc .fault
        mov cx, [net_reply + net_msg_t.len]
        cmp cx, NET_DATA_MAX
        ja net_node_ioctl.invalid
        mov ax, cx
        add ax, net_msg_t_size
        cmp ax, dx
        ja net_node_ioctl.invalid
        mov ax, [net_reply + net_msg_t.id]
        call net_find                   ; BX = the record
        jc .stale
        cmp byte [bx + net_rec_t.state], NET_TAKEN
        jne .stale
        mov al, [net_reply + net_msg_t.seq]
        cmp al, [bx + net_rec_t.msg + net_msg_t.seq]
        jne .stale
        add si, net_msg_t_size
        push es
        push KTAB_SEG
        pop es
        mov di, [bx + net_rec_t.buffer]
        call copy_from_user
        pop es
        jc .fault
        mov [bx + net_rec_t.msg + net_msg_t.len], cx
        mov ax, [net_reply + net_msg_t.arg]
        mov [bx + net_rec_t.msg + net_msg_t.arg], ax
        mov byte [bx + net_rec_t.state], NET_REPLIED
        mov ax, bx
        call proc_wakeup
        mov ax, dx
        clc
        ret
.stale: mov ax, ESRCH
        stc
        ret
.fault: mov ax, EFAULT
        stc
        ret

; net_state_read: read on a /dev/net descriptor with no socket: the server's state line from the file's position
; ("down" and a newline when no server runs), so that cat shows it.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the line's end)
net_state_read:
        mov di, cx
        mov si, net_state_down
        cmp word [net_server], 0
        je .text
        mov si, net_state
.text:  call str_len                    ; CX = the line's length
        xor ax, ax
        sub cx, [bx + file_t.pos]
        jbe .done
        cmp cx, dx
        jbe .sized
        mov cx, dx
.sized: add si, [bx + file_t.pos]
        call copy_to_user
        add [bx + file_t.pos], cx
        mov ax, cx
.done:  clc
        ret
