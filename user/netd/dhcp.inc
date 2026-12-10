; user/netd/dhcp.inc: the DHCP client (RFC 2131): getting the interface's address from the network.
;
; Job: a machine with no address broadcasts a question and a DHCP server lends it one, with the netmask, the gateway
; and the name server. Four messages, each a UDP datagram from port 68 to port 67 (the answers come back to 68):
;   DISCOVER (broadcast)  "is there a server?"                OFFER  "you could have 10.0.2.15"
;   REQUEST  (broadcast)  "I take 10.0.2.15 from server S"    ACK    "it is yours for N seconds"  (NAK: "no")
; A message is BOOTP's fixed part (236 bytes) and options:
;   0 op (1 request, 2 reply)   1 hardware type (1)   2 address length (6)   4-7 a number of the client's choice (xid)
;   10-11 flags (8000h: answer by broadcast)   12-15 the client's address when it has one
;   16-19 "your address": what the server offers   28-33 the client's Ethernet address
;   236-239 the "magic cookie" 63 82 53 63, then the options, each a code, a length and its bytes, ended by 255:
;   53 the message's type, 1 the netmask, 3 the routers, 6 the name servers, 51 the lease's seconds, 54 the server,
;   50 the address asked for, 55 the list of options wanted.
; The states: SELECTING (DISCOVER sent, waiting for an OFFER), REQUESTING (REQUEST sent, waiting for the ACK), BOUND
; (the address is in use), RENEWING (half the lease has passed: a REQUEST for the same address). An unanswered
; message is sent again after 2, 4 and then every 8 seconds, for as long as it takes.
; Limits: the first OFFER is taken; a renewal is broadcast like the first request (no unicast, no separate
; rebinding state); when a lease runs out without an ACK the address is kept, and the renewal goes on being tried.
; QEMU's user-mode network gives 10.0.2.15, netmask 255.255.255.0, gateway 10.0.2.2, name server 10.0.2.3.

DHCP_OFF            equ 0               ; dhcp_state
DHCP_SELECTING      equ 1
DHCP_REQUESTING     equ 2
DHCP_BOUND          equ 3
DHCP_RENEWING       equ 4
DHCP_DISCOVER       equ 1               ; option 53's values
DHCP_OFFER          equ 2
DHCP_REQUEST        equ 3
DHCP_ACK            equ 5
DHCP_NAK            equ 6
DHCP_FIXED          equ 240             ; BOOTP's part and the cookie
DHCP_SIZE           equ 300             ; what is sent: the shortest BOOTP message
DHCP_FIRST_WAIT     equ 200             ; jiffies before the first repeat; doubled up to
DHCP_LAST_WAIT      equ 800
DHCP_REQUEST_TRIES  equ 4               ; REQUESTs without an answer before starting again with DISCOVER
DHCP_OP             equ 0               ; the fields
DHCP_XID            equ 4
DHCP_FLAGS          equ 10
DHCP_CIADDR         equ 12
DHCP_YIADDR         equ 16
DHCP_CHADDR         equ 28
DHCP_COOKIE         equ 236
DHCP_OPT_MASK       equ 1
DHCP_OPT_ROUTER     equ 3
DHCP_OPT_DNS        equ 6
DHCP_OPT_ASK        equ 50
DHCP_OPT_LEASE      equ 51
DHCP_OPT_TYPE       equ 53
DHCP_OPT_SERVER     equ 54
DHCP_OPT_LIST       equ 55
DHCP_OPT_END        equ 255

        section .rodata
dhcp_cookie         db 0x63, 0x82, 0x53, 0x63
dhcp_wanted         db DHCP_OPT_LIST, 3, DHCP_OPT_MASK, DHCP_OPT_ROUTER, DHCP_OPT_DNS
; Where each option the client keeps goes: (code, where its first four bytes are stored).
dhcp_options:
        db DHCP_OPT_MASK
        dw dhcp_got_mask
        db DHCP_OPT_ROUTER
        dw dhcp_got_router
        db DHCP_OPT_DNS
        dw dhcp_got_dns
        db DHCP_OPT_LEASE
        dw dhcp_got_lease
        db DHCP_OPT_SERVER
        dw dhcp_got_server
        db 0

        section .bss
