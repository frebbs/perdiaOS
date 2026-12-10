; user/sh/quote.inc: quotes and here-documents.
;
; Job: let a word hold the characters the shell would otherwise read as syntax, and let a command read text typed
; in the line's place, as UNIX shells do:
;   'text'    every character inside single quotes is kept as it is, "$?" too
;   "text"    the same, but "$?" is still replaced by the last status
;   cmd << WORD   the lines typed next, up to one that is WORD alone, are the command's standard input; they are
;                 kept in /tmp/h, and the line is rewritten to "cmd </tmp/h" (the text is not expanded, and one
;                 here-document is read for a line; /etc/rc has none: a script cannot answer a prompt)
; How: sh_expand (user/sh/exec.inc) takes the quote characters out of a line and, for each space, "|", "<", ">",
; "&", quote or "$" it finds between them, writes a code from 1 to 8 (its place in sh_specials) in the character's
; place: the rest of the shell, which looks for those characters to split a line, redirect and join commands, then
; passes them by. A program's words (sh_split), a built-in command's arguments (sh_builtin) and a redirection's file
; name give the characters back with sh_unprotect, just before they are used. A quote without its mate is an error
; ("sh: syntax error: unterminated quote"). An empty pair of quotes leaves no word.

SH_SPECIALS_COUNT   equ 8               ; the characters sh_specials lists
SH_HERE_WORD_MAX    equ 32              ; a here-document's end word, its zero included

        section .rodata
sh_specials         db ' |<>&', "'", '"$'
sh_here_prompt      db "> ", 0
sh_here_path        db "/tmp/h", 0
sh_here_redirect    db "</tmp/h", 0
sh_msg_quote        db "sh: syntax error: unterminated quote", 13, 10, 0
sh_msg_here_rc      db "sh: a here-document needs a terminal", 13, 10, 0
sh_msg_here_long    db "sh: the line is too long for a here-document", 13, 10, 0

        section .bss
sh_here_word        resb SH_HERE_WORD_MAX
sh_here_buf         resb SH_LINE_MAX + 2
sh_here_fd          resw 1
sh_here_len         resw 1              ; the bytes of the line just read
sh_here_line        resw 1              ; the line as given
sh_here_end         resw 1              ; the line's rest, after the end word
sh_in_rc            resb 1              ; 1 while /etc/rc runs

        section .text

; sh_protect_char: the code of a special character, or the character itself.
;   in:  AL = a character
;   out: AL = 1 to SH_SPECIALS_COUNT when it is one of sh_specials, else unchanged
sh_protect_char:
        push bx
        push cx
        mov bx, sh_specials
        mov cx, SH_SPECIALS_COUNT
.look:  cmp al, [bx]
        je .found
        inc bx
        loop .look
        jmp .done
.found: mov al, SH_SPECIALS_COUNT + 1
        sub al, cl
.done:  pop cx
        pop bx
        ret

; sh_unprotect: give back the characters sh_protect_char hid, in place.
;   in:  SI = a zero-terminated string
;   out: nothing; every register is kept
sh_unprotect:
        push ax
        push bx
        push si
.next:  mov al, [si]
        test al, al
        jz .done
        cmp al, SH_SPECIALS_COUNT
        ja .step
        xor ah, ah
        mov bx, ax
        mov al, [sh_specials + bx - 1]
        mov [si], al
.step:  inc si
        jmp .next
.done:  pop si
        pop bx
        pop ax
        ret

; sh_unprotect_args: give back the quoted characters of a built-in command's arguments, except for ifexists,
; whose command line is read again by the shell (user/sh/rc.inc).
;   in:  BX = the command's table entry, SI = its arguments
;   out: nothing; every register is kept
sh_unprotect_args:
        cmp word [bx + command.handler], sh_ifexists
        je .keep
        call sh_unprotect
.keep:  ret

; sh_here_equal: is the line just read the end word?
;   in:  sh_here_buf (the newline taken off), sh_here_word
;   out: ZF set when they are the same; AX, SI, DI changed
sh_here_equal:
        mov si, sh_here_buf
        mov di, sh_here_word
.next:  mov al, [si]
        cmp al, [di]
        jne .no
        inc si
        inc di
        test al, al
        jnz .next
