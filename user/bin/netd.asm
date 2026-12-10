; user/bin/netd.asm: /bin/netd, the network stack: a server program, as the window server is.
;
; Job: perdiaOS's TCP/IP (docs/NETWORK.md). The kernel drives the network card and gives its raw Ethernet frames to
; one program through /dev/eth0 (kernel/fs/eth.inc); this is that program. It speaks ARP, IPv4, ICMP, UDP, DHCP and
; TCP (user/netd/), and serves the other programs' sockets: their requests reach it through /dev/net, a relay in the
; kernel (kernel/fs/net.inc), in the way drawing requests reach the window server through /dev/win.
;
;   netd              start the stack in the background: the command comes back when the interface has its
;                     address ("netd: up 10.0.2.15"), or after NETD_PATIENCE seconds without one (the stack keeps
;                     asking); it fails when there is no card or a stack runs already
;   netd -f           stay in the foreground (for "netd -f &")
;   netd -c FILE      read FILE in the place of /etc/net.conf (user/netd/conf.inc): DHCP, or a fixed address
; The stack ignores SIGINT and SIGHUP (a Ctrl+C or a closed terminal window must not take the network down);
; "kill <pid>" ends it, and every socket then gives ENETDOWN.
;
; THE LOOP. One process, no threads: it sleeps in the kernel (ioctl NET_WAIT on /dev/net) until a frame has
; arrived, a program has made a request, or the nearest timer is due; then it reads the frame (eth_input: up
; through ARP or IP to UDP, TCP, the sockets), reads the requests (sock_request), runs the timers (ARP's repeats,
; DHCP's, TCP's retransmissions) and answers every socket request that has become answerable (sock_service). Each
; timer says how soon it needs the loop again (wake_within); the loop wakes at least once a second.

%define PROGRAM_STACK 1024
%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, close, ioctl, fork, wait4, nanosleep, signal, puts, putchar, put_newline, put_udec32, \
                    complain, str_equal_nocase, str_parse_uint
%include "kernel/syscall/net_format.inc"

NETD_PATIENCE       equ 10              ; seconds the command waits for the interface to come up
NETD_LOOK_NSEC      equ 100000000       ; it looks ten times a second
WAKE_MOST           equ 100             ; jiffies the loop sleeps at most: a second
EXIT_FAILURE        equ 1

        section .rodata
netd_name           db "netd", 0
netd_colon          db ": ", 0
netd_eth            db "/dev/eth0", 0
netd_net            db "/dev/net", 0
netd_opt_f          db "-f", 0
netd_opt_c          db "-c", 0
netd_usage          db "netd: usage: netd [-f] [-c FILE]", 13, 10, 0
netd_running        db "a network stack runs already", 0
netd_waiting        db "netd: no address yet; still asking", 13, 10, 0
netd_look           dd 0, NETD_LOOK_NSEC

        section .bss
now                 resd 1              ; the jiffies since the system started, as of this turn of the loop
wake_in             resw 1              ; jiffies until the loop must run again
second_mark         resw 1              ; the jiffy (low word) of the last whole second counted
netd_foreground     resb 1
netd_conf           resw 1              ; -c's file, or 0
netd_status         resd 1              ; wait4's status
netd_line           resb NET_STATE_SIZE ; the state line, as the waiting command reads it

        section .text

; main: netd [-f] [-c FILE].
;   in:  CX = argc, SI = argv
;   out: AX = the exit status (the server itself does not return)
main:
        add si, 2
.arg:   mov bx, [si]
        test bx, bx
        jz .start
        add si, 2
        push si
        mov si, bx
        mov di, netd_opt_f
        call str_equal_nocase
        pop si
        jc .conf
        mov byte [netd_foreground], 1
        jmp .arg
.conf:  push si
        mov si, bx
        mov di, netd_opt_c
        call str_equal_nocase
        pop si
        jc .usage
        mov bx, [si]
        test bx, bx
        jz .usage
        mov [netd_conf], bx
        add si, 2
        jmp .arg
.usage: mov si, netd_usage
        call puts
        mov ax, EXIT_FAILURE
        ret
.start: cmp byte [netd_foreground], 0
        jne netd_serve
        call fork
        jc .failed
        test ax, ax
        jz netd_serve                   ; the child is the server
        jmp netd_wait_up
.failed:
        mov si, netd_name
        mov di, netd_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; netd_wait_up: the command's side after the fork: watch /dev/net's state line until it says "up", the server has
; ended, or NETD_PATIENCE seconds have passed; say which.
;   in:  AX = the server's pid
;   out: AX = the exit status
netd_wait_up:
        mov bp, ax                      ; BP = the server's pid
        mov di, NETD_PATIENCE * 10
