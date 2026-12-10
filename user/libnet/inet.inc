; user/libnet/inet.inc: IPv4 addresses as text: "10.0.2.15" to four bytes and back.
;
; Job: the two conversions every network program needs, named after the C library's. An address is kept as its four
; bytes in the order they are written (the order they travel in). Included by programs (with user/libnet/net.inc) and
; by the network stack itself (/bin/netd).

INET_TEXT_MAX       equ 16              ; "255.255.255.255" and its zero

        section .text

; inet_aton: read an IPv4 address written as four decimal numbers with dots between them.
;   in:  SI = the text, DI = where the four bytes go
;   out: CF clear and SI = past the address; or CF set (SI changed) when the text does not start with one
inet_aton:
        push ax
        push cx
        push di
        mov cx, 4
.part:  call str_parse_uint             ; AX = the number
        jc .bad
        test ah, ah
        jnz .bad                        ; above 255
        stosb
        dec cx
        jz .done                        ; (CF clear)
        lodsb
        cmp al, '.'
        je .part
.bad:   stc
.done:  pop di
        pop cx
        pop ax
        ret

; inet_ntoa: write an IPv4 address as text.
;   in:  SI = the four bytes, DI = where the text goes (INET_TEXT_MAX bytes)
;   out: DI = the text's terminating zero
inet_ntoa:
        push ax
        push bx
        push cx
        push si
        mov cx, 4
.part:  lodsb
        xor ah, ah
        mov bl, 100
        cmp al, bl
        jb .tens
        div bl                          ; AL = the hundreds, AH = the rest
        add al, '0'
        stosb
        mov al, ah
        xor ah, ah
        mov bl, 10
        jmp .ten
.tens:  mov bl, 10
        cmp al, bl
        jb .ones
.ten:   div bl
        add al, '0'
        stosb
        mov al, ah
.ones:  add al, '0'
        stosb
        mov al, '.'
        stosb
        loop .part
        dec di
        mov byte [di], 0
        pop si
        pop cx
        pop bx
        pop ax
        ret
