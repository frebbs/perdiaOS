; lib/conf_wm_rules.inc: the window manager's rules, moves and animation lines: their text turned into numbers.
;
; Job: read the three kinds of value in a window manager's configuration that are more than one word (docs/CONFIG.md,
; "Rules"), for the two programs that include lib/conf_wm.inc (the window server, which obeys them, and /bin/wmconf,
; which prints what it understood):
;   - a RULE says how a window opens. Its items are Hyprland's: "workspace N" (1-9; "silent" after it leaves the
;     screen as it is), "float" (the window floats over the tiles), "size W H" (a floating window's size in pixels),
;     "center" (a floating window opens in the middle: it does anyway, the word is read for Hyprland's files), and
;     perdiaOS's own "notitle" (a floating window with no title bar: the launcher's). An EXEC RULE is a list of
;     items in brackets before a command, apart by ";" ("[float; size 336 320] launch"); a WINDOW RULE is one item,
;     a comma and "class:NAME" or "title:TEXT" ("windowrule = float, class:calc"). Both are read into conf_wm_rule (a conf_rule_t);
;   - a MOVE is the argument of "moveactive" and "resizeactive": two signed numbers of pixels, "16 0" or "-16 0",
;     read into conf_wm_pair;
;   - an ANIMATION line is Hyprland's "animation = NAME, ONOFF, SPEED": which animation (windows, windowsMove,
;     workspaces, layers, or global for all four), whether it runs, and how long it lasts in tenths of a second
;     ("1.5" is 150 ms); what a file written for Hyprland has after the speed (a curve, a style) is not read.
; Pure: no hardware, no kernel state; it uses lib/conf.inc and lib/string.inc. Included at the end of lib/conf_wm.inc.

CONF_RULE_FLOAT     equ 0x01            ; conf_rule_t.flags: the window floats,
CONF_RULE_CENTER    equ 0x02            ;   in the middle (read; a floating window opens there anyway),
CONF_RULE_NOTITLE   equ 0x04            ;   with no title bar,
CONF_RULE_SIZE      equ 0x08            ;   in the size .w x .h
CONF_MATCH_CLASS     equ 0               ; a window rule matches the window's class ("class:clock": a graphical window's, or a
CONF_MATCH_TITLE    equ 1               ;   terminal window's program), or its title ("title:launch /etc": begins with it)
CONF_WM_ANIM_WINDOWS equ 0              ; the animations: windows open and close,
CONF_WM_ANIM_MOVE   equ 1               ;   tiles glide to their new places ("windowsMove"),
CONF_WM_ANIM_WORKSPACES equ 2           ;   workspaces slide,
CONF_WM_ANIM_LAYERS equ 3               ;   the launcher pops in ("layers", as Hyprland calls what rofi is)
CONF_WM_ANIMS       equ 4               ; ("global": every one of them)
CONF_WM_ANIM_DS     equ 10              ; jiffies in a tenth of a second, an animation speed's unit
CONF_WM_ANIM_MIN    equ 2               ; an animation's shortest and longest duration, in jiffies
CONF_WM_ANIM_MAX    equ 50
CONF_WM_RULE_TEXT_SIZE equ 56           ; a rule printed in one form, its zero included

; A rule, as read: what its items said.
struc conf_rule_t
    .ws         resb 1                  ; the workspace's number, 1-9; 0 when no item names one
    .silent     resb 1                  ; 1: "silent"
    .flags      resb 1                  ; CONF_RULE_*
    .match      resb 1                  ; a window rule: what it matches, CONF_MATCH_* (an exec rule: 0)
    .w          resw 1                  ; "size W H"
    .h          resw 1
endstruc

        section .rodata
conf_wm_msg_rule        db "not a rule (workspace N [silent], float, size W H, center, notitle)", 0
conf_wm_msg_windowrule  db "not a window rule (RULE, class:NAME or title:TEXT)", 0
conf_wm_msg_pair        db "not a move (DX DY)", 0
conf_wm_msg_anim        db "not an animation (NAME, ONOFF, SPEED)", 0
conf_wm_msg_anim_name   db "unknown animation", 0
conf_wm_rule_word       db "windowrule", 0  ; the setting that is a window rule,
conf_wm_anim_word       db "animations:animation", 0    ; and the one that is an animation line,
conf_wm_once_word       db "exec-once", 0               ;   and the one that is a command run when the server starts
conf_wm_word_workspace  db "workspace", 0
conf_wm_word_silent     db "silent", 0
conf_wm_word_float      db "float", 0
conf_wm_word_size       db "size", 0
conf_wm_word_center     db "center", 0
conf_wm_word_notitle    db "notitle", 0
conf_wm_word_class      db "class:", 0
conf_wm_word_title      db "title:", 0
conf_wm_rule_join       db "; ", 0
conf_wm_anim_names:
        CONF_NAME CONF_WM_ANIM_WINDOWS, "windows"
        CONF_NAME CONF_WM_ANIM_MOVE, "windowsMove"
        CONF_NAME CONF_WM_ANIM_WORKSPACES, "workspaces"
        CONF_NAME CONF_WM_ANIM_LAYERS, "layers"
        CONF_NAME CONF_WM_ANIMS, "global"
        db CONF_TABLE_END

        section .bss
        alignb 2