.no:    ret

; sh_heredoc: if the line has "<< WORD", read the text up to WORD into /tmp/h and rewrite the line to read it
; ("<</tmp/h"), in sh_line.
;   in:  SI = the line (not sh_line itself)
;   out: SI = the line to run; CF set when it is not to run (said; sh_status = EXIT_SYNTAX); other registers kept
sh_heredoc:
        push ax
        push bx
        push cx
        push dx
        push di
        mov [sh_here_line], si
        mov bx, si
.find:  mov al, [bx]
        test al, al
        jz .none
        cmp al, '<'
        jne .step
        cmp byte [bx + 1], '<'
        je .found
.step:  inc bx
        jmp .find
.none:  clc
        jmp .out
.found: mov di, bx                      ; DI = past the "<<" and the spaces after it
        add di, 2
.space: cmp byte [di], ' '
        jne .word
        inc di
        jmp .space
.word:  mov dx, sh_here_word            ; the end word, up to a space or a sign
.take:  mov al, [di]
        test al, al
        jz .taken
        cmp al, ' '
        je .taken
        cmp al, '|'
        je .taken
        cmp al, '<'
        je .taken
        cmp al, '>'
        je .taken
        cmp dx, sh_here_word + SH_HERE_WORD_MAX - 1
        jae .skip
        push bx
        mov bx, dx
        mov [bx], al
        pop bx
        inc dx
.skip:  inc di
        jmp .take
.taken: push bx
        mov bx, dx
        mov byte [bx], 0
        pop bx
        mov [sh_here_end], di
        cmp dx, sh_here_word
        jne .named
        mov si, sh_msg_redirect
        jmp .refuse
.named: cmp byte [sh_in_rc], 0
        je .open
        mov si, sh_msg_here_rc
        jmp .refuse
.open:  push bx
        mov bx, sh_here_path
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        pop bx
        jc .failed
        mov [sh_here_fd], ax
.read:  push bx
        mov si, sh_here_prompt
        call puts
        mov bx, STDIN
        mov cx, sh_here_buf
        mov dx, SH_LINE_MAX
        call read                       ; AX = the bytes, the newline last
        pop bx
        jc .abort                       ; Ctrl+C
        test ax, ax
        jz .closed                      ; end of input
        mov [sh_here_len], ax
        mov di, ax
        mov byte [sh_here_buf + di], 0
        cmp byte [sh_here_buf + di - 1], 10
        jne .cmp
        mov byte [sh_here_buf + di - 1], 0
.cmp:   call sh_here_equal
        je .closed
        mov di, [sh_here_len]
        mov byte [sh_here_buf + di - 1], 10     ; the text keeps its newline
        push bx
        mov bx, [sh_here_fd]
        mov cx, sh_here_buf
        mov dx, di
        call write
        pop bx
        jmp .read
.abort: mov bx, [sh_here_fd]
        call close
        mov byte [sh_status], EXIT_SYNTAX
        stc
        jmp .out
.closed:
        push bx
        mov bx, [sh_here_fd]
        call close
        pop bx
        mov di, sh_line                 ; the new line: what came before, "</tmp/h", what came after
        mov si, [sh_here_line]
        mov cx, bx
        sub cx, si
        cmp cx, SH_LINE_MAX - 8
        ja .long
        rep movsb
        mov si, sh_here_redirect
        mov cx, 7
        rep movsb
        mov si, [sh_here_end]
        mov cx, sh_line + SH_LINE_MAX
        sub cx, di
.tail:  lodsb
        test al, al
        jz .copied
        jcxz .toolong
        stosb
        dec cx
        jmp .tail
.copied:
        stosb
        mov si, sh_line
        clc
        jmp .out
.toolong:
.long:  mov si, sh_msg_here_long
        jmp .refuse
.failed:
        mov di, sh_name                 ; "sh: /tmp/h: <the error>"
        mov si, sh_here_path
        call complain
        mov byte [sh_status], EXIT_REDIRECT
        stc
        jmp .out
.refuse:
        call puts
        mov byte [sh_status], EXIT_SYNTAX
        stc
.out:   pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret
