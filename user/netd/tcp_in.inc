; user/netd/tcp_in.inc: TCP, the receiving side: what each arriving segment does to its connection.
;
; Job: the steps of RFC 793's "segment arrives", in its order, cut to what this stack keeps (user/netd/tcp.inc has
; the states and the limits):
;   1. the checksum, and the socket: the one whose ports and peer match, else one that listens on the port. A
;      segment nobody wants is answered with a RST (tcp_refuse), so the sender stops at once (ECONNREFUSED there);
;   2. LISTEN: a SYN starts a connection: answered with SYN and ACK. SYN_SENT: the answer to our SYN completes it;
;   3. otherwise, is the segment's first byte the one expected (rcv_nxt)? Bytes received before are cut off its
;      front; a segment from further on is dropped and the expected byte asked for again (an ACK);
;   4. a RST ends the connection (ECONNRESET);
;   5. its ACK: bytes the peer has now received leave the tx buffer, the timer is set again or stopped; our FIN
;      acknowledged moves the closing on;
;   6. its data goes into the rx buffer, as much as fits (the rest will come again), and is acknowledged;
;   7. its FIN: the peer will send no more (a read then gives 0 once the buffer is empty).
; The segment's fields are kept in the "seg_" variables, as numbers.

        section .bss
seg_src             resw 1              ; where the sender's IP address is (in rx_frame)
seg_data            resw 1              ; where its data is, and how much
seg_len             resw 1
seg_options         resw 1              ; where its options are, and how many bytes
seg_optlen          resw 1
seg_seq             resd 1
seg_ack             resd 1
seg_wnd             resw 1
seg_sport           resw 1
seg_dport           resw 1
seg_flags           resb 1
seg_reply           resb 1              ; 1 when the segment must be acknowledged

        section .text

