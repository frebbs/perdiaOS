; lib/conf_vars.inc: a configuration file's variables ("$mod = ALT"), for lib/conf.inc.
;
; Job: keep the variables a configuration file sets and put their values in where a later value names them, as
; Hyprland does: after "$mod = ALT", the value "$mod SHIFT, left" reads "ALT SHIFT, left". A variable's name is
; letters, digits and "_" after the "$" (names are compared ignoring case); a "$" not followed by such a name stays
; as it is. A variable may be set again, and a variable's value may use variables set before it. The variables are
; kept in conf_vars (lib/conf.inc), CONF_VARS_MAX of them, and forgotten when the next file is read.

        section .text

; conf_set_var: set a variable (a "$name = value" line).
;   in:  SI = the name, after its "$"; DI = the value, before its variables are put in
;   out: CF clear when it is set; CF set with SI = a message and DI = what it is about when it cannot be
conf_set_var:
        push ax
        push bx
        push cx
        push si
        push di
        call str_len
        test cx, cx
        jz .bad_name
        cmp cx, CONF_NAME_MAX
        ja .bad_name
        mov bx, si
.check: mov al, [bx]
        test al, al
        jz .checked
        call conf_name_char
        jc .bad_name
        inc bx
        jmp .check
.checked:
        push si
        mov si, di
        call conf_expand                ; conf_value = the value
        pop ax                          ; (POP leaves CF as it is)
        jc .failed
        mov si, ax
        push si
        mov si, conf_value
        call str_len
        pop si
        cmp cx, CONF_VAR_VALUE_MAX
        ja .long
        call conf_find_var              ; BX = the variable, when it is set already
        jnc .store
        mov al, [conf_var_count]
        cmp al, CONF_VARS_MAX
        jae .full
        inc byte [conf_var_count]
        mov ah, conf_var_t_size
        mul ah
        add ax, conf_vars
        mov bx, ax                      ; BX = a new variable
        lea di, [bx + conf_var_t.name]
        mov cx, CONF_NAME_MAX
        call str_copy
.store: mov si, conf_value
        lea di, [bx + conf_var_t.value]
        mov cx, CONF_VAR_VALUE_MAX
        call str_copy
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        clc
        ret
.bad_name:
        lea di, [si - 1]                ; the name with its "$"
        mov si, conf_msg_var_name
        jmp .failed
.long:  lea di, [si - 1]
        mov si, conf_msg_value_long
        jmp .failed
.full:  lea di, [si - 1]
        mov si, conf_msg_var_count
.failed:
        add sp, 4                       ; drop the saved SI and DI: they are the answer
        pop cx
        pop bx
        pop ax
        stc
        ret

; conf_find_var: find a variable by its name.
;   in:  SI = the name (without "$")
;   out: CF clear and BX = the variable (a conf_var_t) when it is set; CF set when not (BX changed)
conf_find_var:
        push cx
        push di
        mov cl, [conf_var_count]
        xor ch, ch
        mov bx, conf_vars
        jcxz .none
.next:  lea di, [bx + conf_var_t.name]
        call str_equal_nocase
        jnc .found
        add bx, conf_var_t_size
        loop .next
.none:  stc
        jmp .done
.found: clc
.done:  pop di
        pop cx
        ret

; conf_expand: copy a value into conf_value, putting in the value of each variable it names.
;   in:  SI = the value
;   out: CF clear and conf_value = the value; CF set with SI = a message and DI = what it is about when a variable
;        is not set or the result is longer than CONF_VALUE_MAX
conf_expand:
        push ax
        push bx
        push cx
        push si
        push di
        mov di, conf_value
.next:  lodsb
        test al, al
        jz .end
        cmp al, '$'
        jne .put
        mov al, [si]
        call conf_name_char
        mov al, '$'
        jc .put                         ; "$" and no name: it stays
        call conf_read_var_name         ; conf_word = "$name"; SI past it; CF: too long
        jc .unknown
        push si
        mov si, conf_word + 1
        call conf_find_var              ; BX = the variable
        pop si
        jc .unknown
        push si
        lea si, [bx + conf_var_t.value]
.copy:  lodsb
        test al, al
        jz .copied
        cmp di, conf_value + CONF_VALUE_MAX
        jae .long_pop
        stosb
        jmp .copy
.copied:
        pop si
        jmp .next
.put:   cmp di, conf_value + CONF_VALUE_MAX
        jae .long
        stosb
        jmp .next
.end:   mov byte [di], 0
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        clc
        ret
.unknown:
        mov di, conf_word
        mov si, conf_msg_unknown_var
        jmp .failed
.long_pop:
        pop si
.long:  xor di, di
        mov si, conf_msg_value_long
.failed:
        add sp, 4                       ; drop the saved SI and DI: they are the answer
        pop cx
        pop bx
        pop ax
        stc
        ret

; conf_read_var_name: copy "$" and the variable name at SI into conf_word.
;   in:  SI = the name (just after its "$"; it starts with a name character)
;   out: SI past the name; conf_word = "$name" (cut short when too long); CF set when it is longer than
;        CONF_NAME_MAX
conf_read_var_name:
        push ax
        push cx
        push di
        mov di, conf_word
        mov byte [di], '$'
        inc di
        xor cx, cx
.next:  mov al, [si]
        call conf_name_char
        jc .end
        inc si
        inc cx
        cmp cx, CONF_NAME_MAX
        ja .next                        ; too long: read on, keep nothing more
        mov [di], al
        inc di
        jmp .next
.end:   mov byte [di], 0
        cmp cx, CONF_NAME_MAX + 1       ; CF set when CX is at most CONF_NAME_MAX...
        cmc                             ; ...so set when it is more
        pop di
        pop cx
        pop ax
        ret

; conf_name_char: can a character be part of a variable's name (a letter, a digit or "_")?
;   in:  AL = the character
;   out: CF clear when it can; CF set when not
conf_name_char:
        push ax
        cmp al, '_'
        je .yes
        cmp al, '0'
        jb .no
        cmp al, '9'
        jbe .yes
        call char_lower
        cmp al, 'a'
        jb .no
        cmp al, 'z'
        ja .no
.yes:   pop ax
        clc
        ret
.no:    pop ax
        stc
        ret
