; user/netd/icmp.inc: ICMP (RFC 792), IP's own messages: echo (ping), and "destination unreachable".
;
; Job: an ICMP message is carried in an IP packet (protocol 1):
;   0 type   1 code   2-3 checksum of the whole message   4- depends on the type
; Echo request (type 8) and echo reply (type 0): 4-5 an identifier, 6-7 a sequence number, then any bytes, which
; the reply brings back unchanged.
;   - A request for this machine is answered (the same message, type 0).
;   - A reply goes to the SOCK_RAW socket whose identifier it carries (user/netd/sock.inc): /bin/ping.
;   - Destination unreachable (type 3) carries the IP header and first 8 bytes of the packet that could not be
;     delivered: for one of our UDP datagrams or TCP connection requests, its socket gets the error
;     (ECONNREFUSED for "port unreachable", else EHOSTUNREACH).
; Nothing else is acted on (no redirects, no time exceeded), and no unreachable messages are sent.

ICMP_ECHO_REPLY     equ 0
ICMP_UNREACHABLE    equ 3
ICMP_ECHO           equ 8
ICMP_CODE_PORT      equ 3               ; unreachable: nothing listens on the port
ICMP_TYPE           equ 0               ; the message's fields
ICMP_CODE           equ 1
ICMP_CKSUM          equ 2
ICMP_ID             equ 4
ICMP_SEQ            equ 6
ICMP_HEADER         equ 8

        section .text

; icmp_input: an ICMP message arrived.
;   in:  SI = the message, CX = its length (rx_ip = its packet's header)
;   out: nothing (registers changed)
icmp_input:
        cmp cx, ICMP_HEADER
        jb .done
        xor dx, dx
        call cksum_add
        inc dx                          ; a message with its checksum sums to FFFFh
        jnz .done
        mov al, [si + ICMP_TYPE]
        cmp al, ICMP_ECHO
        je .echo
        cmp al, ICMP_ECHO_REPLY
        je .reply
        cmp al, ICMP_UNREACHABLE
        jne .done
        jmp sock_unreachable
.reply: mov bx, [rx_ip]
        lea bx, [bx + IP_SRC]
        xor dx, dx                      ; (no port)
        mov al, SOCK_RAW
        mov di, [si + ICMP_ID]          ; the socket's identifier, as it wrote it
        jmp sock_deliver
.echo:  cmp cx, L4_MAX
        ja .done
        mov di, TX_L4                   ; the same message back, as a reply
        push cx
        rep movsb
        pop cx
        mov byte [TX_L4 + ICMP_TYPE], ICMP_ECHO_REPLY
        mov si, TX_L4
        call icmp_finish
        mov si, [rx_ip]
        lea si, [si + IP_SRC]
        mov al, IP_PROTO_ICMP
        call ip_output
.done:  ret

; icmp_finish: write an ICMP message's checksum.
;   in:  SI = the message, CX = its length
;   out: nothing; DX changed
icmp_finish:
        mov word [si + ICMP_CKSUM], 0
        xor dx, dx
        call cksum_add
        not dx
        mov [si + ICMP_CKSUM], dx
        ret