.look:  mov bx, netd_look
        xor cx, cx
        call nanosleep
        mov bx, bp
        mov cx, netd_status
        mov dx, WNOHANG
        xor si, si
        call wait4
        cmp ax, bp
        je .died                        ; (it has said why)
        mov bx, netd_net
        xor cx, cx
        call open
        jc .next
        mov bx, ax
        mov cx, netd_line
        mov dx, NET_STATE_SIZE - 1
        call read
        push ax
        call close
        pop bx
        test bx, bx
        js .next
        mov byte [netd_line + bx], 0
        cmp word [netd_line], "up"
        je .up
.next:  dec di
        jnz .look
        mov si, netd_waiting
        call puts
        xor ax, ax
        ret
.up:    mov byte [netd_line + bx - 1], 0 ; (the line's newline)
        mov si, netd_name               ; "netd: up 10.0.2.15"
        call puts
        mov si, netd_colon
        call puts
        mov si, netd_line
        call puts
        call put_newline
        xor ax, ax
        ret
.died:  mov ax, EXIT_FAILURE
        ret

; netd_serve: the server: take the card and the relay, read the configuration, and run the loop. Does not return
; (but for a failure at the start, which is main's exit status).
;   in:  nothing
netd_serve:
        mov bx, SIGINT
        mov cx, SIG_IGN
        call signal
        mov bx, SIGHUP
        mov cx, SIG_IGN
        call signal
        mov bx, netd_eth
        mov cx, O_RDWR
        call open
        mov si, netd_eth
        jc .failed                      ; no card (ENODEV), or a stack has it (EBUSY)
        mov [eth_fd], ax
        mov bx, netd_net
        mov cx, O_RDWR
        call open
        mov si, netd_net
        jc .failed
        mov [net_fd], ax
        mov bx, ax
        mov cx, NET_SERVE
        xor dx, dx
        call ioctl
        mov si, netd_running
        jc .failed
        mov bx, [eth_fd]
        mov cx, ETH_GETMAC
        mov dx, if_mac
        call ioctl
        call clock
        mov ax, [now]
        mov [second_mark], ax
        call sock_init
        mov bx, [netd_conf]
        call conf_load
        mov si, [netd_conf]
        jc .failed
        call post_state                 ; "down", for now
        cmp byte [conf_static], 0
        jne .static
        xor ax, ax                      ; DHCP gives everything: forget a fixed mask or gateway the file had
        mov di, if_ip
        mov cx, 8
        rep stosw
        call dhcp_start
        jmp netd_loop
.static:
        or word [if_flags], NET_IF_UP
        call post_state
        jmp netd_loop
.failed:
        mov di, netd_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; netd_loop: the server's loop (see the file's header). Does not return.
;   in:  nothing
netd_loop:
        call clock
        mov ax, [now]
        sub ax, [second_mark]
        cmp ax, 100
        jb .timers
        add word [second_mark], 100
        call dhcp_second
.timers:
        mov word [wake_in], WAKE_MOST
        call arp_tick
        call dhcp_tick
        call sock_tick
        cmp byte [arp_event], 0
        je .service
        mov byte [arp_event], 0
        call tcp_kick
.service:
        call sock_service
        mov bx, [net_fd]
        mov cx, NET_WAIT
        mov dx, [wake_in]
        call ioctl                      ; AX = what woke it
        jc netd_loop
        test al, NET_HAS_FRAME
        jz .requests
        push ax
        call eth_input
        pop ax
.requests:
        test al, NET_HAS_REQUEST
        jz netd_loop
.request:
        mov bx, [net_fd]
        mov cx, msg
        mov dx, net_msg_t_size + NET_DATA_MAX
        call read
        jc netd_loop
        cmp ax, net_msg_t_size
        jb netd_loop                    ; no more requests wait
        call clock
        call sock_request
        jmp .request

; clock: read the kernel's jiffies into "now".
;   in:  nothing
;   out: nothing; AX, DX changed
clock:
        mov ax, SYS_times
        int SYSCALL_VECTOR
        mov [now], ax
        mov [now + 2], dx
        ret

; wake_within: a timer needs the loop again within some jiffies: the loop's sleep is cut to that.
;   in:  AX = the jiffies (below 1: at the next tick)
;   out: nothing; every register kept
wake_within:
        push ax
        cmp ax, 1
        jge .least
        mov ax, 1
.least: cmp ax, [wake_in]
        jae .done
        mov [wake_in], ax
.done:  pop ax
        ret

%include "user/libnet/inet.inc"
%include "user/netd/eth.inc"
%include "user/netd/arp.inc"
%include "user/netd/ip.inc"
%include "user/netd/icmp.inc"
%include "user/netd/udp.inc"
%include "user/netd/dhcp.inc"
%include "user/netd/tcp.inc"
%include "user/netd/tcp_in.inc"
%include "user/netd/sock.inc"
%include "user/netd/sock_poll.inc"
%include "user/netd/conf.inc"
%include "user/libc/libc_shared.inc"
