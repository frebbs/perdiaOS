; kernel/syscall/net_format.inc: the network devices' language: /dev/eth0's requests, and /dev/net's messages.
;
; Job: say, in ONE place shared by the kernel (kernel/fs/eth.inc, kernel/fs/net.inc), the network stack (/bin/netd,
; user/netd/) and programs (user/libnet/), what they say to each other (docs/NETWORK.md).
;
; /dev/eth0 is the network card itself, for ONE program, the stack: read gives one received Ethernet frame (waiting
; for one), write sends one, and two ioctls give the card's address and its counters.
;
; /dev/net is the door to the stack, for every program, in the way /dev/win is the door to the window server: the
; kernel only carries REQUESTS to the server and REPLIES back. Each descriptor of /dev/net is one SOCKET. What a
; program does with it becomes a request, a net_msg_t header and its bytes, which the server reads; the program
; sleeps until the server writes the reply (the same header, the result in .arg, and the reply's bytes):
;   read(fd, buffer, n)          NET_OP_READ, .arg = n: the reply's bytes are what was received
;   write(fd, buffer, n)         NET_OP_WRITE and the bytes (at most NET_DATA_MAX a call): the reply's .arg says
;                                how many were taken
;   ioctl(fd, NET_CTL + op, p)   a control request, op one of NET_OP_SOCKET ... NET_OP_STATS: p is a block of
;                                NET_CTL_SIZE bytes, sent with the request and filled again from the reply
;   close(fd)                    NET_OP_CLOSE; nothing is waited for
; A negative .arg in a reply is -errno, which the program's call returns. A descriptor on which no request has
; been made yet reads as text instead: the STATE LINE the server posted ("up 10.0.2.15", "down"), so "cat /dev/net"
; shows it and a status bar may poll it without waiting for the server.

        section .text

%ifndef NET_FORMAT_INC
%define NET_FORMAT_INC

; ioctl's requests on /dev/eth0 (perdiaOS's own, 45xxh: 'E').
ETH_GETMAC          equ 0x4501          ; argument: 6 bytes, filled with the card's station address
ETH_GETSTATS        equ 0x4502          ; argument: an eth_stats_t, filled with the counters

ETH_ALEN            equ 6               ; an Ethernet address
ETH_HEADER          equ 14              ; destination, source, type
ETH_FRAME_MIN       equ 60              ; the shortest frame on the wire, without its CRC (shorter ones are padded)
ETH_FRAME_MAX       equ 1514            ; the longest: the header and 1500 bytes

; The card's counters, as ETH_GETSTATS gives them (Linux's names, from struct net_device_stats).
struc eth_stats_t
    .rx_packets resd 1                  ; frames taken from the card
    .tx_packets resd 1                  ; frames the card sent
    .rx_errors  resd 1                  ; frames received damaged (CRC, alignment) or with a bad header in the ring
    .tx_errors  resd 1                  ; transmissions the card gave up (collisions, no carrier)
    .rx_dropped resd 1                  ; frames lost because the card's ring was full (overruns, missed frames)
endstruc

; ioctl's requests on /dev/net (perdiaOS's own, 4Exxh: 'N').
NET_CTL             equ 0x4E00          ; + a NET_OP_ below 80h: a control request; argument: NET_CTL_SIZE bytes
NET_SERVE           equ 0x4EF0          ; the caller becomes the network server; this descriptor carries its messages
NET_WAIT            equ 0x4EF1          ; the server's rest; argument: jiffies at most (0: no limit); returns NET_HAS_*
NET_POST            equ 0x4EF2          ; the server's state line; argument: a string of at most NET_STATE_SIZE bytes
NET_HAS_REQUEST     equ 1               ; NET_WAIT's result: a request waits to be read from /dev/net,
NET_HAS_FRAME       equ 2               ;   a frame waits to be read from /dev/eth0

NET_CTL_SIZE        equ 32              ; a control request's block
NET_DATA_MAX        equ 1024            ; the most bytes one request or reply carries
NET_STATE_SIZE      equ 48              ; the state line, its zero included

; The control requests (ioctl NET_CTL + op), and the three the kernel makes of read, write and close.
NET_OP_SOCKET       equ 1               ; block: a word, SOCK_STREAM, SOCK_DGRAM or SOCK_RAW. First on a descriptor
NET_OP_CONNECT      equ 2               ; block: a net_addr_t. TCP: opens the connection; UDP, ICMP: sets the peer
NET_OP_BIND         equ 3               ; block: a net_addr_t (its port): the local port
NET_OP_LISTEN       equ 4               ; TCP: wait for a connection to the bound port
NET_OP_ACCEPT       equ 5               ; TCP: sleeps until one came; the reply's block: the peer, a net_addr_t
NET_OP_PEER         equ 6               ; the reply's block: who the last datagram read came from, or the peer
NET_OP_TIMEOUT      equ 7               ; block: a word, the jiffies a read waits at most (0: for ever); then EAGAIN
NET_OP_SHUTDOWN     equ 8               ; TCP: no more to send (a FIN); reading goes on
NET_OP_INFO         equ 9               ; the reply's block: the interface, a net_info_t
NET_OP_STATS        equ 10              ; the reply's block: the card's counters, an eth_stats_t
NET_OP_READ         equ 0x80
NET_OP_WRITE        equ 0x81
NET_OP_CLOSE        equ 0x82

SOCK_STREAM         equ 1               ; TCP (Linux's numbers)
SOCK_DGRAM          equ 2               ; UDP
SOCK_RAW            equ 3               ; ICMP echo: what is written and read is an ICMP message (/bin/ping)

; A request on its way to the server, or a reply on its way back: this header, then .len bytes.
struc net_msg_t
    .id         resw 1                  ; the socket: the number the kernel gave the descriptor
    .op         resb 1                  ; NET_OP_*
    .seq        resb 1                  ; the request's number on that socket: a reply must carry it back
    .arg        resw 1                  ; request: read's count; reply: the result (0 or more, or -errno)
    .len        resw 1                  ; the bytes that follow (at most NET_DATA_MAX)
endstruc

; An address: an IPv4 address (its four bytes in the order they are written) and a port (as a number).
struc net_addr_t
    .ip         resb 4
    .port       resw 1
    .ttl        resb 1                  ; NET_OP_PEER: the time-to-live the last datagram arrived with
    .pad        resb 1
endstruc

; The interface, as NET_OP_INFO gives it.
NET_IF_UP           equ 1               ; net_info_t.flags: it has an address,
NET_IF_DHCP         equ 2               ;   and it was (or is being) asked of a DHCP server
struc net_info_t
    .ip         resb 4
    .mask       resb 4
    .gateway    resb 4
    .dns        resb 4
    .mac        resb ETH_ALEN
    .flags      resw 1
    .lease      resd 1                  ; DHCP: the seconds the address was lent for
endstruc

%endif
