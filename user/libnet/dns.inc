; user/libnet/dns.inc: the resolver: from a host's name to its IPv4 address (DNS, RFC 1035, over UDP).
;
; Job: as on UNIX the resolver is part of the library, not of the stack: a program that wants "example.org" sends a
; QUESTION to a name server in a UDP datagram (port 53) and reads the ANSWER. A DNS message:
;   0-1 an identifier (the answer repeats it)   2-3 flags (question: 0100h, "recursion desired"; answer: bit 15
;   set, and in the low four bits an error code: 3 is "no such name")
;   4-5 questions   6-7 answers   8-11 two more counts   then the records:
;   a question: the name, as labels ("\7example\3org\0": each part with its length before it), type (1: A, an
;   IPv4 address), class (1: Internet);
;   an answer: a name (often a two-byte pointer back into the message: its first byte is C0h or more), type, class,
;   time-to-live (4 bytes), the data's length, the data (for an A record: the four bytes of the address).
; gethostbyname takes "10.0.2.2" as it stands (no question asked). The name server is the one the interface has
; (DHCP's, or /etc/net.conf's "dns"), unless the caller names another. An unanswered question is asked again:
; DNS_TRIES times, DNS_WAIT jiffies each.
; Limits: A records only (IPv4), nothing is remembered between calls, answers longer than DNS_SIZE bytes are not
; taken (no TCP fallback), /etc/hosts does not exist.

DNS_PORT            equ 53
DNS_SIZE            equ 512             ; the longest message over UDP
DNS_TRIES           equ 3
DNS_WAIT            equ 200             ; jiffies an answer is waited for
DNS_HEADER          equ 12
DNS_LABEL_MAX       equ 63
DNS_TYPE_A          equ 0x0100          ; type 1, as MOV reads it
DNS_RCODE_NAME      equ 3               ; "no such name"

        section .bss
dns_fd              resw 1
dns_id              resw 1              ; the identifier of the question asked
dns_end             resw 1              ; the end of the answer read
dns_tries           resb 1
dns_info            resb net_info_t_size
dns_packet          resb DNS_SIZE

        section .text

; gethostbyname: a host's address from its name, or from its address written out.
;   in:  SI = the name (zero-terminated), DI = where the four bytes go
;   out: AX = 0; or -errno with CF set: -ENOENT (no such name), -ETIMEDOUT (no answer), -ENETDOWN ...
gethostbyname:
        push bx
        push si
        call inet_aton
        jc .ask
        cmp byte [si], 0
        jne .ask
        pop si
        pop bx
        xor ax, ax
        ret
.ask:   pop si
        xor bx, bx
        call dns_resolve
        pop bx
        ret

; dns_resolve: ask a name server for a name's A record.
;   in:  SI = the name, DI = where the four bytes go, BX = the server (a net_addr_t), or 0 for the interface's
;   out: AX = 0; or -errno with CF set (see gethostbyname; -EINVAL: not a name)
dns_resolve:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov bp, si                      ; BP = the name
        mov ax, SOCK_DGRAM
        call socket
        jc .out
        mov [dns_fd], ax
        test bx, bx
        jnz .server
        mov bx, ax                      ; the interface's name server
        push di
        mov di, dns_info
        call netinfo
        pop di
        jc .fail
        mov bx, dns_info + net_info_t.dns - net_addr_t.ip
        mov ax, [dns_info + net_info_t.dns]
        or ax, [dns_info + net_info_t.dns + 2]
        mov ax, -ENETUNREACH            ; none is known
        jz .error
        mov dx, DNS_PORT
        jmp .peer
.server:
        mov dx, [bx + net_addr_t.port]
.peer:  lea si, [bx + net_addr_t.ip]
        mov bx, [dns_fd]
        call connect
        jc .fail
        mov dx, DNS_WAIT
        call setrcvtimeo
        mov byte [dns_tries], DNS_TRIES
        mov ax, SYS_times               ; an identifier that differs from call to call: the clock
        int SYSCALL_VECTOR
        mov [dns_id], ax
.ask:   inc word [dns_id]
        mov si, bp
        call dns_question               ; CX = the question's length
        jc .fail
        mov dx, cx
        mov cx, dns_packet
        mov bx, [dns_fd]
        call write
        jc .fail
.wait:  mov bx, [dns_fd]
        mov cx, dns_packet
        mov dx, DNS_SIZE
        call read
        jnc .got
        cmp ax, -EAGAIN
        jne .error
        dec byte [dns_tries]
        jnz .ask
        mov ax, -ETIMEDOUT
