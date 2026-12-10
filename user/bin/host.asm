; user/bin/host.asm: /bin/host: look a name up in the DNS.
;
; Job: ask a name server for a host's IPv4 address and print it, as the UNIX command does:
;   host example.org                   "example.org has address 93.184.216.34"
;   host example.org 10.0.2.3          ask that server (port 53)
;   host example.org 10.0.2.2 5353     ask that server on that port
; With no server named, the interface's name server is asked (DHCP's, or /etc/net.conf's "dns"). The resolver is the
; library's (user/libnet/dns.inc): one question in a UDP datagram, asked up to three times. A name that does not
; exist: "host: NAME: not found", exit status 1; no answer: "host: NAME: Connection timed out".

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, puts, put_newline, complain, str_parse_uint
%include "user/libnet/net.inc"
%include "user/libnet/inet.inc"
%include "user/libnet/dns.inc"

EXIT_FAILURE        equ 1

        section .rodata
host_name           db "host", 0
host_usage          db "host: usage: host NAME [SERVER [PORT]]", 13, 10, 0
host_has            db " has address ", 0
host_prefix         db "host: ", 0
host_not_found      db ": not found", 13, 10, 0

        section .bss
host_server         resb net_addr_t_size
host_address        resb 4

        section .text

; main: host NAME [SERVER [PORT]].
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 2
        jb .usage
        cmp cx, 4
        ja .usage
        mov bp, [si + 2]                ; BP = the name
        xor bx, bx                      ; BX = the server, or 0
        cmp cx, 2
        je .ask
        push si
        mov si, [si + 4]
        mov di, host_server + net_addr_t.ip
        call inet_aton
        mov al, [si]
        pop si
        jc .usage
        test al, al
        jnz .usage
        mov word [host_server + net_addr_t.port], DNS_PORT
        mov bx, host_server
        cmp cx, 3
        je .ask
        mov si, [si + 6]
        call str_parse_uint
        jc .usage
        mov [host_server + net_addr_t.port], ax
.ask:   mov si, bp
        mov di, host_address
        call dns_resolve
        jc .failed
        mov si, bp
        call puts
        mov si, host_has
        call puts
        mov si, host_address
        call put_inet
        call put_newline
        xor ax, ax
        ret
.failed:
        cmp ax, -ENOENT
        jne .other
        mov si, host_prefix
        call puts
        mov si, bp
        call puts
        mov si, host_not_found
        call puts
        jmp .fail
.other: mov di, host_name
        mov si, bp
        call complain
.fail:  mov ax, EXIT_FAILURE
        ret
.usage: mov si, host_usage
        call puts
        jmp .fail

%include "user/libc/libc_shared.inc"
