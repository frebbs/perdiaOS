; lib/conf_values.inc: the values of a configuration file's settings: integers, booleans, colours, text.
;
; Job: turn a setting's value, as text, into what a program keeps, as Hyprland reads its own: an INTEGER in decimal
; ("4", "-2") or hexadecimal ("0x1F"); a BOOLEAN, true/false, yes/no, on/off or 1/0 (case does not matter); a COLOUR
; written rgb(rrggbb), rgba(rrggbbaa) or 0xAARRGGBB, each digit pair a hexadecimal byte, given back as 24-bit RGB
; (DX:AX = 00RRGGBBh: DL red, AH green, AL blue): the alpha byte is read and dropped, as a 16-colour screen draws
; nothing see-through; a GRADIENT, Hyprland's several colours and an angle ("rgba(33ccffee) rgba(00ff99ee) 45deg"), is
; read as its first colour, the others and the angle only checked, as a screen of 16 colours draws a border in one
; colour; and TEXT, kept as written.
;
; A program that knows its settings describes them in a KEY TABLE, one conf_key_t per setting (its full name, its
; type, where to store it), and hands each setting conf_parse reports (lib/conf.inc) to conf_table_set, which finds
; it, checks and converts the value, and stores it; a key that is not in the table, or a value of the wrong kind,
; comes back as an error with a message, which conf_parse reports with the line's number. Storage by type:
;   CONF_INT     a word (signed, -32768 to 32767, or unsigned up to 65535)
;   CONF_BOOL    a byte, 0 or 1
;   CONF_COLOUR  a dword, 00RRGGBBh (little-endian: blue, green, red, 0)
;   CONF_TEXT    the text and a zero, in a buffer of conf_key_t.size bytes
; docs/CONFIG.md has the whole interface.

CONF_INT            equ 0               ; the types of a key table's settings (conf_key_t.type), in the order of
CONF_BOOL           equ 1               ; conf_type_setters
CONF_COLOUR         equ 2
CONF_TEXT           equ 3
CONF_HEX_DIGIT_BITS equ 4
CONF_RGB_DIGITS     equ 6               ; rgb(rrggbb)
CONF_RGBA_DIGITS    equ 8               ; rgba(rrggbbaa) and 0xAARRGGBB
CONF_INT_DIGITS     equ 4               ; the most hexadecimal digits of an integer (a word)
CONF_INT_MAX_NEG    equ 32768           ; the largest number after a minus sign

; One setting a program knows. A table of them ends with a record whose name is 0.
struc conf_key_t
.name:      resw 1                      ; its full name, "general:gaps_in"
.type:      resb 1                      ; CONF_INT, CONF_BOOL, CONF_COLOUR or CONF_TEXT
.size:      resb 1                      ; CONF_TEXT: the buffer's size, the zero included
.store:     resw 1                      ; where the value goes
endstruc

        section .rodata
conf_bool_names:
        CONF_NAME 1, "true"
        CONF_NAME 0, "false"
        CONF_NAME 1, "yes"
        CONF_NAME 0, "no"
        CONF_NAME 1, "on"
        CONF_NAME 0, "off"
        CONF_NAME 1, "1"
        CONF_NAME 0, "0"
        db CONF_TABLE_END
conf_type_setters   dw conf_set_int, conf_set_bool, conf_set_colour, conf_set_text
conf_prefix_hex     db "0x", 0
conf_prefix_rgb     db "rgb(", 0
conf_prefix_rgba    db "rgba(", 0
conf_suffix_deg     db "deg", 0
conf_msg_no_setting db "no such setting", 0
conf_msg_not_int    db "not an integer", 0
conf_msg_not_bool   db "not a boolean (true, false, yes, no, on, off, 1, 0)", 0
conf_msg_not_colour db "not a colour (rgb(rrggbb), rgba(rrggbbaa), 0xAARRGGBB)", 0
conf_msg_text_long  db "text too long", 0

        section .text

; conf_table_set: find a setting in a key table, convert its value to the setting's type and store it.
;   in:  BX = the key table (conf_key_t records, ended by a name of 0), SI = the setting's full name, DI = its value
;   out: CF clear and BX = the setting's record when it was stored; CF set when not, with SI = a message and DI =
;        what it is about (the name, or the value); BX changed
conf_table_set:
        push ax
        push dx
.next:  cmp word [bx + conf_key_t.name], 0
        je .unknown
        push di
        mov di, [bx + conf_key_t.name]
        call str_equal_nocase
        pop di
        jnc .found
        add bx, conf_key_t_size
        jmp .next
.unknown:
        mov di, si
        mov si, conf_msg_no_setting
        jmp .failed
