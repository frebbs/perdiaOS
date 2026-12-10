; user/netd/eth.inc: the network stack's lowest layer: Ethernet frames, in and out through /dev/eth0.
;
; Job: read one frame from the card (kernel/fs/eth.inc) and hand what it carries to ARP or IP by its type; and send a
; frame: put the 14-byte Ethernet header (destination address, source address, type) before what a higher layer has
; built, and write it to the card. A frame on the wire is
;   bytes 0-5   the destination's address (FF:FF:FF:FF:FF:FF: everyone on the cable, a BROADCAST)
;   bytes 6-11  the sender's address
;   bytes 12-13 the type of what follows, high byte first: 0800h an IPv4 packet, 0806h an ARP message
;   bytes 14-   the packet (46 to 1500 bytes; the card pads short frames and adds the CRC)
; Numbers in network headers are BIG-ENDIAN (high byte first); the x86 stores words low byte first, so a 16-bit
; field read with MOV comes out with its bytes swapped: the constants below are written swapped (ETH_TYPE_IP is
; 0008h for 0800h), and XCHG AL, AH turns a field into a number.

FRAME_SIZE          equ 1536            ; room for the longest frame (1514, and a real card's CRC)
ETH_TYPE_IP         equ 0x0008          ; 0800h as MOV reads it
ETH_TYPE_ARP        equ 0x0608          ; 0806h
ETH_DST             equ 0               ; the header's fields
ETH_SRC             equ 6
ETH_TYPE            equ 12

        section .rodata
eth_broadcast       times ETH_ALEN db 0xFF

        section .bss
eth_fd              resw 1              ; /dev/eth0
rx_len              resw 1              ; the bytes of the frame in rx_frame
rx_frame            resb FRAME_SIZE     ; the frame being looked at
tx_frame            resb FRAME_SIZE     ; the frame being built: IP's packets (ARP has its own, arp_frame)

        section .text

; eth_input: read the frame that waits in the card and pass its contents up.
;   in:  nothing (a frame waits: the read does not sleep)
;   out: nothing (registers changed)
eth_input:
        mov bx, [eth_fd]
        mov cx, rx_frame
        mov dx, FRAME_SIZE
        call read
        jc .done
        cmp ax, ETH_HEADER
        jb .done
        mov [rx_len], ax
        mov ax, [rx_frame + ETH_TYPE]
        cmp ax, ETH_TYPE_ARP
        jne .ip
        jmp arp_input
.ip:    cmp ax, ETH_TYPE_IP
        jne .done
        jmp ip_input
.done:  ret

; eth_output: send a frame: its Ethernet header is written here, before the packet the caller built.
;   in:  DI = the frame's buffer (the packet from byte 14 on), SI = the destination's address (6 bytes),
;        AX = the type (ETH_TYPE_*), CX = the packet's bytes
;   out: nothing; every register kept
eth_output:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov dx, di                      ; DX = the frame
        movsw                           ; the destination
        movsw
        movsw
        mov si, if_mac                  ; the source: this card
        movsw
        movsw
        movsw
        stosw                           ; the type
        add cx, ETH_HEADER
        xchg cx, dx                     ; write(eth_fd, frame, length)
        mov bx, [eth_fd]
        call write
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
