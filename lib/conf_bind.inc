; lib/conf_bind.inc: a configuration file's key bindings ("bind = ALT SHIFT, left, swapwindow, l"), for lib/conf.inc.
;
; Job: split a binding's value into its four fields, at its first three commas, as Hyprland does:
;   MODS        the modifiers held with the key: names (lib/conf_keys.inc) apart by spaces, "_" or "+" ("ALT SHIFT",
;               "CTRL_ALT"), or nothing for a key pressed alone; they become CONF_MOD_* bits
;   KEY         one key's name (RETURN, Q, 1, left, F1): it becomes the keyboard driver's key code
;   dispatcher  what the window manager is to do (exec, killactive, workspace...): any word; the caller checks it
;   argument    the rest of the line, commas and all, or nothing ("bind = ALT, Q, killactive" has none)
; The fields have the spaces round them removed. The result is conf_bind (a conf_bind_t), whose dispatcher and
; argument point into the value they came from.

        section .text

; conf_parse_bind: split a binding's value into conf_bind.
;   in:  SI = the value, variables already put in (it is written to: each comma becomes a zero)
;   out: CF clear and conf_bind filled; CF set with SI = a message and DI = what it is about (or 0) when the binding
;        is wrong
conf_parse_bind:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        call conf_split                 ; DI = the key's field
        jc .fields
        mov bx, di
        xchg si, bx
        call conf_split                 ; DI = the dispatcher's field
        xchg si, bx
        jc .fields
        mov cx, di
        xchg si, cx
        call conf_split                 ; DI = the argument (or an empty string)
        xchg si, cx
        mov dx, di
        call conf_trim
        call conf_parse_mods            ; AL = the modifiers
        jc .failed
        mov [conf_bind + conf_bind_t.mods], al
        mov si, bx
        call conf_trim
        cmp byte [si], 0
        je .no_key
        push bx
        mov bx, conf_key_names
        call conf_lookup                ; AL = the key code
        pop bx
        jc .bad_key
        mov [conf_bind + conf_bind_t.key], al
        mov si, cx
        call conf_trim
        cmp byte [si], 0
        je .no_dispatcher
        mov [conf_bind + conf_bind_t.dispatcher], si
        mov si, dx
        call conf_trim
        mov [conf_bind + conf_bind_t.argument], si
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        clc
        ret
.fields:
        xor di, di
        mov si, conf_msg_bind_fields
        jmp .failed
.no_key:
        xor di, di
        mov si, conf_msg_bind_no_key
        jmp .failed
.bad_key:
        mov di, si
        mov si, conf_msg_bind_key
        jmp .failed
.no_dispatcher:
        xor di, di
        mov si, conf_msg_bind_no_disp
.failed:
        add sp, 4                       ; drop the saved SI and DI: they are the answer
        pop dx
        pop cx
        pop bx
        pop ax
        stc
        ret

; conf_split: end a field at its first comma.
;   in:  SI = the field
;   out: CF clear and DI = the text after the comma (which is now a zero) when there is one; CF set and DI = the
;        field's terminating zero when there is none
conf_split:
        push ax
        mov di, si
.next:  mov al, [di]
        test al, al
        jz .none
        cmp al, ','
        je .comma
        inc di
        jmp .next
.comma: mov byte [di], 0
        inc di
        pop ax
        clc
        ret
.none:  pop ax
        stc
        ret

; conf_parse_mods: the modifier bits named by a binding's MODS field.
;   in:  SI = the field (trimmed; empty means no modifier)
;   out: CF clear and AL = the CONF_MOD_* bits; CF set with SI = a message and DI = the word (in conf_word) when a
;        name is not a modifier
conf_parse_mods:
        push bx
        push cx
        push dx
        push si
        push di
        xor dl, dl                      ; DL = the bits so far
.word:  mov al, [si]
        test al, al
        jz .end
        call conf_mod_separator
        jnc .skip
        mov di, conf_word               ; copy the word, as much as fits
        xor cx, cx
.char:  mov al, [si]
        test al, al
        jz .copied
        call conf_mod_separator
        jnc .copied
        inc si
        cmp cx, CONF_NAME_MAX
        jae .char
        mov [di], al
        inc di
        inc cx
        jmp .char
.copied:
        mov byte [di], 0
        push si
        mov si, conf_word
        mov bx, conf_mod_names
        call conf_lookup                ; AL = its bits
        pop si
        jc .unknown
        or dl, al
        jmp .word
.skip:  inc si
        jmp .word
.end:   mov al, dl
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        clc
        ret
.unknown:
        mov di, conf_word
        mov si, conf_msg_bind_mod
        add sp, 4                       ; drop the saved SI and DI: they are the answer
        pop dx
        pop cx
        pop bx
        stc
        ret

; conf_mod_separator: does a character separate two modifiers (a space, "_" or "+")?
;   in:  AL = the character
;   out: CF clear when it does; CF set when not
conf_mod_separator:
        cmp al, ' '
        je .yes
        cmp al, '_'
        je .yes
        cmp al, '+'
        je .yes
        stc
        ret
.yes:   clc
        ret