.found: push si
        mov si, di                      ; SI = the value
        mov al, [bx + conf_key_t.type]
        xor ah, ah
        shl ax, 1
        xchg ax, bx                     ; BX = the type's place in conf_type_setters, AX = the record
        mov dx, [conf_type_setters + bx]
        xchg ax, bx
        call dx                         ; CF set: SI = the message
        jc .rejected
        pop si                          ; the name again
        pop dx
        pop ax
        clc
        ret
.rejected:
        pop dx                          ; (the name: SI is the message now)
.failed:
        pop dx
        pop ax
        stc
        ret

; conf_set_int: a CONF_INT setting's value, stored as a word.
;   in:  SI = the value, BX = the setting's record
;   out: CF clear when stored; CF set with SI = a message and DI = the value when it is not an integer
conf_set_int:
        push ax
        push di
        call conf_int
        jc .bad
        mov di, [bx + conf_key_t.store]
        mov [di], ax
        pop di
        pop ax
        clc
        ret
.bad:   pop di
        pop ax
        mov di, si
        mov si, conf_msg_not_int
        stc
        ret

; conf_set_bool: a CONF_BOOL setting's value, stored as a byte (0 or 1).
;   in:  SI = the value, BX = the setting's record
;   out: CF clear when stored; CF set with SI = a message and DI = the value when it is not a boolean
conf_set_bool:
        push ax
        push di
        call conf_bool
        jc .bad
        mov di, [bx + conf_key_t.store]
        mov [di], al
        pop di
        pop ax
        clc
        ret
.bad:   pop di
        pop ax
        mov di, si
        mov si, conf_msg_not_bool
        stc
        ret

; conf_set_colour: a CONF_COLOUR setting's value, stored as a dword (00RRGGBBh).
;   in:  SI = the value, BX = the setting's record
;   out: CF clear when stored; CF set with SI = a message and DI = the value when it is not a colour
conf_set_colour:
        push ax
        push dx
        push di
        call conf_colour
        jc .bad
        mov di, [bx + conf_key_t.store]
        mov [di], ax
        mov [di + 2], dx
        pop di
        pop dx
        pop ax
        clc
        ret
.bad:   pop di
        pop dx
        pop ax
        mov di, si
        mov si, conf_msg_not_colour
        stc
        ret

; conf_set_text: a CONF_TEXT setting's value, copied with its zero into the setting's buffer.
;   in:  SI = the value, BX = the setting's record
;   out: CF clear when stored; CF set with SI = a message and DI = the value when it does not fit
conf_set_text:
        push cx
        push di
        call str_len
        mov di, cx                      ; DI = the length
        xor ch, ch
        mov cl, [bx + conf_key_t.size]
        dec cx                          ; CX = the most characters (the zero takes a byte)
        cmp di, cx
        ja .long
        mov di, [bx + conf_key_t.store]
        call str_copy
        pop di
        pop cx
        clc
        ret
.long:  pop di
        pop cx
        mov di, si
        mov si, conf_msg_text_long
        stc
        ret

; conf_int: read an integer: decimal, with a minus sign or not, or hexadecimal after "0x". All of the text must be
; the number.
;   in:  SI = the text
;   out: CF clear and AX = the number; CF set when the text is not one (or does not fit in a word)
conf_int:
        push cx
        push dx
        push di
        push si
        mov di, conf_prefix_hex
        call conf_skip_prefix
        jc .decimal
        call str_len
        test cx, cx
        jz .bad
        cmp cx, CONF_INT_DIGITS
        ja .bad
        call conf_hex                   ; DX:AX = the number, SI past its digits
        jc .bad
        jmp .end
.decimal:
        cmp byte [si], '-'
        je .negative
        call str_parse_uint
        jc .bad
        jmp .end
.negative:
        inc si
        call str_parse_uint
        jc .bad
        cmp ax, CONF_INT_MAX_NEG
        ja .bad
        neg ax
.end:   cmp byte [si], 0                ; nothing may follow the number
        jne .bad
        pop si
        pop di
        pop dx
        pop cx
        clc
        ret
.bad:   pop si
        pop di
        pop dx
        pop cx
        stc
        ret

; conf_bool: read a boolean: true/yes/on/1 or false/no/off/0, in any case.
;   in:  SI = the text
;   out: CF clear and AL = 1 or 0; CF set when the text is none of those
conf_bool:
        push bx
        mov bx, conf_bool_names
        call conf_lookup
        pop bx
        ret

