; user/netd/arp.inc: ARP, the Address Resolution Protocol (RFC 826): from an IPv4 address to an Ethernet address.
;
; Job: a frame can only be sent to an Ethernet address, and IP knows its neighbours by their IP addresses. ARP asks
; the whole cable (a broadcast frame) "who has 10.0.2.2? tell 10.0.2.15", and the owner answers with its Ethernet
; address. The answers are kept in a small CACHE (ARP_MAX entries). An ARP message, after the Ethernet header:
;   0-1 hardware type (1: Ethernet)   2-3 protocol type (0800h: IPv4)   4 hardware size (6)   5 protocol size (4)
;   6-7 operation (1: request, 2: reply)
;   8-13 the sender's Ethernet address   14-17 the sender's IP address
;   18-23 the target's Ethernet address (zeros in a request)   24-27 the target's IP address
; arp_lookup answers from the cache; for an address not in it, it makes a PENDING entry and sends the request, and
; the caller's packet is not sent: whoever sent it tries again (TCP's retransmission; a datagram held by its socket,
; user/netd/sock.inc). arp_tick repeats a request every second, ARP_TRIES times, then forgets the entry. A request
; for this machine's address is answered, and its sender remembered (it is about to send something here).
; Limits: entries do not age (a neighbour that changes its card is learnt again only from its next ARP message);
; when the cache is full the entries are overwritten in turn.

ARP_MAX             equ 8
ARP_TRIES           equ 3               ; requests before giving up
ARP_RETRY           equ 100             ; jiffies between them
ARP_FREE            equ 0               ; arp_t.state
ARP_PENDING         equ 1               ; asked, not answered yet
ARP_VALID           equ 2
ARP_SIZE            equ 28              ; an ARP message
ARP_OP_REQUEST      equ 0x0100          ; operation 1, as MOV reads it
ARP_OP_REPLY        equ 0x0200
ARP_HTYPE           equ 0               ; the message's fields
ARP_OPER            equ 6
ARP_SHA             equ 8
ARP_SPA             equ 14
ARP_THA             equ 18
ARP_TPA             equ 24

struc arp_t
    .state      resb 1
    .tries      resb 1
    .ip         resb 4
    .mac        resb ETH_ALEN
    .when       resw 1                  ; the jiffy (low word) of the last request
endstruc

        section .rodata
arp_start           db 0, 1, 8, 0, 6, 4 ; Ethernet, IPv4, address sizes 6 and 4

        section .bss
arp_table           resb ARP_MAX * arp_t_size
arp_table_end:
arp_victim          resw 1              ; the entry to overwrite next when none is free
arp_event           resb 1              ; 1 when an address was learnt: packets that waited for it may go now
arp_frame           resb ETH_HEADER + ARP_SIZE

        section .text

; arp_find: the cache's entry for an IP address.
;   in:  SI = the address (4 bytes)
;   out: CF clear and BX = the entry; or CF set when the cache has none
arp_find:
        push ax
        mov bx, arp_table
.next:  cmp byte [bx + arp_t.state], ARP_FREE
        je .skip
        mov ax, [si]
        cmp ax, [bx + arp_t.ip]
        jne .skip
        mov ax, [si + 2]
        cmp ax, [bx + arp_t.ip + 2]
        je .found                       ; (CF clear)
.skip:  add bx, arp_t_size
        cmp bx, arp_table_end
        jb .next
        stc
.found: pop ax
        ret

; arp_new: an entry for an IP address not in the cache: a free one, or the next in turn.
;   in:  SI = the address (4 bytes)
;   out: BX = the entry, its address set, its state ARP_FREE still
arp_new:
        push ax
        mov bx, arp_table
.next:  cmp byte [bx + arp_t.state], ARP_FREE
        je .take
        add bx, arp_t_size
        cmp bx, arp_table_end
        jb .next
        mov bx, [arp_victim]            ; full: overwrite the entries in turn
        add bx, arp_t_size
        cmp bx, arp_table_end
        jb .turn
        mov bx, arp_table
.turn:  mov [arp_victim], bx
.take:  mov ax, [si]
        mov [bx + arp_t.ip], ax
        mov ax, [si + 2]
        mov [bx + arp_t.ip + 2], ax
        pop ax
        ret

; arp_lookup: the Ethernet address of a neighbour. When it is not known a request is sent (once: arp_tick repeats
; it) and the caller must try again later.
;   in:  SI = the neighbour's IP address (4 bytes)
;   out: CF clear and SI = its Ethernet address (6 bytes); or CF set when it is not known yet
arp_lookup:
        push bx
        call arp_find
        jc .ask
        cmp byte [bx + arp_t.state], ARP_VALID
        jne .wait
        lea si, [bx + arp_t.mac]
        pop bx
        clc
        ret
