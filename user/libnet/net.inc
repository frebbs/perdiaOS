; user/libnet/net.inc: the network library: sockets, as a program uses them.
;
; Job: BSD's socket calls over /dev/net (kernel/fs/net.inc; the requests are in kernel/syscall/net_format.inc, the
; stack that answers them is /bin/netd: docs/NETWORK.md). A socket is a file descriptor: once it is connected, read
; and write receive and send on it and close ends it, as on UNIX; the routines here are the calls that are not read
; or write. Each makes one control request (an ioctl with a block of NET_CTL_SIZE bytes, net_block) and returns as
; the C library's wrappers do: AX = the result, or -errno with CF set.
;   socket   a new socket: SOCK_STREAM (TCP), SOCK_DGRAM (UDP) or SOCK_RAW (ICMP echo messages, for ping)
;   connect  TCP: open a connection (sleeps until it is open or has failed); UDP, ICMP: set the peer written to
;   bind, listen, accept   TCP: wait for one connection on a port; the SAME descriptor is then the connection
;            (there is no second socket and no backlog: a small listener, not a server for many)
;   shutdown           TCP: send the end of the stream (FIN); reading goes on
;   getpeername        the peer, or who the last datagram read came from (and its time-to-live)
;   setrcvtimeo        how long a read waits before giving -EAGAIN (SO_RCVTIMEO)
;   netinfo, netstats  the interface's addresses and the card's counters (any /dev/net descriptor will do)
;   send_all           write until every byte is taken (a write takes at most NET_DATA_MAX)
; A STATIC library: a program includes this file (and user/libnet/inet.inc, user/libnet/dns.inc as it needs them)
; before user/libc/libc_shared.inc; it is not a shared library in /lib (written when the library table had four
; entries; it has eight since 2026-12-10).

%include "kernel/syscall/net_format.inc"

        section .rodata
net_device          db "/dev/net", 0

        section .bss
net_block           resb NET_CTL_SIZE   ; a control request's block: what is sent, then what came back

        section .text

; net_ctl: make a control request on a socket, with net_block.
;   in:  BX = the descriptor, AL = the request (NET_OP_*)
;   out: AX = the result, or -errno with CF set
net_ctl:
        push cx
        push dx
        mov ch, NET_CTL >> 8
        mov cl, al
        mov dx, net_block
        call ioctl
        pop dx
        pop cx
        ret

; socket: socket(type): a new socket.
;   in:  AX = SOCK_STREAM, SOCK_DGRAM or SOCK_RAW
;   out: AX = its descriptor, or -errno with CF set (-ENETDOWN: no network stack runs)
socket:
        push bx
        push cx
        push dx
        mov dx, ax
        mov bx, net_device
        mov cx, O_RDWR
        call open
        jc .done
        mov bx, ax
        mov [net_block], dx
        mov al, NET_OP_SOCKET
        call net_ctl
        jnc .ok
        push ax
        call close
        pop ax
        stc
        jmp .done
.ok:    mov ax, bx
.done:  pop dx
        pop cx
        pop bx
        ret

; connect: connect(fd, address, port).
;   in:  BX = the socket, SI = the peer's IPv4 address (4 bytes), DX = its port
;   out: AX = 0, or -errno with CF set (-ECONNREFUSED, -ETIMEDOUT, -ENETUNREACH, -ENETDOWN ...)
connect:
        mov ax, [si]
        mov [net_block + net_addr_t.ip], ax
        mov ax, [si + 2]
        mov [net_block + net_addr_t.ip + 2], ax
        mov [net_block + net_addr_t.port], dx
        mov al, NET_OP_CONNECT
        jmp net_ctl

; bind: bind(fd, port): the socket's local port.
;   in:  BX = the socket, DX = the port
;   out: AX = 0, or -errno with CF set (-EADDRINUSE)
bind:
        mov [net_block + net_addr_t.port], dx
        mov al, NET_OP_BIND
        jmp net_ctl

; listen: listen(fd): TCP: wait for a connection to the bound port.
;   in:  BX = the socket
;   out: AX = 0, or -errno with CF set
listen:
        mov al, NET_OP_LISTEN
        jmp net_ctl

; accept: accept(fd): sleep until a peer has connected to the listening socket, which is then the connection.
;   in:  BX = the socket
;   out: AX = 0 and net_block = the peer (a net_addr_t); or -errno with CF set
accept:
        mov al, NET_OP_ACCEPT
        jmp net_ctl

; shutdown: shutdown(fd, SHUT_WR): nothing more will be written.
;   in:  BX = the socket
;   out: AX = 0, or -errno with CF set
shutdown:
        mov al, NET_OP_SHUTDOWN
        jmp net_ctl

; setrcvtimeo: setsockopt(fd, SO_RCVTIMEO): the longest a read waits.
;   in:  BX = the socket, DX = jiffies (HZ a second; 0: for ever)
;   out: AX = 0, or -errno with CF set
setrcvtimeo:
        mov [net_block], dx
        mov al, NET_OP_TIMEOUT
        jmp net_ctl

; getpeername: the socket's peer; for UDP and ICMP, who the last datagram read came from.
;   in:  BX = the socket, DI = a net_addr_t to fill
;   out: AX = 0, or -errno with CF set
getpeername:
        push cx
        mov al, NET_OP_PEER
        mov cx, net_addr_t_size
        call net_ctl_copy
        pop cx
        ret

; netinfo: the interface's addresses.
;   in:  BX = a descriptor of /dev/net, DI = a net_info_t to fill
;   out: AX = 0, or -errno with CF set
netinfo:
        push cx
        mov al, NET_OP_INFO
        mov cx, net_info_t_size
        call net_ctl_copy
        pop cx
        ret

; netstats: the card's counters.
;   in:  BX = a descriptor of /dev/net, DI = an eth_stats_t to fill
;   out: AX = 0, or -errno with CF set
netstats:
        push cx
        mov al, NET_OP_STATS
        mov cx, eth_stats_t_size
        call net_ctl_copy
        pop cx
        ret

; net_ctl_copy: make a control request and copy the start of its answer.
;   in:  BX = the descriptor, AL = the request, DI = where the answer goes, CX = how many bytes of it
;   out: AX = the result, or -errno with CF set (nothing copied)
net_ctl_copy:
        call net_ctl
        jc .done
        push si
        push di
        mov si, net_block
        rep movsb
        pop di
        pop si
        clc
.done:  ret

; send_all: write every byte to a socket, in as many writes as it takes.
;   in:  BX = the socket, SI = the bytes, CX = how many
;   out: AX = 0, or -errno with CF set
send_all:
        push cx
        push dx
        push si
.more:  jcxz .sent
        push cx
        mov dx, cx
        mov cx, si
        call write
        pop cx
        jc .done
        add si, ax
        sub cx, ax
        jmp .more
.sent:  xor ax, ax
.done:  pop si
        pop dx
        pop cx
        ret

; put_inet: print an IPv4 address ("10.0.2.15").
;   in:  SI = its four bytes
;   out: nothing
put_inet:
        push si
        push di
        push bp
        mov bp, sp
        sub sp, INET_TEXT_MAX           ; the text, on the stack (SS = DS in a program)
        mov di, sp
        call inet_ntoa
        mov si, sp
        call puts
        mov sp, bp
        pop bp
        pop di
        pop si
        ret