; conf_colour: read a colour, rgb(rrggbb), rgba(rrggbbaa) or 0xAARRGGBB (Hyprland's forms), dropping the alpha.
;   in:  SI = the text
;   out: CF clear and DX:AX = 00RRGGBBh (DL red, AH green, AL blue); CF set when the text is not a colour
conf_colour:
        push cx
        push di
        push si
        mov di, conf_prefix_hex
        call conf_skip_prefix
        jc .not_hex
        mov cx, CONF_RGBA_DIGITS
        call conf_hex                   ; DX:AX = AARRGGBBh
        jc .bad
        xor dh, dh                      ; drop the alpha
        jmp .end
.not_hex:
        mov di, conf_prefix_rgb
        call conf_skip_prefix
        jc .not_rgb
        mov cx, CONF_RGB_DIGITS
        call conf_hex                   ; DX:AX = 00RRGGBBh
        jc .bad
        jmp .close
.not_rgb:
        mov di, conf_prefix_rgba
        call conf_skip_prefix
        jc .bad
        mov cx, CONF_RGBA_DIGITS
        call conf_hex                   ; DX:AX = RRGGBBAAh
        jc .bad
        mov al, ah                      ; shift right a byte: drop the alpha
        mov ah, dl
        mov dl, dh
        xor dh, dh
.close: cmp byte [si], ')'
        jne .bad
        inc si
.end:   cmp byte [si], 0                ; nothing may follow the colour but a gradient's other colours and angle
        je .good
        call conf_gradient
        jc .bad
.good:  pop si
        pop di
        pop cx
        clc
        ret
.bad:   pop si
        pop di
        pop cx
        stc
        ret

; conf_gradient: what may follow a colour in Hyprland's gradients ("rgba(33ccffee) rgba(00ff99ee) 45deg"): more
; colours and an angle, each a word apart by spaces. The screen draws a border in one colour, so the first colour is
; the one kept; the rest is only checked to be colours (a word starting rgb( rgba( or 0x) and one angle, a number
; and "deg", last.
;   in:  SI = the text after the first colour
;   out: CF clear when it is a gradient's remainder; CF set when it is not
conf_gradient:
        push ax
        push di
        push si
        xor ah, ah                      ; AH = 1 once the angle has been read
.word:  call str_skip_spaces
        cmp byte [si], 0
        je .good
        test ah, ah
        jnz .bad                        ; nothing after the angle
        mov di, conf_prefix_hex
        call conf_skip_prefix
        jnc .colour
        mov di, conf_prefix_rgb
        call conf_skip_prefix
        jnc .colour
        mov di, conf_prefix_rgba
        call conf_skip_prefix
        jnc .colour
        call str_parse_uint             ; the angle: digits, then "deg"
        jc .bad
        mov di, conf_suffix_deg
        call conf_skip_prefix
        jc .bad
        mov ah, 1
        jmp .end_word
.colour:
        mov al, [si]                    ; the colour's digits and its ")" up to the next space
        test al, al
        jz .good
        cmp al, ' '
        je .word
        inc si
        jmp .colour
.end_word:
        cmp byte [si], 0
        je .good
        cmp byte [si], ' '
        jne .bad
        jmp .word
.good:  pop si
        pop di
        pop ax
        clc
        ret
.bad:   pop si
        pop di
        pop ax
        stc
        ret

; conf_hex: read exactly CX hexadecimal digits (at most 8) into a 32-bit number.
;   in:  SI = the text, CX = how many digits
;   out: CF clear, DX:AX = the number and SI past the digits; CF set when a digit is missing (SI, DX, AX changed)
conf_hex:
        push bx
        push cx
        xor ax, ax
        xor dx, dx
.digit: mov bl, [si]
        call conf_hex_digit             ; BL = its value
        jc .done
        push cx
        mov cx, CONF_HEX_DIGIT_BITS
.shift: shl ax, 1                       ; DX:AX * 16, a bit at a time (the 8086 shifts by 1 or by CL, one word)
        rcl dx, 1
        loop .shift
        pop cx
        or al, bl
        inc si
        loop .digit
        clc
.done:  pop cx
        pop bx
        ret

; conf_hex_digit: the value of a hexadecimal digit, 0-9, a-f or A-F.
;   in:  BL = the character
;   out: CF clear and BL = its value (0-15); CF set when it is not a digit (BL changed)
conf_hex_digit:
        push ax
        mov al, bl
        call char_lower
        sub al, '0'
        cmp al, 9
        jbe .ok
        sub al, 'a' - '0'
        cmp al, 'f' - 'a'
        ja .bad
        add al, 10
.ok:    mov bl, al
        pop ax
        clc
        ret
.bad:   pop ax
        stc
        ret

; conf_skip_prefix: does the text start with a prefix (ignoring case)? If so, move past it.
;   in:  SI = the text, DI = the prefix (zero-terminated, lower case)
;   out: CF clear and SI past the prefix when it does; CF set and SI unchanged when not
conf_skip_prefix:
        push ax
        push si
        push di
.next:  cmp byte [di], 0
        je .match
        mov al, [si]
        call char_lower
        cmp al, [di]
        jne .differ
        inc si
        inc di
        jmp .next
.match: pop di
        add sp, 2                       ; drop the saved SI: the caller gets SI past the prefix
        pop ax
        clc
        ret
.differ:
        pop di
        pop si
        pop ax
        stc
        ret
