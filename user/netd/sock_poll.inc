; user/netd/sock_poll.inc: the sockets' pending requests, datagrams arriving for sockets, and the sockets' timers.
;
; Job: the half of the sockets (user/netd/sock.inc) that runs after every event: sock_service answers each pending
; request that can now be answered (sock_poll says how, request by request); sock_deliver queues an arriving UDP
; datagram or ICMP echo reply in the socket it is for; sock_unreachable gives a socket the error an ICMP
; "destination unreachable" reports; sock_tick runs the TCP sockets' timers; tcp_kick sends again at once what
; waited for ARP.

        section .text

; sock_service: look at every pending request again.
;   in:  nothing
;   out: nothing (registers changed)
sock_service:
        mov bx, sock_table
.next:  cmp byte [bx + sock_t.type], 0
        je .skip
        cmp byte [bx + sock_t.pend_op], 0
        je .skip
        call sock_poll
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        ret

; sock_tick: every TCP socket's timers.
;   in:  nothing
;   out: nothing (registers changed)
sock_tick:
        mov bx, sock_table
.next:  cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .skip
        call tcp_tick
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        ret

; tcp_kick: ARP has learnt an address: the segments that were not sent for want of it go now, without waiting for
; their timers (a connection's first SYN, above all).
;   in:  nothing
;   out: nothing (registers changed)
tcp_kick:
        mov bx, sock_table
.next:  cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .skip
        cmp byte [bx + sock_t.timer_on], 0
        je .skip
        cmp byte [bx + sock_t.state], TCP_TIME_WAIT
        je .skip
        call tcp_resend
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        ret

; sock_poll: answer a socket's pending request if it can be answered now.
;   in:  BX = the socket (a request pending)
;   out: nothing (registers changed, BX kept)
sock_poll:
        mov al, [bx + sock_t.pend_op]
        cmp al, NET_OP_READ
        je .read
        cmp al, NET_OP_WRITE
        je .write
        mov ax, [bx + sock_t.error]     ; connect and accept: the connection is open, or has failed
        test ax, ax
        jnz .fail
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb .ret
        mov si, bx
        add si, sock_t.rip              ; accept's answer names the peer
        mov di, msg_data
        movsw
        movsw
        mov ax, [bx + sock_t.rport]
        stosw
        xor ax, ax
        stosw
        mov cx, net_addr_t_size
        jmp sock_reply
.fail:  mov word [bx + sock_t.error], 0
        neg ax
        jmp sock_answer
.write: cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .datagram
        mov ax, [bx + sock_t.error]
        test ax, ax
        jnz .fail
        mov ax, -EPIPE
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb sock_answer
        cmp word [bx + sock_t.tx_len], TX_WINDOW
        ja .ret                         ; too much unacknowledged: the program waits
.wrote: mov ax, [bx + sock_t.pend_arg]
        jmp sock_answer
.datagram:
        call sock_datagram_out
        jnc .wrote
        neg ax
        jnz sock_answer                 ; it cannot be sent at all
        mov dx, -EHOSTUNREACH           ; ARP is asking: until the request's time is up
        jmp .timed
.read:  cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .queue
        mov cx, [bx + sock_t.rx_len]
        jcxz .nothing
        mov dx, cx                      ; DX = what the buffer held
        cmp cx, [bx + sock_t.pend_arg]
        jbe .bytes
        mov cx, [bx + sock_t.pend_arg]
.bytes: mov si, [bx + sock_t.rx_buf]
        mov di, msg_data
        push cx
        rep movsb
        pop cx
        mov ax, cx
        call sock_reply
        jc .ret                         ; nobody took them: they stay
        mov di, [bx + sock_t.rx_buf]    ; the bytes read leave the buffer; the rest moves down
        mov si, di
        add si, cx
        mov ax, dx
        sub ax, cx
        mov [bx + sock_t.rx_len], ax
        mov cx, ax
        rep movsb
        mov ax, RX_SIZE
        sub ax, dx
        cmp ax, TCP_MSS
        jae .ret
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb .ret
        cmp byte [bx + sock_t.state], TCP_FIN_WAIT_2
        ja .ret
        jmp tcp_ack                     ; the window was nearly shut: tell the peer it has opened
.nothing:
        mov ax, [bx + sock_t.error]
        test ax, ax
        jnz .fail
        test byte [bx + sock_t.flags], SF_FIN_RCVD
        jnz .end
        cmp byte [bx + sock_t.state], TCP_CLOSED
        jne .wait
        mov ax, -ENOTCONN
        test byte [bx + sock_t.flags], SF_WAS_OPEN
        jz sock_answer
.end:   xor ax, ax                      ; the peer has finished: the end of the stream
        jmp sock_answer
.queue: cmp word [bx + sock_t.rx_len], 0
        je .empty
        mov si, [bx + sock_t.rx_buf]
        lodsw
        mov dx, ax                      ; DX = the datagram's length
        mov cx, ax
        cmp cx, [bx + sock_t.pend_arg]
        jbe .whole
        mov cx, [bx + sock_t.pend_arg]  ; (what does not fit the caller's buffer is lost, as with recv)
.whole: lea di, [bx + sock_t.from]
        movsw
        movsw
        movsw
        movsw
        mov di, msg_data
        push cx
        rep movsb
        pop cx
        mov ax, cx
        call sock_reply
        jc .ret
        add dx, DGRAM_HEAD              ; the datagram leaves the queue
        mov cx, [bx + sock_t.rx_len]
        sub cx, dx
        mov [bx + sock_t.rx_len], cx
        mov di, [bx + sock_t.rx_buf]
        mov si, di
        add si, dx
        rep movsb
.ret:   ret
.empty: mov ax, [bx + sock_t.error]
        test ax, ax
        jnz .fail
.wait:  mov dx, -EAGAIN
.timed: test byte [bx + sock_t.flags], SF_TIMED
        jz .ret
        mov ax, [bx + sock_t.pend_until]
        sub ax, [now]
        jg wake_within                  ; not yet: wake then
        mov ax, dx
        jmp sock_answer

; sock_datagram_out: send the datagram a UDP or ICMP socket holds in its tx buffer to its peer. An ICMP socket's
; message gets the socket's identifier and its checksum.
;   in:  BX = the socket
;   out: CF clear when it went out; CF set and AX as ip_output gives it when not (0: ARP is asking)
sock_datagram_out:
        mov cx, [bx + sock_t.tx_len]
        mov si, [bx + sock_t.tx_buf]
        cmp byte [bx + sock_t.type], SOCK_RAW
        je .icmp
        mov di, TX_UDP_DATA
        push cx
        rep movsb
        pop cx
        mov dx, [bx + sock_t.lport]
        mov ax, [bx + sock_t.rport]
        lea si, [bx + sock_t.rip]
        jmp udp_output
.icmp:  mov di, TX_L4
        push cx
        rep movsb
        pop cx
        mov ax, [bx + sock_t.lport]
        mov [TX_L4 + ICMP_ID], ax
        mov si, TX_L4
        call icmp_finish
        lea si, [bx + sock_t.rip]
        mov al, IP_PROTO_ICMP
        jmp ip_output

; sock_deliver: queue an arriving datagram in the socket it is for: the one of that kind with that local port (a
; socket with a peer set takes only that peer's). With no such socket, or no room in its queue, it is dropped.
;   in:  AL = SOCK_DGRAM or SOCK_RAW, DI = the local port (SOCK_RAW: the ICMP identifier), BX = the sender's address
;        (4 bytes), DX = the sender's port, SI = the bytes, CX = their length
;   out: nothing (registers changed)
sock_deliver:
        mov bp, bx                      ; BP = the sender's address (SS = DS in a program)
        mov bx, sock_table
.next:  cmp al, [bx + sock_t.type]
        jne .skip
        cmp di, [bx + sock_t.lport]
        jne .skip
        push ax
        mov ax, [bx + sock_t.rip]
        or ax, [bx + sock_t.rip + 2]
        jz .mine                        ; no peer set: from anyone
        mov ax, [bp]
        cmp ax, [bx + sock_t.rip]
        jne .other
        mov ax, [bp + 2]
        cmp ax, [bx + sock_t.rip + 2]
        jne .other
        cmp byte [bx + sock_t.type], SOCK_RAW
        je .mine
        cmp dx, [bx + sock_t.rport]
        je .mine
.other: pop ax
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
.drop:  ret
.mine:  pop ax
        mov ax, RX_SIZE - DGRAM_HEAD
        sub ax, [bx + sock_t.rx_len]
        jb .drop
        cmp cx, ax
        ja .drop
        mov di, [bx + sock_t.rx_buf]
        add di, [bx + sock_t.rx_len]
        mov ax, cx
        stosw                           ; its length,
        mov ax, [bp]
        stosw                           ; its sender: address, port, and the time-to-live it arrived with
        mov ax, [bp + 2]
        stosw
        mov ax, dx
        stosw
        push bx
        mov bx, [rx_ip]
        mov al, [bx + IP_TTL_FIELD]
        pop bx
        xor ah, ah
        stosw
        add [bx + sock_t.rx_len], cx
        add word [bx + sock_t.rx_len], DGRAM_HEAD
        rep movsb                       ; and its bytes
        ret

; sock_unreachable: an ICMP "destination unreachable" arrived: it carries the start of the packet that could not be
; delivered. The UDP socket that sent it gets the error (its next read gives it); a TCP connection still opening
; fails with it.
;   in:  SI = the ICMP message, CX = its length
;   out: nothing (registers changed)
sock_unreachable:
        cmp cx, ICMP_HEADER + IP_HEADER + 8
        jb .done
        mov dx, EHOSTUNREACH
        cmp byte [si + ICMP_CODE], ICMP_CODE_PORT
        jne .packet
        mov dx, ECONNREFUSED            ; DX = the error
.packet:
        add si, ICMP_HEADER             ; SI = the packet's IP header
        mov al, [si + IP_VER_IHL]
        and ax, 0x000F
        shl ax, 1
        shl ax, 1
        mov di, si
        add di, ax                      ; DI = what it carried: both protocols start with the two ports
        add ax, ICMP_HEADER + 8
        cmp ax, cx
        ja .done
        mov ah, SOCK_DGRAM
        cmp byte [si + IP_PROTO], IP_PROTO_UDP
        je .ports
        mov ah, SOCK_STREAM
        cmp byte [si + IP_PROTO], IP_PROTO_TCP
        jne .done
.ports: mov cx, [di]
        xchg cl, ch                     ; CX = our port,
        mov bp, [di + 2]
        xchg bp, ax
        xchg al, ah
        xchg bp, ax                     ; BP = the peer's
        mov bx, sock_table
.next:  cmp ah, [bx + sock_t.type]
        jne .skip
        cmp cx, [bx + sock_t.lport]
        jne .skip
        cmp bp, [bx + sock_t.rport]
        jne .skip
        mov di, [si + IP_DST]
        cmp di, [bx + sock_t.rip]
        jne .skip
        mov di, [si + IP_DST + 2]
        cmp di, [bx + sock_t.rip + 2]
        jne .skip
        cmp ah, SOCK_DGRAM
        jne .tcp
        mov [bx + sock_t.error], dx
        ret
.tcp:   cmp byte [bx + sock_t.state], TCP_SYN_SENT
        jne .done
        mov ax, dx
        jmp tcp_abort
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
.done:  ret