.error: stc
        jmp .fail
.got:   cmp ax, DNS_HEADER
        jb .wait
        add ax, dns_packet
        mov [dns_end], ax
        mov ax, [dns_packet]
        cmp ax, [dns_id]
        jne .wait                       ; an answer to an earlier question
        test byte [dns_packet + 2], 0x80
        jz .wait
        call dns_answer                 ; the address, to DI
.fail:  pushf
        push ax
        mov bx, [dns_fd]
        call close
        pop ax
        popf
.out:   pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; dns_question: build the question for a name's A record in dns_packet.
;   in:  SI = the name
;   out: CF clear and CX = the message's length; or CF set and AX = -EINVAL (an empty or too long part)
dns_question:
        push bx
        push si
        push di
        mov di, dns_packet
        mov ax, [dns_id]
        stosw
        mov ax, 0x0001                  ; flags 0100h: recursion desired
        stosw
        mov ax, 0x0100                  ; one question
        stosw
        xor ax, ax
        stosw
        stosw
        stosw
.label: mov bx, di                      ; BX = where this part's length goes
        inc di
        xor cx, cx
.char:  lodsb
        test al, al
        jz .ended
        cmp al, '.'
        je .ended
        stosb
        inc cx
        cmp cx, DNS_LABEL_MAX
        ja .bad
        cmp di, dns_packet + DNS_SIZE - 8
        jae .bad
        jmp .char
.ended: mov [bx], cl
        test al, al
        jz .last
        jcxz .bad                       ; ".." or a leading dot
        jmp .label
.last:  jcxz .root                      ; (a name that ends with a dot: its last part is the root already)
        xor al, al
        stosb
.root:  cmp di, dns_packet + DNS_HEADER + 1
        jbe .bad                        ; no name at all
        mov ax, DNS_TYPE_A
        stosw
        mov ax, 0x0100                  ; class 1: Internet
        stosw
        mov cx, di
        sub cx, dns_packet
        clc
        jmp .done
.bad:   mov ax, -EINVAL
        stc
.done:  pop di
        pop si
        pop bx
        ret

; dns_skip_name: step over a name in the answer: labels up to a zero, or up to a pointer.
;   in:  SI = the name
;   out: SI = past it; CF set when it runs off the message's end
dns_skip_name:
        push ax
.next:  cmp si, [dns_end]
        jae .off
        lodsb
        test al, al
        jz .done                        ; (CF clear)
        cmp al, 0xC0
        jae .pointer
        xor ah, ah
        add si, ax
        jmp .next
.pointer:
        inc si
        clc
        jmp .done
.off:   stc
.done:  pop ax
        ret

; dns_answer: find the first A record in the answer in dns_packet.
;   in:  DI = where the four bytes go
;   out: AX = 0; or -errno with CF set: -ENOENT (no such name, or no address in the answer), -EIO (a server's
;        failure, or an answer that makes no sense)
dns_answer:
        push bx
        push cx
        push si
        mov al, [dns_packet + 3]
        and al, 0x0F
        jz .records
        cmp al, DNS_RCODE_NAME
        je .none
        jmp .broken
.records:
        mov si, dns_packet + DNS_HEADER
        mov cx, [dns_packet + 4]
        xchg cl, ch                     ; the questions, repeated in the answer: stepped over
        jcxz .answers
.question:
        call dns_skip_name
        jc .broken
        add si, 4
        loop .question
.answers:
        mov cx, [dns_packet + 6]
        xchg cl, ch
        jcxz .none
.record:
        call dns_skip_name
        jc .broken
        mov bx, si
        add si, 10                      ; type, class, time-to-live, length
        cmp si, [dns_end]
        ja .broken
        mov ax, [bx + 8]
        xchg al, ah                     ; AX = the data's length
        cmp word [bx], DNS_TYPE_A
        jne .other
        cmp ax, 4
        jne .other
        add ax, si
        cmp ax, [dns_end]
        ja .broken
        movsw                           ; the address
        movsw
        xor ax, ax
        jmp .done
.other: add si, ax                      ; (a CNAME: the address it leads to follows in the same answer)
        loop .record
.none:  mov ax, -ENOENT
        stc
        jmp .done
.broken:
        mov ax, -EIO
        stc
.done:  pop si
        pop cx
        pop bx
        ret