; tcp_input: a TCP segment arrived.
;   in:  SI = the segment, CX = its length (rx_ip = its packet's header)
;   out: nothing (registers changed)
tcp_input:
        cmp cx, TCP_HEADER
        jb .drop
        mov bx, [rx_ip]
        lea di, [bx + IP_DST]
        add bx, IP_SRC
        mov al, IP_PROTO_TCP
        call l4_cksum
        test dx, dx
        jnz .drop
        mov [seg_src], bx
        xor ax, ax
        mov al, [si + TCP_OFFSET]
        shr al, 1
        shr al, 1
        and al, 0x3C                    ; AX = the header's length
        cmp ax, TCP_HEADER
        jb .drop
        cmp ax, cx
        ja .drop
        lea di, [si + TCP_HEADER]
        mov [seg_options], di
        mov di, si
        add di, ax
        mov [seg_data], di
        sub cx, ax
        mov [seg_len], cx
        sub ax, TCP_HEADER
        mov [seg_optlen], ax
        mov al, [si + TCP_FLAGS]
        mov [seg_flags], al
        mov byte [seg_reply], 0
        mov di, seg_seq
        lea bx, [si + TCP_SEQ]
        call .number
        lea bx, [si + TCP_ACKNO]
        call .number
        mov ax, [si + TCP_WINDOW]
        xchg al, ah
        stosw
        mov ax, [si + TCP_SPORT]
        xchg al, ah
        stosw
        mov ax, [si + TCP_DPORT]
        xchg al, ah
        stosw
        call tcp_find                   ; BX = its socket
        jc tcp_refuse
        mov al, [bx + sock_t.state]
        cmp al, TCP_LISTEN
        je tcp_in_listen
        cmp al, TCP_SYN_SENT
        je tcp_in_syn_sent
        jmp tcp_in_open
.drop:  ret
.number:                                ; a 32-bit field at BX, as a number, to DI
        mov ax, [bx + 2]
        xchg al, ah
        stosw
        mov ax, [bx]
        xchg al, ah
        stosw
        ret

; tcp_find: the socket a segment is for: the connection with its ports and peer, else a listener on its port.
;   in:  the seg_ variables
;   out: CF clear and BX = the socket; or CF set when there is none
tcp_find:
        push si
        push di
        xor di, di                      ; DI = a listener found on the way
        mov bx, sock_table
.next:  cmp byte [bx + sock_t.type], SOCK_STREAM
        jne .skip
        mov ax, [seg_dport]
        cmp ax, [bx + sock_t.lport]
        jne .skip
        mov al, [bx + sock_t.state]
        cmp al, TCP_LISTEN
        jne .conn
        mov di, bx
        jmp .skip
.conn:  cmp al, TCP_CLOSED
        je .skip
        mov ax, [seg_sport]
        cmp ax, [bx + sock_t.rport]
        jne .skip
        mov si, [seg_src]
        mov ax, [si]
        cmp ax, [bx + sock_t.rip]
        jne .skip
        mov ax, [si + 2]
        cmp ax, [bx + sock_t.rip + 2]
        je .found
.skip:  add bx, sock_t_size
        cmp bx, sock_table_end
        jb .next
        mov bx, di
        cmp bx, 1                       ; CF set when no listener either
.found: pop di
        pop si
        ret

; tcp_refuse: answer a segment that belongs to no connection with a RST (never a RST with one).
;   in:  the seg_ variables
;   out: nothing (registers changed)
tcp_refuse:
        test byte [seg_flags], TCP_RST
        jnz .done
        mov si, [seg_src]
        mov di, to_rip
        movsw
        movsw
        mov ax, [seg_dport]
        stosw                           ; to_lport,
        mov ax, [seg_sport]
        stosw                           ; to_rport
        mov ax, [seg_ack]               ; with their ACK: the RST has the number they expect
        mov dx, [seg_ack + 2]
        mov cl, TCP_RST
        test byte [seg_flags], TCP_ACK
        jnz .send
        mov ax, [seg_seq]               ; else it acknowledges all the segment took
        mov dx, [seg_seq + 2]
        add ax, [seg_len]
        adc dx, 0
        test byte [seg_flags], TCP_SYN | TCP_FIN
        jz .ack
        add ax, 1
        adc dx, 0
.ack:   mov [to_ack], ax
        mov [to_ack + 2], dx
        xor ax, ax
        xor dx, dx
        mov cl, TCP_RST | TCP_ACK
.send:  mov [to_seq], ax
        mov [to_seq + 2], dx
        mov [to_flags], cl
        mov word [to_wnd], 0
        xor cx, cx
        call tcp_emit
.done:  ret

; tcp_take_syn: what a SYN brings: the peer's first sequence number (rcv_nxt is the one after), its window, and
; from the options the longest segment it takes.
;   in:  BX = the socket, the seg_ variables
;   out: nothing; AX, CX, DX, SI changed
tcp_take_syn:
        mov ax, [seg_seq]
        mov dx, [seg_seq + 2]
        add ax, 1
        adc dx, 0
        mov [bx + sock_t.rcv_nxt], ax
        mov [bx + sock_t.rcv_nxt + 2], dx
        mov ax, [seg_wnd]
        mov [bx + sock_t.snd_wnd], ax
        mov si, [seg_options]
        mov cx, [seg_optlen]
.option:
        cmp cx, 2
        jb .done
        lodsb
        cmp al, 1                       ; 0 ends the options, 1 is padding
        jb .done
        je .pad
        mov dl, al
        lodsb
        xor ah, ah                      ; AX = the option's length, its two first bytes included
        cmp ax, 2
        jb .done
        cmp ax, cx
        ja .done
        sub cx, ax
        cmp dl, 2
        jne .other
        cmp al, 4
        jne .other
        mov dx, [si]
        xchg dl, dh                     ; the longest segment the peer takes
        cmp dx, TCP_MSS
        jbe .mss
        mov dx, TCP_MSS
.mss:   mov [bx + sock_t.mss], dx
.other: add si, ax
        sub si, 2
        jmp .option
.pad:   dec cx
        jmp .option
.done:  ret

; tcp_in_listen: a segment for a listening socket: a SYN starts a connection with its sender.
;   in:  BX = the socket, the seg_ variables
;   out: nothing (registers changed)
tcp_in_listen:
        mov al, [seg_flags]
        test al, TCP_RST
        jnz .done
        test al, TCP_ACK
        jnz tcp_refuse
        test al, TCP_SYN
        jz .done
        mov si, [seg_src]
        lea di, [bx + sock_t.rip]
        movsw
        movsw
        mov ax, [seg_sport]
        mov [bx + sock_t.rport], ax
        call tcp_open
        call tcp_take_syn
        or byte [bx + sock_t.flags], SF_LISTENER
        mov byte [bx + sock_t.state], TCP_SYN_RCVD
        call tcp_send_syn
        jmp tcp_timer_start
.done:  ret

; tcp_in_syn_sent: a segment for a connection being opened: the peer's SYN and ACK complete it; a RST refuses it.
;   in:  BX = the socket, the seg_ variables
;   out: nothing (registers changed)
tcp_in_syn_sent:
        mov al, [seg_flags]
        test al, TCP_ACK
        jz .no_ack
        mov cx, [seg_ack]               ; it must acknowledge our SYN, no more and no less
        cmp cx, [bx + sock_t.snd_nxt]
        jne tcp_refuse
        mov cx, [seg_ack + 2]
        cmp cx, [bx + sock_t.snd_nxt + 2]
        jne tcp_refuse
        test al, TCP_RST
        jz .syn
        mov ax, ECONNREFUSED            ; nothing listens there
        jmp tcp_abort
.syn:   test al, TCP_SYN
        jz .done
        call tcp_take_syn
        mov ax, [seg_ack]
        mov [bx + sock_t.snd_una], ax
        mov ax, [seg_ack + 2]
        mov [bx + sock_t.snd_una + 2], ax
        call tcp_established
        jmp tcp_ack
.no_ack:                                ; (a SYN alone would be a simultaneous open: not done)
.done:  ret

; tcp_established: the three segments have been exchanged: the connection is open.
;   in:  BX = the socket
;   out: nothing
tcp_established:
        mov byte [bx + sock_t.state], TCP_ESTABLISHED
        mov byte [bx + sock_t.timer_on], 0
        mov byte [bx + sock_t.retries], 0
        mov word [bx + sock_t.rto], TCP_RTO
        or byte [bx + sock_t.flags], SF_WAS_OPEN
        ret

; tcp_in_open: a segment for a connection that is open, opening (SYN_RCVD) or closing: steps 3 to 7 of the file's
; header.
;   in:  BX = the socket, the seg_ variables
;   out: nothing (registers changed)
tcp_in_open:
        mov ax, [bx + sock_t.rcv_nxt]   ; 3: DX:AX = the bytes of it received before
        mov dx, [bx + sock_t.rcv_nxt + 2]
        sub ax, [seg_seq]
        sbb dx, [seg_seq + 2]
        jz .near
        test byte [seg_flags], TCP_RST  ; from further on, or from long ago: say what is expected
        jnz .ret
        jmp tcp_ack
.near:  test byte [seg_flags], TCP_RST  ; 4
        jz .cut
        test ax, ax
        jnz .ret                        ; (only a RST with exactly the expected number counts)
        mov ax, ECONNRESET
        jmp tcp_abort
.cut:   test ax, ax
        jz .acked
        mov byte [seg_reply], 1         ; it repeats bytes: the peer has not seen our acknowledgement
        cmp ax, [seg_len]
        jbe .trim
        and byte [seg_flags], ~TCP_FIN  ; all of it was received before, its FIN (or SYN) too
        mov ax, [seg_len]
.trim:  add [seg_data], ax
        sub [seg_len], ax
.acked: test byte [seg_flags], TCP_ACK  ; 5
        jz .ret
        cmp byte [bx + sock_t.state], TCP_SYN_RCVD
        jne .ack
        mov ax, [seg_ack]               ; the ACK of our SYN and ACK opens the connection
        mov dx, [seg_ack + 2]
        cmp ax, [bx + sock_t.snd_nxt]
        jne tcp_refuse
        cmp dx, [bx + sock_t.snd_nxt + 2]
        jne tcp_refuse
        mov [bx + sock_t.snd_una], ax
        mov [bx + sock_t.snd_una + 2], dx
        call tcp_established
.ack:   mov ax, [seg_ack]
        mov dx, [seg_ack + 2]
        sub ax, [bx + sock_t.snd_una]
        sbb dx, [bx + sock_t.snd_una + 2]
        jnz .data                       ; an old acknowledgement
        mov cx, [bx + sock_t.tx_len]    ; CX = what can be acknowledged: the buffer, and our FIN
        mov dx, cx
        test byte [bx + sock_t.flags], SF_FIN_WANTED
        jz .most
        inc dx
.most:  cmp ax, dx
        jbe .valid
        jmp tcp_ack                     ; of bytes never sent: answered, and the segment dropped
.valid: mov dx, [seg_wnd]
        mov [bx + sock_t.snd_wnd], dx
        test ax, ax
        jz .data
        cmp ax, cx
        jbe .drain
        or byte [bx + sock_t.flags], SF_FIN_SENT | SF_FIN_ACKED
        mov ax, cx
.drain: sub cx, ax                      ; the acknowledged bytes leave the buffer; the rest moves down
        mov [bx + sock_t.tx_len], cx
        mov di, [bx + sock_t.tx_buf]
        mov si, di
        add si, ax
        rep movsb
        mov ax, [seg_ack]
        mov dx, [seg_ack + 2]
        mov [bx + sock_t.snd_una], ax
        mov [bx + sock_t.snd_una + 2], dx
        sub ax, [bx + sock_t.snd_nxt]   ; (after a retransmission snd_nxt may be behind what was acknowledged)
        sbb dx, [bx + sock_t.snd_nxt + 2]
        js .unacked
        add [bx + sock_t.snd_nxt], ax
        adc [bx + sock_t.snd_nxt + 2], dx
        xor ax, ax
        xor dx, dx
.unacked:
        mov byte [bx + sock_t.retries], 0
        mov word [bx + sock_t.rto], TCP_RTO
        mov byte [bx + sock_t.timer_on], 0
        or ax, dx
        jz .closing                     ; everything sent is acknowledged: the timer rests
        call tcp_timer_start
.closing:
        test byte [bx + sock_t.flags], SF_FIN_ACKED
        jz .data
        mov al, [bx + sock_t.state]     ; our FIN is acknowledged
        cmp al, TCP_LAST_ACK
        je tcp_done                     ; both directions are closed
        cmp al, TCP_CLOSING
        je .time_wait
        cmp al, TCP_FIN_WAIT_1
        jne .data
        mov byte [bx + sock_t.state], TCP_FIN_WAIT_2
.data:  mov cx, [seg_len]               ; 6
        jcxz .fin
        mov byte [seg_reply], 1
        mov al, [bx + sock_t.state]
        cmp al, TCP_ESTABLISHED
        jb .reply
        cmp al, TCP_FIN_WAIT_2
        ja .reply                       ; after the peer's FIN there is no more data
        test byte [bx + sock_t.flags], SF_ORPHAN
        jz .store
        call tcp_send_rst               ; data for a program that has closed the socket: nobody will read it
        mov byte [bx + sock_t.type], 0
.ret:   ret
.store: mov ax, RX_SIZE
        sub ax, [bx + sock_t.rx_len]
        cmp cx, ax
        jbe .room
        mov cx, ax                      ; what fits; the rest, and a FIN after it, will be sent again
        and byte [seg_flags], ~TCP_FIN
.room:  mov si, [seg_data]
        mov di, [bx + sock_t.rx_buf]
        add di, [bx + sock_t.rx_len]
        add [bx + sock_t.rx_len], cx
        add [bx + sock_t.rcv_nxt], cx
        adc word [bx + sock_t.rcv_nxt + 2], 0
        rep movsb
.fin:   test byte [seg_flags], TCP_FIN  ; 7
        jz .reply
        mov byte [seg_reply], 1
        mov al, [bx + sock_t.state]
        cmp al, TCP_ESTABLISHED
        jb .reply
        cmp al, TCP_FIN_WAIT_2
        ja .reply
        add word [bx + sock_t.rcv_nxt], 1
        adc word [bx + sock_t.rcv_nxt + 2], 0
        or byte [bx + sock_t.flags], SF_FIN_RCVD
        mov ah, TCP_CLOSE_WAIT
        cmp al, TCP_ESTABLISHED
        je .state
        mov ah, TCP_CLOSING
        cmp al, TCP_FIN_WAIT_1
        je .state
        call tcp_ack
.time_wait:
        mov byte [bx + sock_t.state], TCP_TIME_WAIT
        mov ax, [now]
        add ax, TCP_TIME_WAIT_TICKS
        mov [bx + sock_t.timer], ax
        mov byte [bx + sock_t.timer_on], 1
        ret
.state: mov [bx + sock_t.state], ah
.reply: cmp byte [seg_reply], 0
        je .send
        call tcp_ack
.send:  jmp tcp_output