conf_wm_rule            resb conf_rule_t_size   ; the rule read last
conf_wm_pair            resw 2                  ; the move read last: dx, dy

        section .text

; conf_wm_exec_rule: an "exec" bind's rule, Hyprland's "[workspace 3 silent; float]" before the command
; (user/wm/rules.inc obeys it).
;   in:  SI = the command as written
;   out: CF clear, conf_wm_rule = the rule (all zero when there is none), AL = its workspace's number (1-9; 0: none),
;        AH = 1 for "silent", SI = the command after the rule; or CF set with SI = a message and DI = the command
conf_wm_exec_rule:
        push di
        call conf_wm_rule_clear
        call str_skip_spaces
        mov di, si                      ; DI = the command, for a message
        cmp byte [si], '['
        jne .done                       ; no rule
        inc si
.item:  call conf_wm_rule_item
        jc .bad
        cmp byte [si], ';'
        jne .end
        inc si
        jmp .item
.end:   cmp byte [si], ']'
        jne .bad
        inc si
        call str_skip_spaces
.done:  mov al, [conf_wm_rule + conf_rule_t.ws]
        mov ah, [conf_wm_rule + conf_rule_t.silent]
        pop di
        clc
        ret
.bad:   mov si, conf_wm_msg_rule
        add sp, 2                       ; (DI: the command)
        stc
        ret

; conf_wm_rule_check: a window rule's value, Hyprland's "workspace 3 silent, class:clock" or "float, class:calc".
;   in:  SI = the value
;   out: CF clear, conf_wm_rule = the rule, AL = its workspace's number (1-9; 0: none), AH = 1 for "silent", SI =
;        the class; or CF set with SI = a message and DI = the value
conf_wm_rule_check:
        push di
        call conf_wm_rule_clear
        mov di, si                      ; DI = the value, for a message
        call conf_wm_rule_item
        jc .bad
        cmp byte [si], ','
        jne .bad
        inc si
        call str_skip_spaces
        push di
        mov di, conf_wm_word_class
        call conf_skip_prefix
        jnc .match
        mov di, conf_wm_word_title
        call conf_skip_prefix
        jc .not_title
        mov byte [conf_wm_rule + conf_rule_t.match], CONF_MATCH_TITLE
.match: pop di
        call str_skip_spaces
        cmp byte [si], 0
        je .bad
        mov al, [conf_wm_rule + conf_rule_t.ws]
        mov ah, [conf_wm_rule + conf_rule_t.silent]
        pop di
        clc
        ret
.not_title:
        pop di
.bad:   mov si, conf_wm_msg_windowrule
        add sp, 2
        stc
        ret

; conf_wm_rule_clear: a rule that says nothing, in conf_wm_rule.
;   in:  nothing
;   out: nothing
conf_wm_rule_clear:
        push ax
        push cx
        push di
        mov di, conf_wm_rule
        mov cx, conf_rule_t_size
        xor al, al
        rep stosb
        pop di
        pop cx
        pop ax
        ret

