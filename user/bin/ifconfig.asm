; user/bin/ifconfig.asm: /bin/ifconfig: show the network interface.
;
; Job: print what the network stack (/bin/netd) knows of the interface, in the manner of UNIX's ifconfig:
;   eth0: flags=<UP,DHCP>
;         inet 10.0.2.15  netmask 255.255.255.0  gateway 10.0.2.2  dns 10.0.2.3
;         ether 52:54:00:12:34:56
;         RX packets 12  errors 0  dropped 0
;         TX packets 9  errors 0
; The addresses are the stack's (the NET_OP_INFO request on /dev/net), the counters the card's, which the stack
; asks of the kernel (NET_OP_STATS; docs/NETWORK.md). Without a stack it says "ifconfig: /dev/net: Network is down"
; and fails. It only shows: the address is set by DHCP or in /etc/net.conf, read when the stack starts.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, write, ioctl, puts, putchar, put_newline, put_udec32, complain, str_parse_uint
%include "user/libnet/net.inc"
%include "user/libnet/inet.inc"

EXIT_FAILURE        equ 1

        section .rodata
if_name             db "ifconfig", 0
if_head             db "eth0: flags=<", 0
if_up               db "UP", 0
if_down             db "DOWN", 0
if_dhcp             db ",DHCP", 0
if_tail             db ">", 13, 10, 0
if_inet             db "      inet ", 0
if_netmask          db "  netmask ", 0
if_gateway          db "  gateway ", 0
if_dns              db "  dns ", 0
if_ether            db "      ether ", 0
if_rx               db "      RX packets ", 0
if_tx               db "      TX packets ", 0
if_errors           db "  errors ", 0
if_dropped          db "  dropped ", 0
if_hex              db "0123456789abcdef"

        section .bss
if_info             resb net_info_t_size
if_stats            resb eth_stats_t_size

        section .text

; main: ifconfig.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status
main:
        mov bx, net_device
        mov cx, O_RDWR
        call open
        jc .failed
        mov bx, ax
        mov di, if_info
        call netinfo
        jc .failed
        mov di, if_stats
        call netstats
        jc .failed
        call close
        mov si, if_head
        call puts
        mov si, if_up
        test word [if_info + net_info_t.flags], NET_IF_UP
        jnz .state
        mov si, if_down
.state: call puts
        test word [if_info + net_info_t.flags], NET_IF_DHCP
        jz .tail
        mov si, if_dhcp
        call puts
.tail:  mov si, if_tail
        call puts
        test word [if_info + net_info_t.flags], NET_IF_UP
        jz .ether
        mov si, if_inet
        mov bx, if_info + net_info_t.ip
        call if_put_address
        mov si, if_netmask
        mov bx, if_info + net_info_t.mask
        call if_put_address
        mov si, if_gateway
        mov bx, if_info + net_info_t.gateway
        call if_put_address
        mov si, if_dns
        mov bx, if_info + net_info_t.dns
        call if_put_address
        call put_newline
.ether: mov si, if_ether
        call puts
        mov si, if_info + net_info_t.mac
        mov cx, ETH_ALEN
.byte:  lodsb
        call if_put_hex
        dec cx
        jz .counts
        mov al, ':'
        call putchar
        jmp .byte
.counts:
        call put_newline
        mov si, if_rx
        mov bx, if_stats + eth_stats_t.rx_packets
        call if_put_count
        mov si, if_errors
        mov bx, if_stats + eth_stats_t.rx_errors
        call if_put_count
        mov si, if_dropped
        mov bx, if_stats + eth_stats_t.rx_dropped
        call if_put_count
        call put_newline
        mov si, if_tx
        mov bx, if_stats + eth_stats_t.tx_packets
        call if_put_count
        mov si, if_errors
        mov bx, if_stats + eth_stats_t.tx_errors
        call if_put_count
        call put_newline
        xor ax, ax
        ret
.failed:
        mov di, if_name
        mov si, net_device
        call complain
        mov ax, EXIT_FAILURE
        ret

; if_put_address: print a label and an IPv4 address.
;   in:  SI = the label, BX = the address (4 bytes)
;   out: nothing; SI changed
if_put_address:
        call puts
        mov si, bx
        jmp put_inet

; if_put_count: print a label and a 32-bit count.
;   in:  SI = the label, BX = the count
;   out: nothing; AX, CX, DX changed
if_put_count:
        call puts
        mov ax, [bx]
        mov dx, [bx + 2]
        xor cx, cx
        jmp put_udec32

; if_put_hex: print a byte as two hexadecimal digits.
;   in:  AL = the byte
;   out: nothing; AX, BX changed
if_put_hex:
        push ax
        shr al, 1
        shr al, 1
        shr al, 1
        shr al, 1
        call .digit
        pop ax
        and al, 0x0F
.digit: mov bx, if_hex
        xlatb
        jmp putchar

%include "user/libc/libc_shared.inc"
