; user/netd/udp.inc: UDP (RFC 768): datagrams between ports.
;
; Job: a UDP datagram is carried in an IP packet (protocol 17): an 8-byte header and the data:
;   0-1 source port   2-3 destination port   4-5 length (header and data)   6-7 checksum (0: none was made)
; udp_input checks one that arrived and gives its data to the DHCP client (port 68, user/netd/dhcp.inc) or to the
; SOCK_DGRAM socket bound to its destination port (user/netd/sock.inc); a datagram for a port nobody has is dropped
; (no "port unreachable" is sent back). udp_output sends the data a caller put at TX_UDP_DATA.
; Limits: one datagram is at most NET_DATA_MAX bytes from a socket, and whatever fits one frame coming in.

UDP_HEADER          equ 8
UDP_SPORT           equ 0               ; the header's fields
UDP_DPORT           equ 2
UDP_LENGTH          equ 4
UDP_CKSUM           equ 6
TX_UDP_DATA         equ TX_L4 + UDP_HEADER      ; where a datagram's data is built
PORT_DHCP_CLIENT    equ 68
PORT_DHCP_SERVER    equ 67

        section .text

; udp_input: a UDP datagram arrived.
;   in:  SI = the datagram, CX = its length (rx_ip = its packet's header)
;   out: nothing (registers changed)
udp_input:
        cmp cx, UDP_HEADER
        jb .done
        mov ax, [si + UDP_LENGTH]
        xchg al, ah
        cmp ax, UDP_HEADER
        jb .done
        cmp ax, cx
        ja .done
        mov cx, ax                      ; (the packet may be longer than the datagram: padding)
        cmp word [si + UDP_CKSUM], 0
        je .checked                     ; the sender made no checksum
        mov bx, [rx_ip]
        lea di, [bx + IP_DST]
        add bx, IP_SRC
        mov al, IP_PROTO_UDP
        call l4_cksum
        test dx, dx
        jnz .done
.checked:
        mov di, [si + UDP_DPORT]
        xchg di, ax
        xchg al, ah
        xchg di, ax                     ; DI = the destination port
        mov dx, [si + UDP_SPORT]
        xchg dl, dh                     ; DX = the source port
        add si, UDP_HEADER
        sub cx, UDP_HEADER
        cmp di, PORT_DHCP_CLIENT
        jne .socket
        jmp dhcp_input
.socket:
        mov bx, [rx_ip]
        add bx, IP_SRC
        mov al, SOCK_DGRAM
        jmp sock_deliver
.done:  ret

; udp_output: send the data at TX_UDP_DATA as a datagram.
;   in:  CX = the data's length, DX = the source port, AX = the destination port, SI = the destination (4 bytes)
;   out: CF clear when it went out; CF set and AX as ip_output gives it when not
udp_output:
        push bx
        push cx
        push dx
        push di
        xchg al, ah
        mov [TX_L4 + UDP_DPORT], ax
        xchg dl, dh
        mov [TX_L4 + UDP_SPORT], dx
        add cx, UDP_HEADER
        mov ax, cx
        xchg al, ah
        mov [TX_L4 + UDP_LENGTH], ax
        mov word [TX_L4 + UDP_CKSUM], 0
        push si
        mov bx, si
        mov di, if_ip
        mov si, TX_L4
        mov al, IP_PROTO_UDP
        call l4_cksum
        test dx, dx
        jnz .sum
        dec dx                          ; a checksum of 0 is sent as FFFFh (0 means "none")
.sum:   mov [TX_L4 + UDP_CKSUM], dx
        pop si
        mov al, IP_PROTO_UDP
        call ip_output
        pop di
        pop dx
        pop cx
        pop bx
        ret
