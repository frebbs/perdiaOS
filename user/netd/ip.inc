; user/netd/ip.inc: IPv4 (RFC 791): packets in and out, the checksum, and which neighbour a packet goes to.
;
; Job: an IP packet is a 20-byte header (more with options) and what it carries:
;   0     version (4) and header length in 32-bit words (5: 45h)      1     type of service
;   2-3   total length, header and all                                4-5   identification
;   6-7   flags and fragment offset (2000h: more fragments follow; the low 13 bits: where this piece goes)
;   8     time to live (each router takes one off)                    9     protocol: 1 ICMP, 6 TCP, 17 UDP
;   10-11 the header's checksum                                       12-15 source address   16-19 destination
; ip_input checks a packet (version, lengths, checksum), takes those for this machine (its address, a broadcast, or
; anything while it has no address yet, which is how DHCP's answer arrives) and hands the contents to ICMP, UDP or
; TCP. ip_output puts the header before what one of them built in tx_frame and sends it to the right NEIGHBOUR: the
; destination itself when it is on this network (the same bits under the netmask), else the gateway; the
; neighbour's Ethernet address is ARP's to find (user/netd/arp.inc).
;
; THE CHECKSUM (RFC 1071), IP's, ICMP's, UDP's and TCP's: the 16-bit words are added, each carry out of the top is
; added back in at the bottom, and the result is inverted. Adding the words as the x86 reads them (bytes swapped)
; gives the same sum with its bytes swapped, so nothing needs swapping. UDP and TCP also add a "pseudo header": both
; addresses, the protocol and the length (l4_cksum).
;
; Limits. NO FRAGMENTS: a packet that is a fragment is dropped, and nothing longer than one frame is sent (1500
; bytes; the sockets send far less). Options in a received header are skipped; none are sent. No routing table: one
; network and one gateway. A packet to this machine's own address is not looped back.

IP_HEADER           equ 20
IP_TTL              equ 64
IP_PROTO_ICMP       equ 1
IP_PROTO_TCP        equ 6
IP_PROTO_UDP        equ 17
IP_VER_IHL          equ 0               ; the header's fields
IP_LENGTH           equ 2
IP_ID               equ 4
IP_FRAG             equ 6
IP_TTL_FIELD        equ 8
IP_PROTO            equ 9
IP_CKSUM            equ 10
IP_SRC              equ 12
IP_DST              equ 16
IP_FRAG_MASK        equ 0xFF3F          ; "more fragments" and the offset, as MOV reads the field
TX_IP               equ tx_frame + ETH_HEADER           ; where the packet being built starts,
TX_L4               equ TX_IP + IP_HEADER               ; and what it carries
L4_MAX              equ 1500 - IP_HEADER                ; the most a packet carries

        section .rodata
ip_broadcast        db 255, 255, 255, 255

        section .bss
if_mac              resb ETH_ALEN       ; the interface: the card's address,
if_ip               resb 4              ;   its IP address (0.0.0.0: none yet),
if_mask             resb 4              ;   the netmask,
if_gateway          resb 4              ;   the router to other networks (0.0.0.0: none)
if_dns              resb 4              ;   the name server (for programs: user/libnet)
if_flags            resw 1              ;   NET_IF_*
if_lease            resd 1              ;   DHCP: the seconds the address was lent for
ip_next_id          resw 1              ; the identification of the next packet sent
ip_hop              resb 4              ; the neighbour the packet being sent goes to
rx_ip               resw 1              ; the received packet's header (in rx_frame)

        section .text

; ip_same: are two IPv4 addresses the same?
;   in:  SI = one, DI = the other (4 bytes each)
;   out: ZF set when they are; every register kept
ip_same:
        push ax
        mov ax, [si]
        cmp ax, [di]
        jne .done
        mov ax, [si + 2]
        cmp ax, [di + 2]
.done:  pop ax
        ret

; cksum_add: add bytes to a checksum's running sum.
;   in:  SI = the bytes, CX = how many, DX = the sum so far
;   out: DX = the sum with them added
cksum_add:
        push ax
        push cx
        push si
        shr cx, 1
        pushf                           ; (CF: an odd byte at the end)
        jcxz .odd
.word:  lodsw
        add dx, ax
        adc dx, 0
        loop .word
.odd:   popf
        jnc .done
        lodsb
        xor ah, ah
        add dx, ax
        adc dx, 0
.done:  pop si
        pop cx
        pop ax
        ret

; l4_cksum: the checksum of a UDP datagram or TCP segment with its pseudo header.
;   in:  SI = the datagram or segment, CX = its length, BX = one IP address, DI = the other (source and destination,
;        in either order), AL = the protocol
;   out: DX = the checksum: what to store in a header whose checksum field is 0; or 0 when the field holds the
;        right value already
l4_cksum:
        push ax
        xor dx, dx
        mov ah, al                      ; the protocol as a 16-bit field, bytes swapped
        xor al, al
        add dx, ax
        mov ax, cx                      ; the length, bytes swapped
        xchg al, ah
        add dx, ax
        adc dx, 0
        push si
        push cx
        mov cx, 4
        mov si, bx
        call cksum_add
        mov si, di
        call cksum_add
        pop cx
        pop si
        call cksum_add
        not dx
        pop ax
        ret

; ip_input: an IPv4 packet arrived (in rx_frame): check it and hand its contents to its protocol.
;   in:  nothing
;   out: nothing (registers changed)
ip_input:
        mov bx, rx_frame + ETH_HEADER
        mov [rx_ip], bx
        mov ax, [rx_len]
        sub ax, ETH_HEADER
        cmp ax, IP_HEADER
        jb .drop
        mov cl, [bx + IP_VER_IHL]
        mov ch, cl
        and ch, 0xF0
        cmp ch, 0x40                    ; version 4
        jne .drop
        and cx, 0x000F
        shl cx, 1
        shl cx, 1                       ; CX = the header's length
        cmp cx, IP_HEADER
        jb .drop
        mov dx, [bx + IP_LENGTH]
        xchg dl, dh                     ; DX = the packet's length
        cmp dx, ax
        ja .drop                        ; longer than the frame that brought it
        cmp dx, cx
        jb .drop
        push dx
        xor dx, dx
        mov si, bx
        call cksum_add
        inc dx                          ; a header with its checksum sums to FFFFh
        pop dx                          ; (POP keeps the flags)
        jnz .drop
        test word [bx + IP_FRAG], IP_FRAG_MASK
        jnz .drop                       ; a fragment: not put together (see the file's header)
        lea si, [bx + IP_DST]
        cmp word [if_ip], 0
        je .mine                        ; no address yet: DHCP's answer is taken whatever it is addressed to
        mov di, if_ip
        call ip_same
        je .mine
        call ip_is_broadcast
        jne .drop
.mine:  mov si, bx
        add si, cx                      ; SI = what the packet carries,
        sub dx, cx
        mov cx, dx                      ; CX = its length
        mov al, [bx + IP_PROTO]
        cmp al, IP_PROTO_ICMP
        jne .udp
        jmp icmp_input
.udp:   cmp al, IP_PROTO_UDP
        jne .tcp
        jmp udp_input
.tcp:   cmp al, IP_PROTO_TCP
        jne .drop
        jmp tcp_input
.drop:  ret

; ip_is_broadcast: is an address a broadcast: 255.255.255.255, or this network's (every bit outside the netmask set)?
;   in:  SI = the address (4 bytes)
;   out: ZF set when it is; every register kept
ip_is_broadcast:
        push ax
        push bx
        mov ax, [si]
        mov bx, [si + 2]
        and ax, bx
        inc ax
        jz .done                        ; all ones
        mov ax, [si]                    ; on this network,
        xor ax, [if_ip]
        and ax, [if_mask]
        jnz .done
        mov ax, bx
        xor ax, [if_ip + 2]
        and ax, [if_mask + 2]
        jnz .done
        mov ax, [si]                    ; and all ones outside the mask
        or ax, [if_mask]
        or bx, [if_mask + 2]
        and ax, bx
        inc ax
.done:  pop bx
        pop ax
        ret

; ip_output: send what a protocol built at TX_L4 as an IP packet.
;   in:  AL = the protocol, CX = the bytes at TX_L4, SI = the destination (4 bytes)
;   out: CF clear when the packet went out; CF set when not: AX = 0 when the neighbour's Ethernet address is being
;        asked for (try again), else the errno (ENETUNREACH: another network and no gateway)
ip_output:
        push bx
        push cx
        push dx
        push si
        push di
        mov di, TX_IP
        mov word [di + IP_VER_IHL], 0x0045
        add cx, IP_HEADER
        mov bx, cx
        xchg bl, bh
        mov [di + IP_LENGTH], bx
        inc word [ip_next_id]
        mov bx, [ip_next_id]
        mov [di + IP_ID], bx
        mov word [di + IP_FRAG], 0
        mov byte [di + IP_TTL_FIELD], IP_TTL
        mov [di + IP_PROTO], al
        mov word [di + IP_CKSUM], 0
        mov ax, [if_ip]
        mov [di + IP_SRC], ax
        mov ax, [if_ip + 2]
        mov [di + IP_SRC + 2], ax
        mov ax, [si]
        mov [di + IP_DST], ax
        mov bx, [si + 2]
        mov [di + IP_DST + 2], bx
        push cx
        push si
        mov si, di
        mov cx, IP_HEADER
        xor dx, dx
        call cksum_add
        not dx
        mov [di + IP_CKSUM], dx
        pop si
        pop cx
        call ip_is_broadcast            ; to everyone: the broadcast Ethernet address
        mov di, eth_broadcast
        je .send
        xor ax, [if_ip]                 ; on this network (the same bits under the mask): the destination itself
        and ax, [if_mask]
        jnz .far
        xor bx, [if_ip + 2]
        and bx, [if_mask + 2]
        jz .near
.far:   mov si, if_gateway              ; else the gateway
        mov ax, [si]
        or ax, [si + 2]
        jnz .near
        mov ax, ENETUNREACH
        stc
        jmp .done
.near:  call arp_lookup                 ; SI = the neighbour's Ethernet address
        mov ax, 0
        jc .done                        ; being asked for
        mov di, si
.send:  mov si, di
        mov di, tx_frame
        mov ax, ETH_TYPE_IP
        call eth_output
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