.ask:   call arp_new
        mov byte [bx + arp_t.state], ARP_PENDING
        mov byte [bx + arp_t.tries], 1
        call arp_request
.wait:  pop bx
        stc
        ret

; arp_request: broadcast "who has this address?".
;   in:  BX = the cache's entry (its address is asked for)
;   out: nothing
arp_request:
        push ax
        push cx
        push si
        push di
        mov ax, [now]
        mov [bx + arp_t.when], ax
        mov di, arp_frame + ETH_HEADER + ARP_THA
        xor ax, ax
        stosw                           ; the target's Ethernet address: not known
        stosw
        stosw
        lea si, [bx + arp_t.ip]
        movsw
        movsw
        mov ax, ARP_OP_REQUEST
        mov si, eth_broadcast
        call arp_send
        pop di
        pop si
        pop cx
        pop ax
        ret

; arp_send: send the ARP message in arp_frame, whose target fields the caller has filled: the start and the sender's
; fields (this machine) are written here.
;   in:  AX = the operation (ARP_OP_*), SI = the Ethernet address the frame goes to
;   out: nothing; AX, CX, DI changed
arp_send:
        push si
        mov [arp_frame + ETH_HEADER + ARP_OPER], ax
        mov si, arp_start
        mov di, arp_frame + ETH_HEADER + ARP_HTYPE
        mov cx, 6
        rep movsb
        mov si, if_mac
        mov di, arp_frame + ETH_HEADER + ARP_SHA
        movsw
        movsw
        movsw
        mov si, if_ip
        movsw
        movsw
        pop si
        mov di, arp_frame
        mov ax, ETH_TYPE_ARP
        mov cx, ARP_SIZE
        jmp eth_output

; arp_input: an ARP message arrived (in rx_frame): learn the sender's address when the cache waits for it or the
; message is for this machine, and answer a request for this machine's address.
;   in:  nothing
;   out: nothing (registers changed)
arp_input:
        cmp word [rx_len], ETH_HEADER + ARP_SIZE
        jb .done
        mov si, rx_frame + ETH_HEADER
        mov di, arp_start
        mov cx, 6
        repe cmpsb                      ; Ethernet and IPv4 only
        jne .done
        mov si, rx_frame + ETH_HEADER + ARP_TPA
        mov di, if_ip
        call ip_same                    ; ZF: the message is for this machine
        pushf
        mov si, rx_frame + ETH_HEADER + ARP_SPA
        call arp_find
        jnc .learn
        popf
        pushf
        jne .skip                       ; a stranger talking to someone else: not kept
        cmp word [if_ip], 0
        je .skip                        ; (no address yet: nothing is for this machine)
        call arp_new
.learn: mov si, rx_frame + ETH_HEADER + ARP_SHA
        lea di, [bx + arp_t.mac]
        movsw
        movsw
        movsw
        mov byte [bx + arp_t.state], ARP_VALID
        mov byte [arp_event], 1
.skip:  popf
        jne .done
        cmp word [if_ip], 0
        je .done
        cmp word [rx_frame + ETH_HEADER + ARP_OPER], ARP_OP_REQUEST
        jne .done
        mov si, rx_frame + ETH_HEADER + ARP_SHA     ; the reply's target: the asker (its two addresses)
        mov di, arp_frame + ETH_HEADER + ARP_THA
        mov cx, ETH_ALEN + 4
        rep movsb
        mov ax, ARP_OP_REPLY
        mov si, rx_frame + ETH_HEADER + ARP_SHA
        call arp_send
.done:  ret

; arp_tick: repeat the requests not answered for ARP_RETRY jiffies; forget an address asked ARP_TRIES times.
;   in:  nothing
;   out: nothing (registers changed)
arp_tick:
        mov bx, arp_table
.next:  cmp byte [bx + arp_t.state], ARP_PENDING
        jne .skip
        mov ax, [now]
        sub ax, [bx + arp_t.when]
        cmp ax, ARP_RETRY
        jb .soon
        cmp byte [bx + arp_t.tries], ARP_TRIES
        jb .again
        mov byte [bx + arp_t.state], ARP_FREE
        jmp .skip
.again: inc byte [bx + arp_t.tries]
        call arp_request
        xor ax, ax
.soon:  neg ax                          ; the jiffies until its next request
        add ax, ARP_RETRY
        call wake_within
.skip:  add bx, arp_t_size
        cmp bx, arp_table_end
        jb .next
        ret