; conf_wm_rule_item: one item of a rule (the file's header), added to conf_wm_rule.
;   in:  SI = the text
;   out: CF clear and SI = where the item ends (spaces passed); or CF set when it is not an item (SI changed)
conf_wm_rule_item:
        push ax
        push di
        call str_skip_spaces
        mov di, conf_wm_word_workspace
        call conf_wm_keyword
        jc .float
        call str_skip_spaces
        call str_parse_uint             ; AX = N
        jc .bad
        cmp ax, 1
        jb .bad
        cmp ax, CONF_WM_WORKSPACES
        ja .bad
        mov [conf_wm_rule + conf_rule_t.ws], al
        call conf_wm_ends_word
        jc .bad
        call str_skip_spaces
        mov di, conf_wm_word_silent
        call conf_wm_keyword
        jc .ok
        mov byte [conf_wm_rule + conf_rule_t.silent], 1
        jmp .ok
.float: mov al, CONF_RULE_FLOAT
        mov di, conf_wm_word_float
        call conf_wm_keyword
        jnc .flag
        mov al, CONF_RULE_CENTER
        mov di, conf_wm_word_center
        call conf_wm_keyword
        jnc .flag
        mov al, CONF_RULE_NOTITLE
        mov di, conf_wm_word_notitle
        call conf_wm_keyword
        jnc .flag
        mov di, conf_wm_word_size
        call conf_wm_keyword
        jc .bad
        call .number
        jc .bad
        mov [conf_wm_rule + conf_rule_t.w], ax
        call .number
        jc .bad
        mov [conf_wm_rule + conf_rule_t.h], ax
        mov al, CONF_RULE_SIZE
.flag:  or [conf_wm_rule + conf_rule_t.flags], al
.ok:    call str_skip_spaces
        clc
        jmp .done
.bad:   stc
.done:  pop di
        pop ax
        ret
.number:                                ; AX = the next number, a word of its own; CF set when there is none
        call str_skip_spaces
        call str_parse_uint
        jc .none
        call conf_wm_ends_word
.none:  ret

; conf_wm_keyword: does the text start with a word (ignoring case), ended as a rule's word ends?
;   in:  SI = the text, DI = the word (lower case)
;   out: CF clear and SI past the word when it does; CF set and SI unchanged when not
conf_wm_keyword:
        push si
        call conf_skip_prefix
        jc .no
        call conf_wm_ends_word
        jc .no
        add sp, 2
        clc
        ret
.no:    pop si
        stc
        ret

; conf_wm_ends_word: is the character at SI one that may end a rule's word: a space, ",", ";", "]" or the end?
;   in:  SI = the text
;   out: CF clear when it is; CF set when not
conf_wm_ends_word:
        cmp byte [si], 0
        je .yes
        cmp byte [si], ' '
        je .yes
        cmp byte [si], ','
        je .yes
        cmp byte [si], ';'
        je .yes
        cmp byte [si], ']'
        je .yes
        stc
        ret
.yes:   clc
        ret

; conf_wm_rule_text: conf_wm_rule written out in one form, its items apart by "; ": "workspace 3 silent; float;
; size 336 320" (/bin/wmconf prints a window rule so).
;   in:  DI = a buffer of CONF_WM_RULE_TEXT_SIZE bytes
;   out: nothing (the buffer holds the text and its zero)
conf_wm_rule_text:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, di                      ; BX = the buffer's start: an item after the first is joined to it
        mov byte [di], 0
        mov al, [conf_wm_rule + conf_rule_t.ws]
        test al, al
        jz .flags
        mov si, conf_wm_word_workspace
        call .word
        mov byte [di], ' '
        inc di
        mov al, [conf_wm_rule + conf_rule_t.ws]
        xor ah, ah
        call .number
        cmp byte [conf_wm_rule + conf_rule_t.silent], 0
        je .flags
        mov byte [di], ' '
        inc di
        mov si, conf_wm_word_silent
        call .copy
.flags: mov dl, [conf_wm_rule + conf_rule_t.flags]
        test dl, CONF_RULE_FLOAT
        jz .size
        mov si, conf_wm_word_float
        call .word
.size:  test dl, CONF_RULE_SIZE
        jz .center
        mov si, conf_wm_word_size
        call .word
        mov byte [di], ' '
        inc di
        mov ax, [conf_wm_rule + conf_rule_t.w]
        call .number
        mov byte [di], ' '
        inc di
        mov ax, [conf_wm_rule + conf_rule_t.h]
        call .number
.center:
        test dl, CONF_RULE_CENTER
        jz .notitle
        mov si, conf_wm_word_center
        call .word
.notitle:
        test dl, CONF_RULE_NOTITLE
        jz .done
        mov si, conf_wm_word_notitle
        call .word
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.word:                                  ; an item's word at DI, after "; " when it is not the first
        cmp di, bx
        je .copy
        push si
        mov si, conf_wm_rule_join
        call .copy
        pop si
.copy:  lodsb                           ; the string at SI to DI, its zero kept as the text's end
        mov [di], al
        test al, al
        jz .copied
        inc di
        jmp .copy
.copied:
        ret
.number:                                ; AX in decimal at DI
        push bx
        push dx
        xor cx, cx
        mov bx, 10
.digit: xor dx, dx
        div bx
        push dx
        inc cx
        test ax, ax
        jnz .digit
.put:   pop ax
        add al, '0'
        mov [di], al
        inc di
        loop .put
        mov byte [di], 0
        pop dx
        pop bx
        ret

; conf_wm_pair_check: the argument of "moveactive" or "resizeactive": two signed numbers of pixels, into conf_wm_pair.
;   in:  SI = the argument
;   out: CF clear (conf_wm_pair = dx, dy); or CF set with SI = a message and DI = the argument
conf_wm_pair_check:
        push ax
        push bx
        mov di, si                      ; DI = the argument, for a message
        mov bx, conf_wm_pair
        call .number
        jc .bad
        add bx, 2
        call .number
        jc .bad
        cmp byte [si], 0
        jne .bad
        pop bx
        pop ax
        clc
        ret
.bad:   mov si, conf_wm_msg_pair
        pop bx
        pop ax
        stc
        ret
.number:                                ; a number, "-" before it or not, into [BX]; CF set when there is none
        call str_skip_spaces
        xor ah, ah
        cmp byte [si], '-'
        jne .digits
        inc si
        inc ah                          ; AH = 1: negative
.digits:
        push ax
        call str_parse_uint
        mov [bx], ax
        pop ax
        jc .none
        cmp word [bx], 0x7FFF
        ja .over
        test ah, ah
        jz .signed
        neg word [bx]
.signed:
        call str_skip_spaces
        clc
        ret
.over:  stc
.none:  ret

; conf_wm_anim_check: an animation line's value, Hyprland's "NAME, ONOFF, SPEED" (the file's header); what comes
; after the speed is not read.
;   in:  SI = the value
;   out: CF clear, AL = the animation (CONF_WM_ANIM_*; CONF_WM_ANIMS: every one), AH = 1 when it runs, CX = how
;        long it lasts, in jiffies (held to CONF_WM_ANIM_MIN ... CONF_WM_ANIM_MAX); or CF set with SI = a message
;        and DI = what it is about
conf_wm_anim_check:
        push bx
        push dx
        mov di, si                      ; DI = the value, for a message
        call .field                     ; the name
        jc .bad
        push si
        mov si, conf_wm_word
        mov bx, conf_wm_anim_names
        call conf_lookup                ; AL = the animation
        pop si
        jc .unknown
        mov dl, al
        call .field                     ; whether it runs
        jc .bad
        push si
        mov si, conf_wm_word
        call conf_bool
        pop si
        jc .bad
        mov dh, al
        call .field                     ; the speed: tenths of a second, "1" or "1.5"
        jc .bad
        mov si, conf_wm_word
        call str_parse_uint
        jc .bad
        cmp ax, CONF_WM_ANIM_MAX / CONF_WM_ANIM_DS
        ja .long
        mov cl, CONF_WM_ANIM_DS
        mul cl
        mov cx, ax
        cmp byte [si], '.'
        jne .whole
        mov al, [si + 1]
        sub al, '0'
        cmp al, 9
        ja .bad
        xor ah, ah
        add cx, ax
.whole: cmp cx, CONF_WM_ANIM_MIN
        jae .least
        mov cx, CONF_WM_ANIM_MIN
.least: cmp cx, CONF_WM_ANIM_MAX
        jbe .ok
.long:  mov cx, CONF_WM_ANIM_MAX
.ok:    mov ax, dx
        pop dx
        pop bx
        clc
        ret
.unknown:
        mov si, conf_wm_msg_anim_name
        mov di, conf_wm_word
        jmp .failed
.bad:   mov si, conf_wm_msg_anim
.failed:
        pop dx
        pop bx
        stc
        ret
.field:                                 ; the next field (up to a comma or the end, spaces round it dropped) into
        push ax                         ; conf_wm_word; SI = after its comma; CF set when it is empty
        push cx
        push di
        call str_skip_spaces
        mov di, conf_wm_word
        mov cx, CONF_WM_WORD_SIZE - 1
.char:  mov al, [si]
        test al, al
        jz .ended
        inc si
        cmp al, ','
        je .ended
        cmp al, ' '
        je .char
        jcxz .char                      ; (too long to be a word: the rest is dropped)
        mov [di], al
        inc di
        dec cx
        jmp .char
.ended: mov byte [di], 0
        cmp di, conf_wm_word
        pop di
        pop cx
        pop ax
        jne .some
        stc
        ret
.some:  clc
        ret
