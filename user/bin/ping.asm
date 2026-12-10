; user/bin/ping.asm: /bin/ping: is a host there? ICMP echo requests, and the time each answer took.
;
; Job: UNIX's ping:   ping [-c COUNT] HOST        (COUNT: 4 unless given; HOST: a name or an address)
;   PING 10.0.2.2 (10.0.2.2): 56 data bytes
;   64 bytes from 10.0.2.2: icmp_seq=1 ttl=255 time=10 ms
;   --- 10.0.2.2 ping statistics ---
;   2 packets transmitted, 2 received
; Each second it writes one ICMP echo request to a SOCK_RAW socket (user/libnet/net.inc): the type (8), a sequence
; number and PING_DATA bytes; the stack (/bin/netd) adds the identifier and the checksum, and gives back the reply
; that carries both. A reply is waited for one second ("Request timeout for icmp_seq 3"). The time is counted in
; the kernel's jiffies, so it is a multiple of 10 ms. The exit status is 0 when at least one reply came.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, nanosleep, puts, put_newline, put_udec32, complain, \
                    str_parse_uint, str_equal_nocase
%include "user/libnet/net.inc"
%include "user/libnet/inet.inc"
%include "user/libnet/dns.inc"

PING_DATA           equ 56              ; the bytes after the ICMP header, as UNIX's ping sends
PING_HEADER         equ 8
PING_SIZE           equ PING_HEADER + PING_DATA
PING_COUNT          equ 4
PING_WAIT           equ 100             ; jiffies a reply is waited for
ICMP_ECHO           equ 8
ICMP_SEQ            equ 6               ; where the sequence number is in the message
MS_PER_JIFFY        equ 10
EXIT_FAILURE        equ 1

        section .rodata
ping_name           db "ping", 0
ping_opt_c          db "-c", 0
ping_usage          db "ping: usage: ping [-c COUNT] HOST", 13, 10, 0
ping_unknown        db ": unknown host", 13, 10, 0
ping_prefix         db "ping: ", 0
ping_head           db "PING ", 0
ping_open           db " (", 0
ping_bytes          db "): 56 data bytes", 13, 10, 0
ping_from           db " bytes from ", 0
ping_seq            db ": icmp_seq=", 0
ping_ttl            db " ttl=", 0
ping_time           db " time=", 0
ping_ms             db " ms", 13, 10, 0
ping_timeout        db "Request timeout for icmp_seq ", 0
ping_stats          db "--- ", 0
ping_stats_end      db " ping statistics ---", 13, 10, 0
ping_sent           db " packets transmitted, ", 0
ping_received       db " received", 13, 10, 0
ping_second         dd 1, 0

        section .bss
ping_fd             resw 1
ping_host           resw 1              ; the name given
ping_count          resw 1
ping_number         resw 1              ; the sequence number of the request under way
ping_got            resw 1              ; replies received
ping_start          resw 1              ; the jiffy (low word) the request was written at
ping_address        resb 4
ping_peer           resb net_addr_t_size
ping_packet         resb PING_SIZE
ping_reply          resb PING_SIZE + 64

        section .text

; main: ping [-c COUNT] HOST.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0 when a reply came, else 1
main:
        mov word [ping_count], PING_COUNT
        cmp cx, 2
        je .host
        cmp cx, 4
        jne .usage
        push si
        mov si, [si + 2]
        mov di, ping_opt_c
        call str_equal_nocase
        pop si
        jc .usage
        push si
        mov si, [si + 4]
        call str_parse_uint
        pop si
        jc .usage
        test ax, ax
        jz .usage
        mov [ping_count], ax
        add si, 4
.host:  mov si, [si + 2]
        mov [ping_host], si
        mov di, ping_address
        call gethostbyname
        jnc .socket
        cmp ax, -ENOENT
        jne .failed
        mov si, ping_prefix
        call puts
        mov si, [ping_host]
        call puts
        mov si, ping_unknown
        call puts
        jmp .fail
