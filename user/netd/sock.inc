; user/netd/sock.inc: the sockets: what programs ask of the stack through /dev/net, and the answers.
;
; Job: the kernel's relay (kernel/fs/net.inc) brings each program's request as a net_msg_t and its bytes
; (kernel/syscall/net_format.inc); this file keeps a SOCKET for each descriptor that made one (NSOCK of them), acts
; on the request, and writes the reply. A request that cannot be answered yet (a read with nothing received, a
; connect under way, a write with the buffer full) is kept PENDING in its socket: after every event (a frame, a
; request, a timer) sock_service looks at every pending request again and answers those that can now be answered.
; A socket has at most one (the relay allows one at a time); a new request replaces it.
;
; A reply the kernel refuses (ESRCH: the program was interrupted and no longer waits) changes nothing in the socket:
; bytes are taken out of a buffer only once their reply was accepted.
;
; A socket has two buffers. RX: for TCP the bytes received and not read yet; for UDP and ICMP a queue of datagrams,
; each a length, the sender (a net_addr_t) and the bytes (one that does not fit is dropped, as UDP may). TX: for TCP
; the bytes not acknowledged yet (user/netd/tcp.inc): a write is answered once at most TX_WINDOW of them wait, so
; there is always room for the next write's NET_DATA_MAX; for UDP and ICMP the one datagram being sent, kept while
; ARP asks for its neighbour's address (up to DGRAM_WAIT).
;
; A closed TCP socket whose connection is still ending stays as an ORPHAN (no descriptor) until it has ended, or
; TCP_LINGER has passed; when every socket is taken, a new one takes an orphan's place.

NSOCK               equ 6
RX_SIZE             equ 2048
TX_WINDOW           equ 2048            ; TCP: unacknowledged bytes above which a write's answer waits
TX_SIZE             equ TX_WINDOW + NET_DATA_MAX
DGRAM_HEAD          equ 2 + net_addr_t_size     ; a queued datagram: its length, its sender, then its bytes
DGRAM_WAIT          equ 300             ; jiffies a datagram waits for ARP before EHOSTUNREACH
PORT_FIRST          equ 49152           ; the ports given to sockets that ask for none (49152-65535)
SF_FIN_RCVD         equ 0x01            ; sock_t.flags: TCP: the peer has finished sending
SF_FIN_WANTED       equ 0x02            ;   the program has finished sending (close, shutdown)
SF_FIN_SENT         equ 0x04            ;   our FIN has been sent,
SF_FIN_ACKED        equ 0x40            ;   and acknowledged
SF_TIMED            equ 0x08            ; the pending request gives up at .pend_until
SF_ORPHAN           equ 0x10            ; closed by its program; the connection is still ending
SF_WAS_OPEN         equ 0x20            ; TCP: the connection was open once (a read after its end gives 0)
SF_LISTENER         equ 0x80            ; TCP: the connection came to a listening socket

struc sock_t
    .rx_buf     resw 1                  ; the buffers (set once)
    .tx_buf     resw 1
    .type       resb 1                  ; 0: free; SOCK_STREAM, SOCK_DGRAM, SOCK_RAW
    .state      resb 1                  ; TCP_*
    .id         resw 1                  ; the kernel's number for its descriptor (0: an orphan)
    .flags      resb 1
    .pend_op    resb 1                  ; the pending request (0: none),
    .pend_seq   resb 1                  ;   its number (a reply carries it back),
    .retries    resb 1
    .pend_arg   resw 1                  ;   its count,
    .pend_until resw 1                  ;   and the jiffy it gives up at
    .timeout    resw 1                  ; jiffies a read waits (0: for ever)
    .error      resw 1                  ; an error to give the next request (0: none)
    .lport      resw 1                  ; the local port (SOCK_RAW: the ICMP identifier, as written in messages)
    .rport      resw 1                  ; the peer's port and address
    .rip        resb 4
    .from       resb net_addr_t_size    ; who the last datagram read came from
    .rx_len     resw 1                  ; the bytes in each buffer
    .tx_len     resw 1
    .snd_una    resd 1                  ; TCP: the first byte sent and not acknowledged,
    .snd_nxt    resd 1                  ;   the next to send,
    .rcv_nxt    resd 1                  ;   the next expected from the peer
    .snd_wnd    resw 1                  ;   the peer's window
    .mss        resw 1                  ;   the longest segment it takes
    .rto        resw 1                  ;   the retransmission timer's wait,
    .timer      resw 1                  ;   and the jiffy it fires at
    .linger     resw 1                  ;   an orphan: the jiffy it is given up at
    .timer_on   resb 1
    .pad        resb 1
