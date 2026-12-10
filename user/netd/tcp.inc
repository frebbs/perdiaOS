; user/netd/tcp.inc: TCP (RFC 793), the sending side: connections' state, segments out, the retransmission timer.
;
; Job: TCP makes a reliable stream of bytes out of IP's packets. Each end numbers the bytes it sends (SEQUENCE
; numbers, 32 bits, starting from a number of its choice) and tells the other which byte it expects next (the
; ACKNOWLEDGEMENT); what is not acknowledged in time is sent again. A segment is carried in an IP packet (protocol 6):
;   0-1 source port   2-3 destination port   4-7 sequence number of its first byte   8-11 acknowledgement
;   12 header length (in 32-bit words, in the high four bits)   13 flags: FIN 01h, SYN 02h, RST 04h, PSH 08h, ACK 10h
;   14-15 window: how many more bytes the sender of this segment can take   16-17 checksum   18-19 urgent (unused)
;   then options (only "maximum segment size", kind 2, in a SYN) and the data.
; A connection OPENS with three segments (SYN; SYN and ACK; ACK: each side's SYN takes one sequence number) and each
; direction CLOSES with a FIN (which takes one too) and its acknowledgement. The states are RFC 793's:
;   CLOSED, LISTEN (waiting for a SYN), SYN_SENT (ours sent), SYN_RCVD (theirs answered), ESTABLISHED,
;   FIN_WAIT_1 (our FIN sent), FIN_WAIT_2 (and acknowledged), CLOSE_WAIT (their FIN received), CLOSING (both FINs,
;   ours not acknowledged yet), LAST_ACK (theirs received, ours sent), TIME_WAIT (both done: a short wait).
;
; A socket's bytes to send wait in its tx buffer from the first unacknowledged one (snd_una); snd_nxt is the next
; to send for the first time. tcp_output sends what the peer's window allows, at most "mss" bytes a segment.
; THE TIMER runs while anything is unacknowledged: when it fires, everything from snd_una is sent again (go-back-N)
; and the wait doubles (1 s, 2 s, ... 16 s); after TCP_RETRIES firings in a row the connection is given up
; (ETIMEDOUT). An acknowledgement of new bytes sets the wait back to one second.
;
; Limits (docs/NETWORK.md): the wait is not measured from round-trip times (no RFC 6298 estimator); no congestion
; control, no fast retransmit, no delayed or selective acknowledgements; a segment that arrives out of order is
; dropped and asked for again; the window offered is the room in a 2 KB buffer; a LISTEN socket takes one connection
; (no backlog); no simultaneous open; no urgent data; TIME_WAIT lasts two seconds.

TCP_CLOSED          equ 0               ; sock_t.state
TCP_LISTEN          equ 1
TCP_SYN_SENT        equ 2
TCP_SYN_RCVD        equ 3
TCP_ESTABLISHED     equ 4
TCP_FIN_WAIT_1      equ 5
TCP_FIN_WAIT_2      equ 6
TCP_CLOSE_WAIT      equ 7
TCP_CLOSING         equ 8
TCP_LAST_ACK        equ 9
TCP_TIME_WAIT       equ 10
TCP_FIN             equ 0x01            ; the flags
TCP_SYN             equ 0x02
TCP_RST             equ 0x04
TCP_PSH             equ 0x08
TCP_ACK             equ 0x10
TCP_HEADER          equ 20
TCP_SPORT           equ 0               ; the header's fields
TCP_DPORT           equ 2
TCP_SEQ             equ 4
TCP_ACKNO           equ 8
TCP_OFFSET          equ 12
TCP_FLAGS           equ 13
TCP_WINDOW          equ 14
TCP_CKSUM           equ 16
TCP_MSS             equ 1024            ; the longest segment asked of the peer, and sent
TCP_MSS_DEFAULT     equ 536             ; what a peer that names none takes (RFC 1122)
TCP_OPT_MSS         equ 0x0402          ; the option's kind (2) and length (4), as MOV reads them
TCP_RTO             equ 100             ; jiffies before the first retransmission,
TCP_RTO_MAX         equ 1600            ;   doubled up to this
TCP_RETRIES         equ 6               ; retransmissions in a row before giving up
TCP_TIME_WAIT_TICKS equ 200
TCP_LINGER          equ 3000            ; jiffies a closed socket's connection may take to finish

        section .bss
; The segment being built (tcp_emit): from a socket (tcp_send), or to answer a segment no socket wants (tcp_refuse).
to_rip              resb 4
to_lport            resw 1
to_rport            resw 1
to_seq              resd 1
to_ack              resd 1
to_wnd              resw 1
to_flags            resb 1
tcp_iss_count       resw 1              ; makes each connection's first sequence number differ

        section .text

; tcp_emit: build the segment the "to_" variables describe at TX_L4 and send it. A SYN carries the option naming the
; longest segment this end takes.
;   in:  SI = its data, CX = the data's length
;   out: nothing; every register kept
tcp_emit:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov di, TX_L4
        mov ax, [to_lport]
        xchg al, ah
        stosw
        mov ax, [to_rport]
        xchg al, ah
        stosw
        mov ax, [to_seq + 2]
        xchg al, ah
        stosw
        mov ax, [to_seq]
        xchg al, ah
        stosw
        mov ax, [to_ack + 2]
        xchg al, ah
        stosw
        mov ax, [to_ack]
        xchg al, ah
        stosw
        mov ah, [to_flags]
        mov al, 0x50                    ; a header of five words,
        test ah, TCP_SYN
        jz .flags
        mov al, 0x60                    ; or six: the option
.flags: stosw
        mov ax, [to_wnd]
        xchg al, ah
        stosw
        xor ax, ax
        stosw                           ; the checksum, for now
        stosw                           ; urgent: unused
        test byte [to_flags], TCP_SYN
        jz .data
        mov ax, TCP_OPT_MSS
        stosw
        mov ax, (TCP_MSS >> 8) | ((TCP_MSS & 0xFF) << 8)
        stosw
.data:  rep movsb
        mov cx, di
        sub cx, TX_L4                   ; CX = the segment's length
        mov si, TX_L4
        mov bx, to_rip
        mov di, if_ip
        mov al, IP_PROTO_TCP
        call l4_cksum
        mov [TX_L4 + TCP_CKSUM], dx
        mov si, to_rip
        call ip_output                  ; (not sent while ARP asks: the timer sends it again)
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; tcp_send: send a segment of a socket's connection; the caller has put its sequence number in to_seq. It carries
; the acknowledgement of what was received and the window: the room left in the socket's rx buffer.
;   in:  BX = the socket, AL = the flags, SI = the data, CX = its length
;   out: nothing; every register kept
tcp_send:
        push ax
        mov [to_flags], al
        mov ax, [bx + sock_t.rip]
        mov [to_rip], ax
        mov ax, [bx + sock_t.rip + 2]
        mov [to_rip + 2], ax
        mov ax, [bx + sock_t.lport]
        mov [to_lport], ax
        mov ax, [bx + sock_t.rport]
        mov [to_rport], ax
        mov ax, [bx + sock_t.rcv_nxt]
        mov [to_ack], ax
        mov ax, [bx + sock_t.rcv_nxt + 2]
        mov [to_ack + 2], ax
        mov ax, RX_SIZE
        sub ax, [bx + sock_t.rx_len]
        mov [to_wnd], ax
        pop ax
        jmp tcp_emit

; tcp_seq_next: the sequence number of the next new byte, into to_seq.
;   in:  BX = the socket
;   out: nothing; AX changed
tcp_seq_next:
        mov ax, [bx + sock_t.snd_nxt]
        mov [to_seq], ax
        mov ax, [bx + sock_t.snd_nxt + 2]
        mov [to_seq + 2], ax
        ret

; tcp_ack: send an acknowledgement with no data (also how a window that has opened is announced).
;   in:  BX = the socket
;   out: nothing; every register kept
tcp_ack:
        push ax
        push cx
        call tcp_seq_next
        mov al, TCP_ACK
        xor cx, cx
        call tcp_send
        pop cx
        pop ax
        ret

; tcp_send_rst: tell the peer the connection is over, abruptly.
;   in:  BX = the socket
;   out: nothing; every register kept
tcp_send_rst:
        push ax
        push cx
        call tcp_seq_next
        mov al, TCP_RST | TCP_ACK
        xor cx, cx
        call tcp_send
        pop cx
        pop ax
        ret

; tcp_send_syn: send (again) the segment that opens the connection: a SYN, or a SYN and ACK in answer to one.
;   in:  BX = the socket (SYN_SENT or SYN_RCVD)
;   out: nothing; AX, CX changed
tcp_send_syn:
        mov ax, [bx + sock_t.snd_una]   ; the SYN has the first sequence number
        mov [to_seq], ax
        mov ax, [bx + sock_t.snd_una + 2]
        mov [to_seq + 2], ax
        mov al, TCP_SYN
        cmp byte [bx + sock_t.state], TCP_SYN_SENT
        je .send
        mov al, TCP_SYN | TCP_ACK
.send:  xor cx, cx
        jmp tcp_send

; tcp_timer_start: start the retransmission timer: it fires sock_t.rto jiffies from now.
;   in:  BX = the socket
;   out: nothing; AX changed
tcp_timer_start:
        mov ax, [now]
        add ax, [bx + sock_t.rto]
        mov [bx + sock_t.timer], ax
        mov byte [bx + sock_t.timer_on], 1
        ret

; tcp_open: start a connection's numbering: a first sequence number of this end's choice, the timer's first wait.
;   in:  BX = the socket
;   out: nothing; AX, DX changed
tcp_open:
        inc word [tcp_iss_count]
        mov ax, [tcp_iss_count]
        mov dx, [now]
        add dx, ax
        xchg al, ah
        mov [bx + sock_t.snd_una], ax
        mov [bx + sock_t.snd_una + 2], dx
        add ax, 1                       ; the SYN takes one number
        adc dx, 0
        mov [bx + sock_t.snd_nxt], ax
        mov [bx + sock_t.snd_nxt + 2], dx
        mov word [bx + sock_t.mss], TCP_MSS_DEFAULT
        mov word [bx + sock_t.rto], TCP_RTO
        mov byte [bx + sock_t.retries], 0
        mov word [bx + sock_t.tx_len], 0
        mov word [bx + sock_t.rx_len], 0
        and byte [bx + sock_t.flags], SF_ORPHAN | SF_LISTENER | SF_TIMED
        ret

; tcp_connect: open a connection to the socket's peer: a SYN, and the timer.
;   in:  BX = the socket (its addresses set)
;   out: nothing (registers changed)
tcp_connect:
        call tcp_open
        mov byte [bx + sock_t.state], TCP_SYN_SENT
        call tcp_send_syn
        jmp tcp_timer_start

; tcp_output: send what can be sent: the bytes of the tx buffer not sent yet, as far as the peer's window allows,
; then the FIN when the program has finished sending.
;   in:  BX = the socket
;   out: nothing (registers changed)
tcp_output:
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb .done
.more:  test byte [bx + sock_t.flags], SF_FIN_SENT
        jnz .done
        mov ax, [bx + sock_t.snd_nxt]
        sub ax, [bx + sock_t.snd_una]   ; AX = the bytes sent and not acknowledged
        mov cx, [bx + sock_t.tx_len]
        sub cx, ax                      ; CX = the bytes not sent yet
        jbe .fin
        mov dx, [bx + sock_t.snd_wnd]
        test dx, dx
        jnz .window
        inc dx                          ; a closed window is probed with one byte
.window:
        sub dx, ax
        jbe .done                       ; the window is full
        cmp cx, dx
        jbe .fits
        mov cx, dx
.fits:  cmp cx, [bx + sock_t.mss]
        jbe .send
        mov cx, [bx + sock_t.mss]
.send:  mov si, [bx + sock_t.tx_buf]
        add si, ax
        call tcp_seq_next
        mov al, TCP_ACK | TCP_PSH
        call tcp_send
        add [bx + sock_t.snd_nxt], cx
        adc word [bx + sock_t.snd_nxt + 2], 0
        call .timer
        jmp .more
.fin:   test byte [bx + sock_t.flags], SF_FIN_WANTED
        jz .done
        call tcp_seq_next
        mov al, TCP_FIN | TCP_ACK
        xor cx, cx
        call tcp_send
        add word [bx + sock_t.snd_nxt], 1
        adc word [bx + sock_t.snd_nxt + 2], 0
        or byte [bx + sock_t.flags], SF_FIN_SENT
        mov al, TCP_FIN_WAIT_1
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        je .state
        cmp byte [bx + sock_t.state], TCP_CLOSE_WAIT
        jne .timer
        mov al, TCP_LAST_ACK
.state: mov [bx + sock_t.state], al
.timer: cmp byte [bx + sock_t.timer_on], 0
        jne .done
        call tcp_timer_start
.done:  ret

; tcp_resend: send again everything not acknowledged: the SYN while the connection opens, else the bytes from
; snd_una on (and the FIN after them).
;   in:  BX = the socket
;   out: nothing (registers changed)
tcp_resend:
        mov al, [bx + sock_t.state]
        cmp al, TCP_SYN_SENT
        je tcp_send_syn
        cmp al, TCP_SYN_RCVD
        je tcp_send_syn
        mov ax, [bx + sock_t.snd_una]
        mov [bx + sock_t.snd_nxt], ax
        mov ax, [bx + sock_t.snd_una + 2]
        mov [bx + sock_t.snd_nxt + 2], ax
        test byte [bx + sock_t.flags], SF_FIN_ACKED
        jnz .done
        and byte [bx + sock_t.flags], ~SF_FIN_SENT
        jmp tcp_output
.done:  ret

; tcp_done: the connection has ended in order. The socket stays for its program to read what is left; a socket
; whose program closed it is free.
;   in:  BX = the socket
;   out: nothing
tcp_done:
        mov byte [bx + sock_t.state], TCP_CLOSED
        mov byte [bx + sock_t.timer_on], 0
        test byte [bx + sock_t.flags], SF_ORPHAN
        jz .done
        mov byte [bx + sock_t.type], 0
.done:  ret

; tcp_abort: the connection has failed: the program's next request gets the error. A connection that was still
; answering a SYN goes back to listening.
;   in:  BX = the socket, AX = the errno
;   out: nothing
tcp_abort:
        cmp byte [bx + sock_t.state], TCP_SYN_RCVD
        jne .fail
        test byte [bx + sock_t.flags], SF_LISTENER
        jz .fail
        mov byte [bx + sock_t.state], TCP_LISTEN
        mov byte [bx + sock_t.timer_on], 0
        ret
.fail:  mov [bx + sock_t.error], ax
        mov word [bx + sock_t.tx_len], 0
        jmp tcp_done

; tcp_tick: a socket's timers: the retransmission timer (or TIME_WAIT's end), and the time a closed socket's
; connection is given to finish.
;   in:  BX = the socket (SOCK_STREAM)
;   out: nothing (registers changed, BX kept)
tcp_tick:
        test byte [bx + sock_t.flags], SF_ORPHAN
        jz .timer
        mov ax, [bx + sock_t.linger]
        sub ax, [now]
        jg .linger
        call tcp_send_rst               ; it took too long: over, and the socket is free
        mov byte [bx + sock_t.type], 0
        ret
.linger:
        call wake_within
.timer: cmp byte [bx + sock_t.timer_on], 0
        je .done
        mov ax, [bx + sock_t.timer]
        sub ax, [now]
        jle .fire
        jmp wake_within
.fire:  cmp byte [bx + sock_t.state], TCP_TIME_WAIT
        je tcp_done
        cmp word [bx + sock_t.snd_wnd], 0
        jne .count
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jae .again                      ; a closed window is probed for as long as it stays closed
.count: inc byte [bx + sock_t.retries]
        cmp byte [bx + sock_t.retries], TCP_RETRIES
        jbe .again
        cmp byte [bx + sock_t.state], TCP_ESTABLISHED
        jb .gone
        call tcp_send_rst
.gone:  mov ax, ETIMEDOUT
        jmp tcp_abort
.again: mov ax, [bx + sock_t.rto]
        cmp ax, TCP_RTO_MAX
        jae .resend
        shl word [bx + sock_t.rto], 1
.resend:
        call tcp_resend
        call tcp_timer_start
        mov ax, [bx + sock_t.rto]
        jmp wake_within
.done:  ret
