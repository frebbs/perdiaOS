; user/launch/screen.inc: /bin/launch's screen: the search field, the list with its pill, the notes; one write.
;
; Job: draw the launcher (user/bin/launch.asm, which includes this file and holds its texts and state) on its
; terminal with ANSI escapes (user/wm/ansi.inc reads them in a window, kernel/ansi.inc on the console): the whole
; screen is built in out_buffer and written at once, so the terminal draws it in one flush. From the top: an empty
; line, the field ("Run: " and what was typed), a rule, the applications the filter lets through (list_rows of
; them, scrolled to keep the chosen one in sight), the help, the notes about manifests that were skipped. A line
; of the list is list_cols - 1 characters (a name or comment longer than its column ends in "..."): a dot in the application's category's colour (app_t.colour), its name,
; its comment; the chosen line is a pill in the accent colour, its two ends the font's half circles
; (fonts/perdia8x16.txt, 88h and 89h).

        section .text

; draw: the whole screen: the search field, a rule, the list with the chosen line a pill, the help, then the notes;
; one write.
;   in:  nothing
;   out: CF set when the write failed (Ctrl+C stopped it); else CF clear
draw:
        push ax
        push bx
        push cx
        push dx
        push si
        mov si, ansi_clear
        call out_str
        mov al, KEY_LF                  ; a margin above
        call out_char
        mov al, ' '
        call out_char
        call out_char
        mov si, ansi_prompt
        call out_str
        mov si, text_title
        call out_str
        mov si, ansi_bright
        call out_str
        mov si, filter
        call out_str
        mov si, text_cursor
        call out_str
        mov al, KEY_LF
        call out_char
        mov al, ' '
        call out_char
        mov si, ansi_dim
        call out_str
        mov cx, [list_cols]
        sub cx, 2
        mov al, GLYPH_RULE
.rule:  call out_char
        loop .rule
        mov si, ansi_normal
        call out_str
        mov al, KEY_LF
        call out_char
        mov si, text_nothing
        cmp word [apps_count], 0
        je .empty
        mov si, text_no_match
        cmp word [shown_count], 0
        je .empty
        xor bx, bx                      ; BX = the first shown: the list scrolls to keep the pill on it
        mov ax, [chosen]
        cmp ax, [list_rows]
        jb .first
        mov bx, ax
        sub bx, [list_rows]
        inc bx
.first: mov [list_first], bx
        mov cx, [list_rows]
.row:   cmp bx, [shown_count]
        jae .help
        call draw_row
        inc bx
        loop .row
        jmp .help
.empty: call out_str
.help:  mov al, KEY_LF
        call out_char
        mov al, ' '
        call out_char
        call out_char
        mov si, ansi_dim
        call out_str
        mov si, text_help
        call out_str
        mov si, ansi_normal
        call out_str
        mov al, KEY_LF
        call out_char
        mov si, apps_notes
        call out_str
        mov si, ansi_field              ; the terminal's cursor back in the field, under the "_": ESC [ 2 ; n H
        call out_str
        mov ax, [filter_len]
        add ax, LAUNCH_FIELD_COL
        aam
        add ax, '00'
        xchg al, ah
        call out_char
        mov al, ah
        call out_char
        mov al, 'H'
        call out_char
        call out_flush
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; draw_row: one line of the list: a dot in the application's category's colour, its name, its comment; the
; chosen line as a pill: the background's colour on the accent, between two round ends.
;   in:  BX = its place in shown
;   out: nothing
draw_row:
        push ax
        push bx
        push cx
        push dx
        push si
        xor dx, dx
        cmp bx, [chosen]
        jne .start
        inc dx                          ; DX = 1: the chosen line
.start: shl bx, 1
        mov bx, [shown + bx]            ; BX = the application
        mov al, ' '
        call out_char
        test dx, dx
        jz .plain
        mov si, ansi_accent
        call out_str
        mov al, GLYPH_PILL_LEFT
        call out_char
        mov si, ansi_chosen
        call out_str
        mov al, GLYPH_DOT
        call out_char
        mov al, ' '
        call out_char
        jmp .name
.plain: call out_char                   ; (AL: a space where the pill's end would be)
        mov si, ansi_colour             ; ESC [ 9 n m: the bright colour 8 + n (the palette is in ANSI's order)
        call out_str
        mov al, [bx + app_t.colour]
        add al, '0' - 8
        call out_char
        mov al, 'm'
        call out_char
        mov al, GLYPH_DOT
        call out_char
        mov si, ansi_bright
        call out_str
        mov al, ' '
        call out_char
.name:  lea si, [bx + app_t.name]
        mov cx, LAUNCH_NAME_COLS
        call out_column
        test dx, dx
        jnz .comment
        mov si, ansi_normal
        call out_str
.comment:
        mov al, ' '
        call out_char
        lea si, [bx + app_t.comment]
        mov cx, [list_cols]
        sub cx, LAUNCH_AROUND_COLS
        call out_column
        test dx, dx
        jz .end
        mov si, ansi_accent
        call out_str
        mov al, GLYPH_PILL_RIGHT
        call out_char
        mov si, ansi_normal
        call out_str
.end:   mov al, KEY_LF
        call out_char
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; out_column: a string in a column of a width: filled with spaces, or when it is longer cut to the width with its last
; three characters shown as "...".
;   in:  SI = the string, CX = the width
;   out: nothing
out_column:
        push ax
        push cx
        push dx
        push si
        mov dx, cx                      ; DX = the width
        call str_len                    ; CX = the string's length
        cmp cx, dx
        jbe .fit
        cmp dx, LAUNCH_ELLIPSIS_LEN
        jbe .fit                        ; (a column too narrow for the dots: just cut)
        sub dx, LAUNCH_ELLIPSIS_LEN
        mov cx, dx
.cut:   lodsb
        call out_char
        loop .cut
        mov cx, LAUNCH_ELLIPSIS_LEN
        mov al, '.'
.dots:  call out_char
        loop .dots
        jmp .done
.fit:   mov cx, dx
.next:  lodsb
        test al, al
        jz .fill
        call out_char
        loop .next
        jmp .done
.fill:  mov al, ' '
.space: call out_char
        loop .space
.done:  pop si
        pop dx
        pop cx
        pop ax
        ret

; out_str: add a string to the screen's buffer.
;   in:  SI = the string
;   out: nothing
out_str:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call out_char
        jmp .next
.done:  pop si
        pop ax
        ret

; out_char: add a character to the screen's buffer (dropped when it is full).
;   in:  AL = the character
;   out: nothing
out_char:
        push bx
        mov bx, [out_len]
        cmp bx, LAUNCH_OUT_SIZE
        jae .full
        mov [out_buffer + bx], al
        inc word [out_len]
.full:  pop bx
        ret

; out_flush: write the screen's buffer to standard output, and empty it.
;   in:  nothing
;   out: CF set when the write failed; else CF clear
out_flush:
        push ax
        push bx
        push cx
        push dx
        mov bx, STDOUT
        mov cx, out_buffer
        mov dx, [out_len]
        call write
        mov word [out_len], 0
        pop dx
        pop cx
        pop bx
        pop ax
        ret