endstruc

        section .rodata
; The requests and their routines (BX = the socket, the request in msg).
sock_requests:
        db NET_OP_READ
        dw sock_read
        db NET_OP_WRITE
        dw sock_write
        db NET_OP_CONNECT
        dw sock_connect
        db NET_OP_BIND
        dw sock_bind
        db NET_OP_LISTEN
        dw sock_listen
        db NET_OP_ACCEPT
        dw sock_accept
        db NET_OP_PEER
        dw sock_peer
        db NET_OP_TIMEOUT
        dw sock_timeout
        db NET_OP_SHUTDOWN
        dw sock_shutdown
        db NET_OP_CLOSE
        dw sock_close
        db 0

        section .bss
net_fd              resw 1              ; /dev/net, as the server
port_next           resw 1              ; the next port to give
msg                 resb net_msg_t_size ; a request as read, or a reply to write,
msg_data            resb NET_DATA_MAX   ;   and its bytes
sock_table          resb NSOCK * sock_t_size
sock_table_end:
sock_rx             resb NSOCK * RX_SIZE
sock_tx             resb NSOCK * TX_SIZE

        section .text

; sock_init: give every socket its two buffers, and choose the first port to hand out.
;   in:  nothing
;   out: nothing (registers changed)
sock_init:
        mov bx, sock_table
        mov ax, sock_rx
        mov dx, sock_tx
.next:  mov [bx + sock_t.rx_buf], ax
        mov [bx + sock_t.tx_buf], dx
        add ax, RX_SIZE
        add dx, TX_SIZE
        add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        mov ax, [now]                   ; not the same ports after every start
        and ax, 0x0FFF
        add ax, PORT_FIRST
        mov [port_next], ax
        ret

; sock_port: a local port for a socket that has none.
;   in:  BX = the socket
;   out: nothing; AX changed
sock_port:
        cmp word [bx + sock_t.lport], 0
        jne .done
        inc word [port_next]
        cmp word [port_next], PORT_FIRST
        jae .set
        mov word [port_next], PORT_FIRST
.set:   mov ax, [port_next]
        mov [bx + sock_t.lport], ax
.done:  ret

; sock_find: the socket of a descriptor.
;   in:  AX = the kernel's number for it
;   out: CF clear and BX = the socket; or CF set when there is none
sock_find:
        mov bx, sock_table
.next:  cmp byte [bx + sock_t.type], 0
        je .skip
        cmp ax, [bx + sock_t.id]
        je .found                       ; (CF clear)
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        stc
.found: ret

; sock_new: a free socket, zeroed (its buffers kept); when none is free, an orphan's connection is cut for it.
;   in:  nothing
;   out: CF clear and BX = the socket; or CF set when every socket is a program's
sock_new:
        push ax
        push cx
        push di
        mov bx, sock_table
.free:  cmp byte [bx + sock_t.type], 0
        je .take
        add bx, sock_t_size
        cmp bx, sock_table_end
        jb .free
        mov bx, sock_table
.orphan:
        test byte [bx + sock_t.flags], SF_ORPHAN
        jnz .cut
        add bx, sock_t_size
        cmp bx, sock_table_end
        jb .orphan
        stc
        jmp .done
