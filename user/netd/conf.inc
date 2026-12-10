; user/netd/conf.inc: the network's configuration file, /etc/net.conf, and the stack's state line.
;
; Job: read the few settings the stack has, one "name = value" a line ("#" starts a comment):
;   address = dhcp           ask a DHCP server for everything (also what a missing file means); or
;   address = 10.0.2.15      a fixed address, with
;   netmask = 255.255.255.0
;   gateway = 10.0.2.2       the router to other networks (none: only this network is reached)
;   dns     = 10.0.2.3       the name server programs ask (user/libnet/dns.inc)
; A line that is not understood is reported with its number ("netd: /etc/net.conf:3: not understood") and skipped.
; The file is small: CONF_MAX bytes are read.
;
; post_state gives the kernel the STATE LINE that /dev/net shows to whoever reads it ("cat /dev/net"; a status
; bar): "up 10.0.2.15" once the interface has its address, "down" until then, and a newline.

CONF_MAX            equ 1024

        section .rodata
conf_default        db "/etc/net.conf", 0
conf_dhcp           db "dhcp", 0
conf_msg_bad        db ": not understood", 13, 10, 0
conf_name_address   db "address", 0
conf_name_netmask   db "netmask", 0
conf_name_gateway   db "gateway", 0
conf_name_dns       db "dns", 0
; The settings: (name, where its address goes).
conf_settings:
        dw conf_name_address, if_ip
        dw conf_name_netmask, if_mask
        dw conf_name_gateway, if_gateway
        dw conf_name_dns, if_dns
        dw 0
state_up            db "up ", 0
state_down          db "down", 10, 0

        section .bss
conf_path           resw 1              ; the file's name (for the messages)
conf_line           resw 1              ; the line being read, from 1
conf_static         resb 1              ; 1 when the file gave a fixed address
conf_text           resb CONF_MAX + 1
state_line          resb NET_STATE_SIZE

        section .text

; conf_load: read the configuration file. A file that cannot be opened leaves the default (DHCP); that is an error
; only when the file was named on the command line.
;   in:  BX = the file's name, or 0 for /etc/net.conf
;   out: CF clear; or CF set and AX = the errno when a named file cannot be read
conf_load:
        mov dx, bx                      ; DX = 0: the default file, which may be missing
        test bx, bx
        jnz .open
        mov bx, conf_default
.open:  mov [conf_path], bx
        xor cx, cx                      ; O_RDONLY
        call open
        jnc .read
        test dx, dx
        jz .ok
        stc
        ret
.read:  mov bx, ax
        mov cx, conf_text
        mov dx, CONF_MAX
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .ok
        mov bx, ax
        mov byte [conf_text + bx], 0
        mov si, conf_text
.line:  cmp byte [si], 0
        je .ok
        inc word [conf_line]
        mov di, si                      ; DI = the line's start; find its end and put a zero there
.end:   lodsb
        test al, al
        jz .last
        cmp al, 10
        jne .end
        mov byte [si - 1], 0
        jmp .have
.last:  dec si                          ; (the file's last line has no newline: stay on the zero)
.have:  push si
        mov si, di
        call conf_do_line
        pop si
        jmp .line
.ok:    clc
        ret

; conf_word: cut the next word out of a line: put a zero after it.
;   in:  SI = the text
;   out: SI = the word (spaces skipped), DI = the text after it, AL = the character that ended it (0: the line's end)
conf_word:
.skip:  cmp byte [si], ' '
        je .space
        cmp byte [si], 9
        jne .start
.space: inc si
        jmp .skip
.start: mov di, si
.char:  mov al, [di]
        test al, al
        jz .done
        cmp al, ' '
        je .cut
        cmp al, 9
        je .cut
        cmp al, 13
        je .cut
        cmp al, '='
        je .cut
        cmp al, '#'
        je .cut
        inc di
        jmp .char
.cut:   mov byte [di], 0
        inc di
.done:  ret

; conf_do_line: act on one line of the file: "name = value", a comment, or nothing.
;   in:  SI = the line (zero-terminated; changed)
;   out: nothing (registers changed)
conf_do_line:
        call conf_word                  ; SI = the name
        cmp byte [si], 0
        jne .named
        ret                             ; empty, or a comment
.named: mov bx, si                      ; BX = the name
        mov si, di
        cmp al, '='
        je .value
        test al, al
        jz .bad
        call conf_word                  ; "=" as a word of its own: an empty one, ended by "="
        cmp byte [si], 0
        jne .bad
        cmp al, '='
        jne .bad
        mov si, di
.value: call conf_word                  ; SI = the value
        cmp byte [si], 0
        je .bad
        mov dx, si                      ; DX = the value
        mov bp, conf_settings
.find:  mov di, [bp]
        test di, di
        jz .bad
        mov si, bx
        call str_equal_nocase
        jnc .found
        add bp, 4
        jmp .find
.found: mov si, dx
        cmp bp, conf_settings
        jne .number
        mov di, conf_dhcp               ; "address = dhcp"
        call str_equal_nocase
        jc .number
        mov byte [conf_static], 0
        ret
.number:
        mov di, [bp + 2]
        call inet_aton
        jc .bad
        cmp byte [si], 0
        jne .bad
        cmp bp, conf_settings
        jne .done
        mov byte [conf_static], 1
.done:  ret
.bad:   mov si, netd_name               ; "netd: /etc/net.conf:3: not understood"
        call puts
        mov si, netd_colon
        call puts
        mov si, [conf_path]
        call puts
        mov al, ':'
        call putchar
        mov ax, [conf_line]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, conf_msg_bad
        jmp puts

; post_state: give the kernel the state line for /dev/net's readers: "up" and the address, or "down".
;   in:  nothing
;   out: nothing; every register kept
post_state:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov dx, state_down
        test word [if_flags], NET_IF_UP
        jz .post
        mov si, state_up
        mov di, state_line
        movsw
        movsb
        mov si, if_ip
        call inet_ntoa
        mov ax, 10                      ; a newline, and the zero
        stosw
        mov dx, state_line
.post:  mov bx, [net_fd]
        mov cx, NET_POST
        call ioctl
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
