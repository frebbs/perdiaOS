; user/wm/modules_dev.inc: the bar's modules that read a device: the network and the volume.
;
; Job: two more modules for the window manager's bar (user/wm/modules.inc keeps the table and draws them), each
; read from a device that answers at once, so the once-a-second look never waits:
;       network   " .15" when the interface is up (the last part of its address: 10.0.2.15), " off" when it is not:
;                 the STATE LINE of /dev/net, which a descriptor on which no request has been made reads as text,
;                 "up 10.0.2.15" or "down" (docs/NETWORK.md: the stack, /bin/netd, posts it);
;       volume    the sound card's master volume, " 80%": the first byte of /dev/mixer (0-255; docs/SOUND.md).
; A machine without the card has no such device: the open fails (ENODEV) and the module is LEFT OUT of the bar
; (bar_mod_there, asked when the bar is laid out), so the same "bar:modules" line serves every machine. Neither is
; in the default list: on 640 pixels the four default modules leave the title just room enough.
; Each look is an open, a read and a close: three system calls, a few hundred instructions.

BAR_DEV_TEXT_MAX    equ 31              ; the most of a device's text read
BAR_VOLUME_MAX      equ 255             ; the mixer's loudest
BAR_NET_UP_SIZE     equ 3               ; "up "

        section .rodata
bar_path_net        db "/dev/net", 0
bar_path_mixer      db "/dev/mixer", 0
bar_net_up          db "up "
bar_net_off         db " off"

        section .bss
bar_dev_text        resb BAR_DEV_TEXT_MAX + 1   ; what a device gave
bar_dev_bytes       resw 1              ; and how many bytes of it

        section .text

; bar_dev_read: read a device's first bytes into bar_dev_text (a zero after them).
;   in:  BX = its path
;   out: CF clear and AX = the bytes read; or CF set when it cannot be opened or read (no such device)
bar_dev_read:
        push bx
        push cx
        push dx
        mov cx, O_RDONLY
        call open
        jc .done
        mov bx, ax
        mov cx, bar_dev_text
        mov dx, BAR_DEV_TEXT_MAX
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .done
        mov bx, ax
        mov byte [bar_dev_text + bx], 0
        clc
.done:  pop dx
        pop cx
        pop bx
        ret

; bar_mod_there: is the device a module reads on this machine? (A module that reads none always is.)
;   in:  AL = the module (CONF_WM_MOD_*)
;   out: CF clear when the module can be shown; CF set when its device is not there
bar_mod_there:
        push ax
        push bx
        mov bx, bar_path_net
        cmp al, CONF_WM_MOD_NETWORK
        je .look
        mov bx, bar_path_mixer
        cmp al, CONF_WM_MOD_VOLUME
        je .look
        clc
        jmp .done
.look:  call bar_dev_read
.done:  pop bx
        pop ax
        ret

; bar_text_network: the network module's text: "." and the last part of the address when the interface is up,
; set to the right (" .15"), else " off".
;   in:  DI = where (4 characters)
;   out: nothing; AX, BX, CX, SI, DI changed
bar_text_network:
        mov bx, bar_path_net
        call bar_dev_read
        jc .off
        mov si, bar_dev_text
        mov bx, si                      ; BX = after the address's last "."
.scan:  lodsb
        cmp al, '.'
        jne .char
        mov bx, si
.char:  cmp al, ' '
        jae .scan                       ; (to the line's end: a zero or a newline)
        mov ax, [bar_dev_text]
        cmp ax, [bar_net_up]
        jne .off
        cmp bx, bar_dev_text
        je .off                         ; (up, with no address: never)
        mov si, bx
        call str_parse_uint             ; AX = the last part
        jc .off
        mov cx, 4
        push di
        call bar_put_number             ; set to the right of the four characters...
        pop di
.dot:   cmp byte [di + 1], ' '          ; ...and the "." in the last space before it
        jne .put
        inc di
        jmp .dot
.put:   mov byte [di], '.'
        ret
.off:   mov si, bar_net_off
        mov cx, 4
        rep movsb
        ret

; bar_text_volume: the volume module's text: the master volume in per cent, " 80%".
;   in:  DI = where (4 characters)
;   out: nothing; AX, BX, CX, DX, DI changed
bar_text_volume:
        mov bx, bar_path_mixer
        call bar_dev_read
        mov ax, 0                       ; (no card any more: 0)
        jc .show
        mov al, [bar_dev_text]
        mov cl, BAR_PERCENT
        mul cl
        mov cl, BAR_VOLUME_MAX
        div cl                          ; AL = the per cent
        xor ah, ah
.show:  mov cx, 3
        call bar_put_number
        mov byte [di], '%'
        ret