.cut:   call tcp_send_rst
.take:  lea di, [bx + sock_t.type]
        mov cx, sock_t_size - sock_t.type
        xor al, al
        rep stosb
        clc
.done:  pop di
        pop cx
        pop ax
        ret

; msg_send: write the reply in msg to the kernel.
;   in:  msg = its header, msg_data = its bytes
;   out: CF set when the kernel refused it (nobody waits for it); AX changed
msg_send:
        push bx
        push cx
        push dx
        mov bx, [net_fd]
        mov cx, msg
        mov dx, [msg + net_msg_t.len]
        add dx, net_msg_t_size
        call write
        pop dx
        pop cx
        pop bx
        ret

; msg_reply: answer the request in msg (its socket's number and its own are still in the header).
;   in:  AX = the result (0 or more, or -errno), CX = the bytes of msg_data that go with it
;   out: CF set when the kernel refused it; AX changed
msg_reply:
        mov [msg + net_msg_t.arg], ax
        mov [msg + net_msg_t.len], cx
        jmp msg_send

; sock_reply: answer a socket's request, the one just read or the pending one, which is pending no more.
;   in:  BX = the socket, AX = the result (0 or more, or -errno), CX = the bytes of msg_data that go with it
;   out: CF set when the kernel refused it; AX changed
sock_reply:
        push dx
        mov dx, [bx + sock_t.id]
        mov [msg + net_msg_t.id], dx
        mov dl, [bx + sock_t.pend_seq]
        mov [msg + net_msg_t.seq], dl
        mov byte [bx + sock_t.pend_op], 0
        and byte [bx + sock_t.flags], ~SF_TIMED
        pop dx
        jmp msg_reply

; sock_request: act on the request in msg.
;   in:  nothing
;   out: nothing (registers changed)
sock_request:
        mov dl, [msg + net_msg_t.op]
        cmp dl, NET_OP_INFO             ; the interface: asked on any descriptor
        je sock_info
        cmp dl, NET_OP_STATS
        je sock_stats
        mov ax, [msg + net_msg_t.id]
        call sock_find                  ; BX = its socket
        jc .none
        cmp dl, NET_OP_SOCKET
        je .invalid                     ; a socket already
        mov byte [bx + sock_t.pend_op], 0       ; a request that was pending is replaced
        mov al, [msg + net_msg_t.seq]
        mov [bx + sock_t.pend_seq], al
        mov si, sock_requests
.find:  lodsb
        test al, al
        jz .invalid
        cmp al, dl
        lodsw
        jne .find
        jmp ax
.none:  cmp dl, NET_OP_CLOSE
        je .done                        ; a descriptor that never made a socket
        mov ax, -ENOTCONN
        cmp dl, NET_OP_SOCKET
        jne .refuse
        mov ax, -ENOMEM
        call sock_new
        jc .refuse
        mov ax, [msg_data]              ; the kind of socket asked for
        cmp al, SOCK_STREAM
        jb .invalid
        cmp al, SOCK_RAW
        ja .invalid
        mov [bx + sock_t.type], al
        mov ax, [msg + net_msg_t.id]
        mov [bx + sock_t.id], ax
        xor ax, ax
        jmp .refuse
.invalid:
        mov ax, -EINVAL
.refuse:
        xor cx, cx
        call msg_reply
.done:  ret

; sock_info: NET_OP_INFO: the interface, as a net_info_t.
;   in:  nothing
;   out: nothing (registers changed)
sock_info:
        mov si, if_ip
        mov di, msg_data + net_info_t.ip
        mov cx, 8
        rep movsw                       ; the address, mask, gateway and name server, as they follow one another
        mov si, if_mac
        mov cx, ETH_ALEN
        rep movsb
        mov ax, [if_flags]
        stosw
        mov ax, [if_lease]
        stosw
        mov ax, [if_lease + 2]
        stosw
        xor ax, ax
        mov cx, net_info_t_size
        jmp msg_reply

; sock_stats: NET_OP_STATS: the card's counters, asked of the kernel.
;   in:  nothing
;   out: nothing (registers changed)
sock_stats:
        mov bx, [eth_fd]
        mov cx, ETH_GETSTATS
        mov dx, msg_data
        call ioctl
        xor ax, ax
        mov cx, eth_stats_t_size
        jmp msg_reply

; sock_read: NET_OP_READ: pending until something was received (sock_poll), or the socket's timeout passes.
;   in:  BX = the socket
;   out: nothing; AX changed
sock_read:
        mov byte [bx + sock_t.pend_op], NET_OP_READ
        mov ax, [msg + net_msg_t.arg]
        mov [bx + sock_t.pend_arg], ax
        mov ax, [bx + sock_t.timeout]
        test ax, ax
        jz sock_until.done
        ; (falls into sock_until)

; sock_until: the pending request gives up after a time.
;   in:  BX = the socket, AX = the jiffies from now
;   out: nothing; AX changed
sock_until:
        add ax, [now]
        mov [bx + sock_t.pend_until], ax
        or byte [bx + sock_t.flags], SF_TIMED
.done:  ret

; sock_write: NET_OP_WRITE: TCP: the bytes join the tx buffer and are sent as the window allows; the answer waits
; while more than TX_WINDOW bytes are unacknowledged. UDP, ICMP: one datagram to the socket's peer, kept until ARP
; has found its neighbour.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_write:
        mov cx, [msg + net_msg_t.len]
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .datagram
        mov ax, -ENOTCONN
        mov dl, [bx + sock_t.state]
        cmp dl, TCP_ESTABLISHED
        je .open
        cmp dl, TCP_CLOSE_WAIT
        je .open
        test byte [bx + sock_t.flags], SF_WAS_OPEN
        jz .refuse
.closed:
        mov ax, -EPIPE
.refuse:
        xor cx, cx
        jmp sock_reply
.open:  test byte [bx + sock_t.flags], SF_FIN_WANTED
        jnz .closed
        mov ax, TX_SIZE
        sub ax, [bx + sock_t.tx_len]
        cmp cx, ax
        jbe .fits
        mov cx, ax
.fits:  mov [bx + sock_t.pend_arg], cx
        mov byte [bx + sock_t.pend_op], NET_OP_WRITE
        mov si, msg_data
        mov di, [bx + sock_t.tx_buf]
        add di, [bx + sock_t.tx_len]
        add [bx + sock_t.tx_len], cx
        rep movsb
        jmp tcp_output
.datagram:
        mov ax, [bx + sock_t.rip]
        or ax, [bx + sock_t.rip + 2]
        mov ax, -ENOTCONN               ; no peer set (connect)
        jz .refuse
        mov ax, [if_ip]
        or ax, [if_ip + 2]
        mov ax, -ENETDOWN               ; the interface has no address
        jz .refuse
        mov ax, -EINVAL
        cmp byte [bx + sock_t.type], SOCK_RAW
        jne .keep
        cmp cx, ICMP_HEADER
        jb .refuse
.keep:  mov [bx + sock_t.pend_arg], cx
        mov [bx + sock_t.tx_len], cx
        mov byte [bx + sock_t.pend_op], NET_OP_WRITE
        mov si, msg_data
        mov di, [bx + sock_t.tx_buf]
        rep movsb
        call sock_port
        mov ax, DGRAM_WAIT
        jmp sock_until

; sock_connect: NET_OP_CONNECT: TCP: open a connection to the address in the request (answered when it is open, or
; has failed); UDP, ICMP: remember the peer.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_connect:
        mov si, msg_data + net_addr_t.ip
        lea di, [bx + sock_t.rip]
        movsw
        movsw
        mov ax, [msg_data + net_addr_t.port]
        mov [bx + sock_t.rport], ax
        call sock_port
        xor ax, ax
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne sock_answer
        mov ax, -EISCONN
        cmp byte [bx + sock_t.state], TCP_CLOSED
        jne sock_answer
        mov ax, [if_ip]
        or ax, [if_ip + 2]
        mov ax, -ENETDOWN
        jz sock_answer
        mov word [bx + sock_t.error], 0
        mov byte [bx + sock_t.pend_op], NET_OP_CONNECT
        jmp tcp_connect

; sock_answer: answer the socket's request with a result and no bytes.
;   in:  BX = the socket, AX = the result
;   out: nothing; AX, CX changed
sock_answer:
        xor cx, cx
        jmp sock_reply

; sock_bind: NET_OP_BIND: the socket's local port; EADDRINUSE when another socket of its type has it.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_bind:
        mov dx, [msg_data + net_addr_t.port]
        mov al, [bx + sock_t.type]
        mov si, sock_table
.next:  cmp si, bx
        je .skip
        cmp al, [si + sock_t.type]
        jne .skip
        cmp dx, [si + sock_t.lport]
        mov cx, -EADDRINUSE
        je .answer
.skip:  add si, sock_t_size
        cmp si, sock_table_end
        jb .next
        mov [bx + sock_t.lport], dx
        xor cx, cx
.answer:
        mov ax, cx
        jmp sock_answer

; sock_listen: NET_OP_LISTEN: TCP: wait for a connection to the bound port.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_listen:
        mov ax, -EINVAL
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne sock_answer
        cmp word [bx + sock_t.lport], 0
        je sock_answer
        cmp byte [bx + sock_t.state], TCP_CLOSED
        jne sock_answer
        mov byte [bx + sock_t.state], TCP_LISTEN
        xor ax, ax
        jmp sock_answer

; sock_accept: NET_OP_ACCEPT: pending until a peer has connected to the listening socket (sock_poll).
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_accept:
        mov ax, -EINVAL
        cmp byte [bx + sock_t.state], TCP_LISTEN
        jb sock_answer
        mov byte [bx + sock_t.pend_op], NET_OP_ACCEPT
        ret

; sock_peer: NET_OP_PEER: TCP: the peer; UDP, ICMP: who the last datagram read came from.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_peer:
        lea si, [bx + sock_t.from]
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .copy
        lea si, [bx + sock_t.rip]
        mov ax, [bx + sock_t.rport]
        mov [msg_data + net_addr_t.port], ax
        mov di, msg_data
        movsw
        movsw
        jmp .answer
.copy:  mov di, msg_data
        mov cx, net_addr_t_size / 2
        rep movsw
.answer:
        xor ax, ax
        mov cx, net_addr_t_size
        jmp sock_reply

; sock_timeout: NET_OP_TIMEOUT: how long this socket's reads wait.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_timeout:
        mov ax, [msg_data]
        mov [bx + sock_t.timeout], ax
        xor ax, ax
        jmp sock_answer

; sock_shutdown: NET_OP_SHUTDOWN: TCP: nothing more will be written: a FIN follows the bytes still to send.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_shutdown:
        mov ax, -ENOTCONN
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne sock_answer
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb sock_answer
        or byte [bx + sock_t.flags], SF_FIN_WANTED
        xor ax, ax
        call sock_answer
        jmp tcp_output

; sock_close: NET_OP_CLOSE: the descriptor is closed (nothing is answered). An open TCP connection is ended in
; order, as an orphan; with bytes the program never read, it is cut (a RST), as BSD does.
;   in:  BX = the socket
;   out: nothing (registers changed)
sock_close:
        cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .free
        cmp byte [bx + sock_t.state], TCP_SYN_RCVD
        jb .free
        cmp word [bx + sock_t.rx_len], 0
        jne .cut
        mov word [bx + sock_t.id], 0
        or byte [bx + sock_t.flags], SF_ORPHAN | SF_FIN_WANTED
        mov ax, [now]
        add ax, TCP_LINGER
        mov [bx + sock_t.linger], ax
        jmp tcp_output
.cut:   call tcp_send_rst
.free:  mov byte [bx + sock_t.type], 0
        ret
