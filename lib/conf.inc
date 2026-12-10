; lib/conf.inc: a reader for configuration files in the style of Hyprland's hyprland.conf.
;
; Job: read a configuration file's text, line by line, and tell the caller each SETTING, each key BINDING and each
; ERROR it finds, through a routine the caller gives (the CALLBACK). The syntax is Hyprland's (docs/CONFIG.md):
;
;   # a comment, to the end of the line ("##" is a "#" that does not start one)
;   $mod = ALT                          a variable: "$mod" in a later value is replaced by "ALT"
;   general {                           a section: the settings inside it are named "general:..."
;       gaps_in = 4                     the setting "general:gaps_in", value "4"
;       col.active_border = rgb(33ccff)
;   }
;   decoration:rounding = 3             a setting named in full, outside any section
;   animations { enabled = true }       a section on one line
;   bind = $mod SHIFT, left, swapwindow, l     a key binding: modifiers, key, dispatcher, argument
;
; Sections nest ("a { b { c = 1 } }" is "a:b:c"); "{" and "}" are always section marks, never part of a value. Names
; and values have the spaces round them removed. Each setting reaches the callback as two strings, its full name and
; its value with the variables put in; the callback decides what the setting means (lib/conf_values.inc converts
; values and stores the settings a key table lists). A "bind" line is split here into its fields, the modifiers and
; the key turned into the keyboard driver's bits and key code (lib/conf_keys.inc). A line that is wrong is reported
; with its number and a message, and reading goes on with the next line, as Hyprland goes on past a bad line.
;
; THE CALLBACK is called with DX = the line's number and AL = what was found:
;   CONF_SETTING  SI = the full name ("general:gaps_in"), DI = the value
;   CONF_BIND     SI = a conf_bind_t: the modifiers (CONF_MOD_* bits), the key code, the dispatcher and the argument
;                 (empty when there is none)
;   CONF_ERROR    SI = the message, DI = what it is about (a name, a word, the line), or 0
; For a setting or a binding it returns CF clear to accept it, or CF set with SI = a message and DI = what it is
; about (or 0) to reject it: the parser reports that as the line's error. It may change AX, BX, CX and DX; the
; strings it is given last only until it returns. Nothing here keeps a pointer into the caller's text, so the text
; is only read.
;
; The reader's state (the open sections, the variables, the current line) is in this file's .bss: one file is read
; at a time. Limits: CONF_LINE_MAX characters a line, CONF_KEY_MAX a full name, CONF_DEPTH_MAX sections inside each
; other, CONF_VARS_MAX variables of CONF_NAME_MAX characters and values of CONF_VAR_VALUE_MAX; beyond them a line
; gets an error. Pure: no hardware and no kernel state, so the kernel and programs can both include it (with
; lib/string.inc, which it uses).

%include "lib/conf_keys.inc"
%include "lib/conf_values.inc"

CONF_SETTING        equ 0               ; what the callback is told about (AL)
CONF_BIND           equ 1
CONF_ERROR          equ 2
CONF_LINE_MAX       equ 159             ; characters kept of a line (comments removed)
CONF_KEY_MAX        equ 63              ; characters of a full name, sections and all
CONF_VALUE_MAX      equ 127             ; characters of a value once its variables are put in
CONF_DEPTH_MAX      equ 4               ; sections inside each other
CONF_VARS_MAX       equ 16
CONF_NAME_MAX       equ 15              ; characters of a variable's name (and of a modifier's)
CONF_VAR_VALUE_MAX  equ 63
CONF_TAB            equ 9
CONF_LF             equ 10
CONF_CR             equ 13
CONF_SAVE_SIZE      equ 3 + CONF_DEPTH_MAX + CONF_KEY_MAX + 1   ; conf_enter's save area: line, depth, marks, sections
CONF_READ_COMMENT   equ 0x01            ; conf_read_line's state: inside a comment,
CONF_READ_LONG      equ 0x02            ; the line was too long

