; lib/string.inc: small string routines for zero-terminated ASCII strings.
;
; Job: the text handling the kernel and programs need: length, skipping spaces, comparing a word with a name
; (ignoring case), comparing two strings ignoring case, copying, reading a number. A WORD here is a run of characters
; up to a space or the end of the string. Shared by
; the kernel and by programs: nothing here touches hardware or kernel state.

        section .text

; str_len: the length of a zero-terminated string.
;   in:  DS:SI = the string
;   out: CX = its length (not counting the zero)
str_len:
        push si
        xor cx, cx
.next:  cmp byte [si], 0
        je .done
        inc si
        inc cx
        jmp .next
.done:  pop si
        ret

; str_skip_spaces: move past spaces.
;   in:  DS:SI = a string
;   out: SI = its first character that is not a space (maybe the terminating zero)
str_skip_spaces:
.next:  cmp byte [si], ' '
        jne .done
        inc si
        jmp .next
.done:  ret

; str_match_word: does the word at DS:SI equal the name at DS:DI, ignoring case?
;   in:  DS:SI = the text (its word ends at a space or zero), DS:DI = the name (zero-terminated, lower case)
;   out: CF clear and SI moved past the word when they match; CF set and SI unchanged when not
str_match_word:
        push ax
        push si
        push di
.next:  mov al, [si]
        call char_lower
        cmp byte [di], 0
        je .name_end
        cmp al, [di]
        jne .differ
        inc si
        inc di
        jmp .next
.name_end:
        cmp al, ' '                     ; the name is used up: the word must end here too
        je .match
        test al, al
        jz .match
.differ:
        pop di
        pop si
        pop ax
        stc
        ret
.match: pop di
        add sp, 2                       ; drop the saved SI: the caller gets SI past the word
        pop ax
        clc
        ret

; str_equal_nocase: are two zero-terminated strings the same, ignoring the case of letters (as FAT compares names)?
;   in:  DS:SI = one string, DS:DI = the other
;   out: CF clear when they are the same; CF set when not
str_equal_nocase:
        push ax
        push bx
        push si
        push di
.next:  mov al, [di]
        call char_lower
        mov bl, al
        lodsb
        call char_lower
        cmp al, bl
        jne .differ
        inc di
        test al, al
        jnz .next
        clc
        jmp .done
.differ:
        stc
.done:  pop di
        pop si
        pop bx
        pop ax
        ret

; str_copy: copy a zero-terminated string, at most CX characters, and always end the copy with a zero.
;   in:  DS:SI = from, ES:DI = to (room for CX + 1 bytes), CX = the most characters to copy
;   out: CX = the characters copied
str_copy:
        push ax
        push si
        push di
        push bx
        xor bx, bx
.next:  cmp bx, cx
        jae .done
        lodsb
        test al, al
        jz .done
        stosb
        inc bx
        jmp .next
.done:  mov byte [es:di], 0
        mov cx, bx
        pop bx
        pop di
        pop si
        pop ax
        ret

; char_lower: an upper-case letter to lower case; anything else unchanged.
;   in:  AL = a character
;   out: AL = the character in lower case
char_lower:
        cmp al, 'A'
        jb .done
        cmp al, 'Z'
        ja .done
        add al, 'a' - 'A'
.done:  ret

; char_upper: a lower-case letter to upper case; anything else unchanged.
;   in:  AL = a character
;   out: AL = the character in upper case
char_upper:
        cmp al, 'a'
        jb .done
        cmp al, 'z'
        ja .done
        sub al, 'a' - 'A'
.done:  ret

; str_parse_uint: read an unsigned decimal number from the start of a string.
;   in:  DS:SI = the string
;   out: CF clear, AX = the number and SI past its digits; or CF set (AX changed, SI unchanged) when the string does
;        not start with a digit or the number is above 65535
str_parse_uint:
        push bx
        push cx
        push dx
        push si
        xor ax, ax
        mov bx, 10
        mov cl, [si]
        sub cl, '0'
        cmp cl, 9
        ja .bad                         ; not a digit (a character below '0' wrapped round to above 9)
.digit: mov cl, [si]
        sub cl, '0'
        cmp cl, 9
        ja .done
        mul bx                          ; DX:AX = the number so far * 10
        test dx, dx
        jnz .bad
        xor ch, ch
        add ax, cx
        jc .bad
        inc si
        jmp .digit
.done:  pop dx                          ; drop the saved SI: the caller gets SI past the digits
        pop dx
        pop cx
        pop bx
        clc
        ret
.bad:   pop si
        pop dx
        pop cx
        pop bx
        stc
        ret
