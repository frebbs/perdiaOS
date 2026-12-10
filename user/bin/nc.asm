; user/bin/nc.asm: /bin/nc: a TCP connection on the terminal, in the manner of netcat.
;
; Job: talk to a TCP port by hand, or wait for someone to:
;   nc HOST PORT        connect to a port (HOST: a name or an address)
;   nc -l PORT          listen on a port of this machine and take the first connection
; What the peer sends is printed; each line typed is sent. perdiaOS has no way yet to wait for the keyboard and the
; network at once (no poll: TECH_DEBT.md TD-173), so nc takes TURNS: it prints whatever arrives until the peer has
; been quiet for NC_QUIET jiffies, then reads one line from the terminal and sends it, and so on. An empty read
; (the terminal's end of input) or a line with only a dot ends the sending side (a FIN): nc then prints what still
; comes and ends when the peer closes. The peer closing ends nc at once.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, puts, put_newline, complain, str_parse_uint, str_equal_nocase
%include "user/libnet/net.inc"
%include "user/libnet/inet.inc"
%include "user/libnet/dns.inc"

NC_QUIET            equ 30              ; jiffies without a byte from the peer before it is the terminal's turn
NC_CHUNK            equ 512
EXIT_FAILURE        equ 1

        section .rodata
nc_name             db "nc", 0
nc_usage            db "nc: usage: nc HOST PORT | nc -l PORT", 13, 10, 0
nc_opt_l            db "-l", 0
nc_unknown          db ": unknown host", 13, 10, 0
nc_prefix           db "nc: ", 0
nc_connected        db "nc: connection from ", 0

        section .bss
nc_fd               resw 1
nc_what             resw 1              ; the argument a failure is about
nc_done             resb 1              ; 1 once the sending side is closed
nc_address          resb 4
nc_buffer           resb NC_CHUNK

        section .text

; main: nc HOST PORT, or nc -l PORT.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status
main:
        cmp cx, 3
        jne .usage
        mov bp, si
        mov si, [bp + 4]
        mov [nc_what], si
        call str_parse_uint             ; AX = the port
        jc .usage
        mov dx, ax
        mov ax, SOCK_STREAM
        call socket
        jc .failed
        mov [nc_fd], ax
        mov bx, ax
        mov si, [bp + 2]
        mov di, nc_opt_l
        call str_equal_nocase
        jnc .listen
        mov [nc_what], si
        mov di, nc_address
        call gethostbyname
        jnc .connect
        cmp ax, -ENOENT
        jne .failed
        mov si, nc_prefix
        call puts
        mov si, [nc_what]
        call puts
        mov si, nc_unknown
        call puts
        jmp .fail
.connect:
        mov si, nc_address
        call connect
        jc .failed
        jmp .talk
.listen:
        call bind
        jc .failed
        call listen
        jc .failed
        call accept                     ; sleeps until a peer connects
        jc .failed
        mov si, nc_connected            ; "nc: connection from 10.0.2.2"
        call puts
        mov si, net_block + net_addr_t.ip
        call put_inet
        call put_newline
.talk:  mov bx, [nc_fd]
        mov dx, NC_QUIET
        call setrcvtimeo
.listen_turn:
        mov bx, [nc_fd]                 ; the peer's turn: print until it is quiet
        mov cx, nc_buffer
        mov dx, NC_CHUNK
        call read
        jc .quiet
        test ax, ax
        jz .end                         ; the peer has closed
        mov dx, ax
        mov cx, nc_buffer
        mov bx, STDOUT
        call write
        jmp .listen_turn
.quiet: cmp ax, -EAGAIN
        jne .failed
        cmp byte [nc_done], 0
        jne .listen_turn                ; nothing more to send: only listen
        mov bx, STDIN                   ; the terminal's turn: one line
        mov cx, nc_buffer
        mov dx, NC_CHUNK
        call read
        jc .end                         ; (interrupted)
        test ax, ax
        jz .finish
        cmp word [nc_buffer], 0x0A2E    ; a dot alone on its line
        jne .send
        cmp ax, 2
        je .finish
.send:  mov cx, ax
        mov si, nc_buffer
        mov bx, [nc_fd]
        call send_all
        jc .failed
        jmp .listen_turn
.finish:
        mov byte [nc_done], 1
        mov bx, [nc_fd]
        call shutdown
        jmp .listen_turn
.end:   mov bx, [nc_fd]
        call close
        xor ax, ax
        ret
.failed:
        mov di, nc_name
        mov si, [nc_what]
        call complain
.fail:  mov ax, EXIT_FAILURE
        ret
.usage: mov si, nc_usage
        call puts
        jmp .fail

%include "user/libc/libc_shared.inc"