dhcp_state          resb 1
dhcp_tries          resb 1
dhcp_type           resb 1              ; the type of the message being read
dhcp_wait           resw 1              ; jiffies until the message is sent again
dhcp_timer          resw 1              ; the jiffy (low word) it is sent again at
dhcp_xid            resd 1
dhcp_renew          resd 1              ; BOUND: the seconds until the renewal
dhcp_offer          resb 4              ; the address offered
dhcp_server         resb 4              ; the server it came from (its option 54)
dhcp_got_mask       resb 4              ; the options of the message being read
dhcp_got_router     resb 4
dhcp_got_dns        resb 4
dhcp_got_lease      resb 4
dhcp_got_server     resb 4

        section .text

; dhcp_start: begin asking for an address: a DISCOVER now.
;   in:  nothing
;   out: nothing (registers changed)
dhcp_start:
        mov ax, [now]
        mov [dhcp_xid], ax              ; the number that ties the answers to this client: the clock and its card
        mov ax, [if_mac + 4]
        mov [dhcp_xid + 2], ax
        or word [if_flags], NET_IF_DHCP
        ; (falls into dhcp_restart)

; dhcp_restart: go back to looking for a server: a DISCOVER now.
;   in:  nothing
;   out: nothing (registers changed)
dhcp_restart:
        mov byte [dhcp_state], DHCP_SELECTING
        mov byte [dhcp_tries], 0
        mov word [dhcp_wait], DHCP_FIRST_WAIT
        ; (falls into dhcp_send)

; dhcp_send: send the message the state calls for (DISCOVER while SELECTING, else REQUEST), and set the time of its
; repeat.
;   in:  nothing
;   out: nothing (registers changed)
dhcp_send:
        mov di, TX_UDP_DATA
        mov cx, DHCP_SIZE
        xor al, al
        rep stosb
        mov di, TX_UDP_DATA
        mov word [di + DHCP_OP], 0x0101 ; a request, on Ethernet,
        mov byte [di + 2], ETH_ALEN
        mov ax, [dhcp_xid]
        mov [di + DHCP_XID], ax
        mov ax, [dhcp_xid + 2]
        mov [di + DHCP_XID + 2], ax
        mov byte [di + DHCP_FLAGS], 0x80        ; answered by broadcast: this machine has no address to answer to
        mov si, if_mac
        lea di, [di + DHCP_CHADDR]
        movsw
        movsw
        movsw
        mov di, TX_UDP_DATA + DHCP_COOKIE
        mov si, dhcp_cookie
        movsw
        movsw
        mov ax, DHCP_OPT_TYPE | (1 << 8)
        stosw
        mov al, DHCP_DISCOVER
        cmp byte [dhcp_state], DHCP_SELECTING
        je .type
        mov al, DHCP_REQUEST
.type:  stosb
        cmp byte [dhcp_state], DHCP_REQUESTING
        jne .renew
        mov ax, DHCP_OPT_ASK | (4 << 8) ; "I take this address,
        stosw
        mov si, dhcp_offer
        movsw
        movsw
        mov ax, DHCP_OPT_SERVER | (4 << 8)      ; from this server"
        stosw
        mov si, dhcp_server
        movsw
        movsw
.renew: cmp byte [dhcp_state], DHCP_RENEWING
        jne .list
        mov si, if_ip                   ; a renewal names the address as the client's own
        push di
        mov di, TX_UDP_DATA + DHCP_CIADDR
        movsw
        movsw
        pop di
.list:  mov si, dhcp_wanted
        mov cx, 5
        rep movsb
        mov al, DHCP_OPT_END
        stosb
        mov cx, DHCP_SIZE
        mov dx, PORT_DHCP_CLIENT
        mov ax, PORT_DHCP_SERVER
        mov si, ip_broadcast
        call udp_output
        mov ax, [now]
        add ax, [dhcp_wait]
        mov [dhcp_timer], ax
        ret

; dhcp_input: a datagram for port 68 arrived: an OFFER while SELECTING is taken (a REQUEST goes out); an ACK while
; REQUESTING or RENEWING gives the interface its address; a NAK starts again.
;   in:  SI = the message, CX = its length
;   out: nothing (registers changed)
dhcp_input:
        cmp byte [dhcp_state], DHCP_OFF
        je .done
        cmp cx, DHCP_FIXED
        jb .done
        cmp byte [si + DHCP_OP], 2
        jne .done
        mov ax, [si + DHCP_XID]
        cmp ax, [dhcp_xid]
        jne .done
        mov ax, [si + DHCP_XID + 2]
        cmp ax, [dhcp_xid + 2]
        jne .done
        mov bx, si                      ; BX = the message
        mov byte [dhcp_type], 0
        add si, DHCP_FIXED
        sub cx, DHCP_FIXED