.socket:
        mov ax, SOCK_RAW
        call socket
        jc .failed
        mov [ping_fd], ax
        mov bx, ax
        mov si, ping_address
        xor dx, dx
        call connect
        jc .failed
        mov dx, PING_WAIT
        call setrcvtimeo
        mov si, ping_head               ; "PING name (address): 56 data bytes"
        call puts
        mov si, [ping_host]
        call puts
        mov si, ping_open
        call puts
        mov si, ping_address
        call put_inet
        mov si, ping_bytes
        call puts
        mov di, ping_packet + PING_HEADER
        mov cx, PING_DATA
        mov al, 'a'
.fill:  stosb                           ; the data: letters
        inc al
        loop .fill
.next:  inc word [ping_number]
        call ping_once
        jc .failed
        mov ax, [ping_number]
        cmp ax, [ping_count]
        jae .done
        mov bx, ping_second
        xor cx, cx
        call nanosleep
        jnc .next                       ; (interrupted: stop)
.done:  mov si, ping_stats              ; "--- name ping statistics ---"
        call puts
        mov si, [ping_host]
        call puts
        mov si, ping_stats_end
        call puts
        mov ax, [ping_number]
        call ping_put_number
        mov si, ping_sent
        call puts
        mov ax, [ping_got]
        call ping_put_number
        mov si, ping_received
        call puts
        cmp word [ping_got], 1          ; CF set when none came
        sbb ax, ax
        and ax, EXIT_FAILURE
        ret
.failed:
        mov di, ping_name
        mov si, [ping_host]
        call complain
.fail:  mov ax, EXIT_FAILURE
        ret
.usage: mov si, ping_usage
        call puts
        jmp .fail

; ping_once: send one echo request and print its reply, or that none came.
;   in:  ping_number = its sequence number
;   out: CF clear; or CF set and AX = -errno when the request could not be sent (no route, the network down)
ping_once:
        mov byte [ping_packet], ICMP_ECHO
        mov ax, [ping_number]
        xchg al, ah
        mov [ping_packet + ICMP_SEQ], ax
        call ping_jiffies
        mov [ping_start], ax
        mov bx, [ping_fd]
        mov cx, ping_packet
        mov dx, PING_SIZE
        call write
        jc .done
.wait:  mov bx, [ping_fd]
        mov cx, ping_reply
        mov dx, PING_SIZE + 64
        call read
        jc .none
        mov cx, ax                      ; CX = the reply's length
        mov ax, [ping_reply + ICMP_SEQ]
        xchg al, ah
        cmp ax, [ping_number]
        jne .wait                       ; a late reply to an earlier request
        inc word [ping_got]
        mov bx, [ping_fd]
        mov di, ping_peer
        call getpeername
        mov ax, cx                      ; "64 bytes from 10.0.2.2: icmp_seq=1 ttl=255 time=10 ms"
        call ping_put_number
        mov si, ping_from
        call puts
        mov si, ping_peer + net_addr_t.ip
        call put_inet
        mov si, ping_seq
        call puts
        mov ax, [ping_number]
        call ping_put_number
        mov si, ping_ttl
        call puts
        mov al, [ping_peer + net_addr_t.ttl]
        xor ah, ah
        call ping_put_number
        mov si, ping_time
        call puts
        call ping_jiffies
        sub ax, [ping_start]
        mov bx, MS_PER_JIFFY
        mul bx
        call ping_put_number
        mov si, ping_ms
        call puts
        clc
        ret
.none:  cmp ax, -EAGAIN
        stc
        jne .done                       ; (-EINTR, or the stack ended)
        mov si, ping_timeout
        call puts
        mov ax, [ping_number]
        call ping_put_number
        call put_newline
        clc
.done:  ret

; ping_put_number: print a number.
;   in:  AX = the number
;   out: nothing; CX, DX changed
ping_put_number:
        xor dx, dx
        xor cx, cx
        jmp put_udec32

; ping_jiffies: the kernel's clock, HZ ticks a second.
;   in:  nothing
;   out: AX = the jiffies since the system started (the low word); DX changed
ping_jiffies:
        mov ax, SYS_times
        int SYSCALL_VECTOR
        ret

%include "user/libc/libc_shared.inc"