; A key binding, as the callback gets it.
struc conf_bind_t
.mods:          resb 1                  ; CONF_MOD_* bits
.key:           resb 1                  ; the key code (the keyboard driver's: a set-1 make code)
.dispatcher:    resw 1                  ; the dispatcher's name ("exec")
.argument:      resw 1                  ; its argument ("terminal"), or an empty string
endstruc

; A variable ($name = value).
struc conf_var_t
.name:          resb CONF_NAME_MAX + 1
.value:         resb CONF_VAR_VALUE_MAX + 1
endstruc

        section .rodata
conf_bind_word          db "bind", 0
conf_bindm_word         db "bindm", 0
conf_msg_line_long      db "line too long", 0
conf_msg_no_equals      db "expected 'name = value', 'name {' or '}'", 0
conf_msg_no_name        db "nothing before '='", 0
conf_msg_close          db "'}' with no section open", 0
conf_msg_open           db "section not closed with '}'", 0
conf_msg_section_name   db "bad section name", 0
conf_msg_deep           db "sections nested too deep", 0
conf_msg_name_long      db "name too long", 0
conf_msg_unknown_var    db "no such variable", 0
conf_msg_var_name       db "bad variable name", 0
conf_msg_var_count      db "too many variables", 0
conf_msg_value_long     db "value too long", 0
conf_msg_bind_fields    db "bind needs MODS, KEY, dispatcher[, argument]", 0
conf_msg_bind_mod       db "unknown modifier", 0
conf_msg_bind_key       db "unknown key", 0
conf_msg_bind_no_key    db "bind has no key", 0
conf_msg_bind_no_disp   db "bind has no dispatcher", 0

        section .bss
conf_callback       resw 1
conf_line_no        resw 1
conf_errors         resw 1
conf_depth          resb 1              ; sections open
conf_var_count      resb 1
conf_marks          resb CONF_DEPTH_MAX ; for each open section, the length of conf_section before it
conf_section        resb CONF_KEY_MAX + 1   ; the open sections' names, "general" or "a:b"
conf_line           resb CONF_LINE_MAX + 1
conf_key            resb CONF_KEY_MAX + 1   ; a setting's full name
conf_value          resb CONF_VALUE_MAX + 1 ; a value with its variables put in
conf_word           resb CONF_NAME_MAX + 2  ; a variable's name with its "$", or a modifier
conf_bind           resb conf_bind_t_size
conf_vars           resb CONF_VARS_MAX * conf_var_t_size

        section .text

; conf_parse: read a configuration file's text and report each setting, binding and error to the callback.
;   in:  SI = the text (it ends at its first zero byte), BX = the callback (see the top of this file)
;   out: AX = the number of errors reported; CF set when there was at least one
conf_parse:
        push si
        call conf_begin
.line:  cmp byte [si], 0
        je .end
        call conf_feed                  ; SI = the next line
        jmp .line
.end:   call conf_end
        pop si
        ret

; conf_begin: start reading a file: no section open, no variable, no error yet. A caller that holds the file itself
; (the window server reads a line at a time, user/wm/config.inc) calls this, conf_feed for each line and conf_end.
;   in:  BX = the callback (see the top of this file)
;   out: nothing
conf_begin:
        push ax
        mov [conf_callback], bx
        xor ax, ax
        mov [conf_errors], ax
        mov [conf_var_count], al
        call conf_reset_file
        pop ax
        ret

; conf_reset_file: the state that belongs to one file: its line number and its open sections (the variables and the
; errors are kept: a file read in another's place sees the first one's variables).
;   in:  nothing
;   out: nothing
conf_reset_file:
        push ax
        xor ax, ax
        mov [conf_line_no], ax
        mov [conf_depth], al
        mov [conf_section], al
        pop ax
        ret

; conf_feed: act on one line of the file: take it from the text (up to its line feed or its zero), count it, and
; report what it holds.
;   in:  SI = the line (a zero ends the text: a text of one line needs no line feed)
;   out: SI = the next line (or the text's zero)
conf_feed:
        push di
        inc word [conf_line_no]
        call conf_read_line             ; SI = the next line
        jnc .parse
        push si
        mov si, conf_msg_line_long
        xor di, di
        call conf_error
        pop si
        pop di
        ret
.parse: call conf_do_line
        pop di
        ret

; conf_end: finish a file: a section still open is an error.
;   in:  nothing
;   out: AX = the number of errors reported so far; CF set when there was at least one
conf_end:
        push di
        push si
        cmp byte [conf_depth], 0
        je .done
        mov si, conf_msg_open
        mov di, conf_section
        call conf_error
.done:  mov ax, [conf_errors]
        pop si
        pop di
        cmp ax, 1                       ; CF set when AX is 0...
        cmc                             ; ...and so set when it is not
        ret

; conf_enter: start a second file in the place of a line of the first (Hyprland's "source"): the first file's line
; number and open sections are put aside in a save area, and the new file starts with none; the variables and the
; errors go on.
;   in:  DI = a save area of CONF_SAVE_SIZE bytes
;   out: nothing
conf_enter:
        push ax
        push cx
        push si
        push di
        mov ax, [conf_line_no]
        mov [di], ax
        mov al, [conf_depth]
        mov [di + 2], al
        mov si, conf_marks
        add di, 3
        mov cx, CONF_DEPTH_MAX + CONF_KEY_MAX + 1
        rep movsb                       ; the marks and the sections' names (they follow each other)
        call conf_reset_file
        pop di
        pop si
        pop cx
        pop ax
        ret

; conf_leave: finish the second file (a section it left open is an error) and take the first one's state back.
;   in:  SI = the save area conf_enter filled
;   out: AX = the number of errors reported so far; CF set when there was at least one
conf_leave:
        push cx
        push di
        push si
        call conf_end
        pop si
        push ax
        mov ax, [si]
        mov [conf_line_no], ax
        mov al, [si + 2]
        mov [conf_depth], al
        mov di, conf_marks
        add si, 3
        mov cx, CONF_DEPTH_MAX + CONF_KEY_MAX + 1
        rep movsb
        pop ax
        pop di
        pop cx
        cmp ax, 1
        cmc
        ret

; conf_read_line: copy one line into conf_line without its comment, its CR, or its line end; tabs become spaces.
;   in:  SI = the line
;   out: SI = the next line (or the text's zero); CF set when the line was longer than CONF_LINE_MAX (its start is
;        kept)
conf_read_line:
        push ax
        push cx
        push di
        mov di, conf_line
        xor cx, cx
        xor ah, ah                      ; CONF_READ_* bits
.next:  lodsb
        test al, al
        jz .text_end
        cmp al, CONF_LF
        je .end
        test ah, CONF_READ_COMMENT
        jnz .next
        cmp al, CONF_CR
        je .next
        cmp al, CONF_TAB
        jne .not_tab
        mov al, ' '
.not_tab:
        cmp al, '#'
        jne .put
        cmp byte [si], '#'
        jne .comment
        inc si                          ; "##" is one "#"
        jmp .put
.comment:
        or ah, CONF_READ_COMMENT
        jmp .next
.put:   cmp cx, CONF_LINE_MAX
        jae .long
        stosb
        inc cx
        jmp .next
.long:  or ah, CONF_READ_LONG
        jmp .next
.text_end:
        dec si                          ; stay on the zero: the text ends here
.end:   mov byte [di], 0
        test ah, CONF_READ_LONG
        jz .fits
        stc
        jmp .done
.fits:  clc
.done:  pop di
        pop cx
        pop ax
        ret

; conf_do_line: act on conf_line: it is cut at each "{" and "}"; the text before a "{" names a section, any other
; piece is a statement, and a "}" closes a section.
;   in:  conf_line = the line
;   out: nothing
conf_do_line:
        push ax
        push bx
        push si
        mov bx, conf_line
.piece: mov si, bx
.scan:  mov al, [bx]
        test al, al
        jz .cut
        cmp al, '{'
        je .cut
        cmp al, '}'
        je .cut
        inc bx
        jmp .scan
.cut:   mov byte [bx], 0                ; AL = what ended the piece
        call conf_trim
        cmp al, '{'
        jne .not_open
        call conf_open
        jmp .after
.not_open:
        cmp byte [si], 0
        je .empty
        call conf_statement
.empty: test al, al
        jz .done                        ; the line's end
        call conf_close
.after: inc bx
        jmp .piece
.done:  pop si
        pop bx
        pop ax
        ret

; conf_trim: remove the spaces round a string: move past those in front, and end the string before those behind.
;   in:  SI = the string (which may be written to)
;   out: SI = its first character that is not a space
conf_trim:
        push bx
        push cx
        call str_skip_spaces
        call str_len
        jcxz .done
        mov bx, si
        add bx, cx
.back:  cmp byte [bx - 1], ' '          ; (the first character is not a space: this stops there)
        jne .cut
        dec bx
        jmp .back
.cut:   mov byte [bx], 0
.done:  pop cx
        pop bx
        ret

; conf_open: open a section: its name is added to conf_section. A name that is empty or holds a space or "=" is
; reported, and the section is opened all the same, so that the "}" meant for it does not close another.
;   in:  SI = the name (trimmed)
;   out: nothing (an error is reported when the name is wrong, too long, or too deep)
conf_open:
        push ax
        push bx
        push cx
        push si
        push di
        mov di, si
        cmp byte [si], 0
        je .bad_name
.check: mov al, [di]
        test al, al
        jz .checked
        cmp al, ' '
        je .bad_name
        cmp al, '='
        je .bad_name
        inc di
        jmp .check
.checked:
        mov di, si                      ; DI = the name, for the messages
        cmp byte [conf_depth], CONF_DEPTH_MAX
        jae .deep
        push si
        mov si, conf_section
        call str_len                    ; CX = the open sections' length
        pop si
        mov ax, cx
        call str_len                    ; CX = the name's length
        add cx, ax
        test ax, ax
        jz .fits
        inc cx                          ; the ":" between them
.fits:  cmp cx, CONF_KEY_MAX
        ja .long
        mov bl, [conf_depth]
        xor bh, bh
        mov [conf_marks + bx], al
        inc byte [conf_depth]
        mov di, conf_section
        add di, ax
        test ax, ax
        jz .copy
        mov byte [di], ':'
        inc di
.copy:  mov cx, CONF_KEY_MAX
        call str_copy
        jmp .done
.bad_name:
        push si                         ; report it, and open the section all the same, so that its "}" closes it
        mov di, si
        mov si, conf_msg_section_name
        call conf_error
        pop si
        jmp .checked
.deep:  mov si, conf_msg_deep
        jmp .error
.long:  mov si, conf_msg_name_long
.error: call conf_error
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; conf_close: close the innermost open section ("}").
;   in:  nothing
;   out: nothing (an error is reported when no section is open)
conf_close:
        push bx
        push si
        push di
        cmp byte [conf_depth], 0
        je .none
        dec byte [conf_depth]
        mov bl, [conf_depth]
        xor bh, bh
        mov bl, [conf_marks + bx]
        mov byte [conf_section + bx], 0
        jmp .done
.none:  mov si, conf_msg_close
        xor di, di
        call conf_error
.done:  pop di
        pop si
        pop bx
        ret

; conf_statement: act on one statement: "$name = value" sets a variable, "bind = ..." is a key binding, anything
; else "name = value" is a setting; each goes to the callback, or gives an error.
;   in:  SI = the statement (trimmed, not empty; it may be written to)
;   out: nothing
conf_statement:
        push ax
        push si
        push di
        mov di, si
.find:  mov al, [di]
        test al, al
        jz .no_equals
        cmp al, '='
        je .equals
        inc di
        jmp .find
.no_equals:
        mov di, si
        mov si, conf_msg_no_equals
        jmp .error
.equals:
        mov byte [di], 0
        inc di
        call conf_trim                  ; SI = the name
        xchg si, di
        call conf_trim
        xchg si, di                     ; DI = the value
        cmp byte [si], 0
        je .no_name
        cmp byte [si], '$'
        je .variable
        push si
        mov si, di
        call conf_expand                ; conf_value = the value with its variables put in
        pop ax                          ; (MOV and POP leave CF as it is)
        jc .error
        mov si, ax
        call conf_full_name             ; conf_key = the full name
        jc .error
        mov si, conf_key
        mov di, conf_bind_word
        call str_equal_nocase
        jnc .bind
        mov di, conf_bindm_word         ; Hyprland's "bindm": a bind of a mouse button, written the same way
        call str_equal_nocase
        jnc .bind
        mov di, conf_value
        mov al, CONF_SETTING
        call conf_call
        jc .error
        jmp .done
.bind:  mov si, conf_value
        call conf_parse_bind            ; conf_bind = the binding
        jc .error
        mov si, conf_bind
        mov al, CONF_BIND
        call conf_call
        jc .error
        jmp .done
.variable:
        inc si
        call conf_set_var
        jc .error
        jmp .done
.no_name:
        xor di, di
        mov si, conf_msg_no_name
.error: call conf_error
.done:  pop di
        pop si
        pop ax
        ret

; conf_full_name: a setting's full name: the open sections' names, a ":", and its own.
;   in:  SI = its own name
;   out: CF clear and conf_key = the full name; CF set when it is too long, with SI = a message and DI = the name
conf_full_name:
        push ax
        push cx
        push si
        push di
        mov di, conf_key
        cmp byte [conf_section], 0
        je .own
        push si
        mov si, conf_section
        mov cx, CONF_KEY_MAX
        call str_copy                   ; CX = its length
        pop si
        add di, cx
        mov byte [di], ':'
        inc di
.own:   call str_len
        mov ax, conf_key + CONF_KEY_MAX
        sub ax, di                      ; AX = the room left (-1 when there is none)
        cmp cx, ax
        jg .long
        call str_copy
        pop di
        pop si
        pop cx
        pop ax
        clc
        ret
.long:  pop di
        pop di                          ; DI = the name
        mov si, conf_msg_name_long
        pop cx
        pop ax
        stc
        ret

; conf_error: report an error in the current line to the callback, and count it.
;   in:  SI = the message, DI = what it is about, or 0
;   out: nothing
conf_error:
        push ax
        push si
        push di
        inc word [conf_errors]
        mov al, CONF_ERROR
        call conf_call
        pop di
        pop si
        pop ax
        ret

; conf_call: call the callback with the current line's number, keeping the registers it may change.
;   in:  AL = what was found (CONF_*), SI and DI as the callback wants them
;   out: CF clear (SI and DI kept) when the callback accepted; CF set with SI = a message and DI = what it is about
;        when it rejected
conf_call:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov dx, [conf_line_no]
        call [conf_callback]
        jc .rejected
        pop di
        pop si
        jmp .done
.rejected:
        add sp, 4                       ; drop the saved SI and DI: the callback's are the answer
        stc                             ; (ADD changed CF)
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

%include "lib/conf_vars.inc"
%include "lib/conf_bind.inc"