.option:
        jcxz .read                      ; CX = the bytes of options left
        lodsb
        dec cx
        test al, al
        jz .option                      ; a pad byte
        cmp al, DHCP_OPT_END
        je .read
        jcxz .read
        mov dl, al                      ; DL = the option's code
        lodsb
        dec cx
        xor ah, ah                      ; AX = its length
        cmp ax, cx
        ja .read
        sub cx, ax
        cmp dl, DHCP_OPT_TYPE
        jne .keep
        mov dh, [si]
        mov [dhcp_type], dh
.keep:  mov di, dhcp_options
.find:  cmp byte [di], 0
        je .next
        cmp dl, [di]
        je .store
        add di, 3
        jmp .find
.store: cmp al, 4
        jb .next
        mov di, [di + 1]
        push si
        movsw
        movsw
        pop si
.next:  add si, ax
        jmp .option
.read:  mov al, [dhcp_type]
        mov ah, [dhcp_state]
        cmp ax, DHCP_OFFER | (DHCP_SELECTING << 8)
        je .offer
        cmp al, DHCP_NAK
        je .nak
        cmp al, DHCP_ACK
        jne .done
        cmp ah, DHCP_REQUESTING
        je .ack
        cmp ah, DHCP_RENEWING
        je .ack
.done:  ret
.nak:   cmp ah, DHCP_REQUESTING
        jb .done
        xor ax, ax                      ; refused: no address, and ask again from the start
        mov [if_ip], ax
        mov [if_ip + 2], ax
        and word [if_flags], ~NET_IF_UP
        call post_state
        jmp dhcp_restart
.offer: lea si, [bx + DHCP_YIADDR]
        mov di, dhcp_offer
        movsw
        movsw
        mov si, dhcp_got_server
        mov di, dhcp_server
        movsw
        movsw
        mov byte [dhcp_state], DHCP_REQUESTING
        mov byte [dhcp_tries], 0
        mov word [dhcp_wait], DHCP_FIRST_WAIT
        jmp dhcp_send
.ack:   lea si, [bx + DHCP_YIADDR]
        mov di, if_ip
        movsw
        movsw
        mov si, dhcp_got_mask
        mov di, if_mask
        mov cx, 6
        rep movsw                       ; the mask, the router and the name server, as they follow one another
        mov ax, [dhcp_got_lease + 2]    ; the lease's seconds, high byte first
        xchg al, ah
        mov dx, [dhcp_got_lease]
        xchg dl, dh
        mov [if_lease], ax
        mov [if_lease + 2], dx
        shr dx, 1                       ; the renewal: at half of it
        rcr ax, 1
        mov [dhcp_renew], ax
        mov [dhcp_renew + 2], dx
        mov byte [dhcp_state], DHCP_BOUND
        or word [if_flags], NET_IF_UP
        jmp post_state

; dhcp_tick: send again a message that got no answer in time.
;   in:  nothing
;   out: nothing (registers changed)
dhcp_tick:
        mov al, [dhcp_state]
        cmp al, DHCP_OFF
        je .done
        cmp al, DHCP_BOUND
        je .done
        mov ax, [dhcp_timer]
        sub ax, [now]
        jle .late
        jmp wake_within                 ; (AX = the jiffies until then)
.late:  mov ax, [dhcp_wait]             ; wait twice as long next time
        cmp ax, DHCP_LAST_WAIT
        jae .send
        shl word [dhcp_wait], 1
.send:  inc byte [dhcp_tries]
        cmp byte [dhcp_state], DHCP_REQUESTING
        jne .again
        cmp byte [dhcp_tries], DHCP_REQUEST_TRIES
        jb .again
        jmp dhcp_restart                ; the server that offered has gone quiet: look for one again
.again: call dhcp_send
        mov ax, [dhcp_wait]
        jmp wake_within
.done:  ret

; dhcp_second: once a second while BOUND: count the lease down to its renewal, then ask for the address again.
;   in:  nothing
;   out: nothing (registers changed)
dhcp_second:
        cmp byte [dhcp_state], DHCP_BOUND
        jne .done
        sub word [dhcp_renew], 1
        sbb word [dhcp_renew + 2], 0
        mov ax, [dhcp_renew]
        or ax, [dhcp_renew + 2]
        jnz .done
        mov byte [dhcp_state], DHCP_RENEWING
        mov byte [dhcp_tries], 0
        mov word [dhcp_wait], DHCP_FIRST_WAIT
        jmp dhcp_send
.done:  ret
