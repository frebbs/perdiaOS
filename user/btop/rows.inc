; user/btop/rows.inc: /bin/btop's process list, and the small text routines its drawing uses.
;
; Job: draw the proc box's inside (user/bin/btop.asm has the list, sorted, and the selection): a header, then a row
; per process, the selected one in the theme's accent colour:
;       "  PID NAME       S TTY  CPU%  MEM"
;       "    2 spin       R tty1  98%   2K"
; S is the state (R running or ready, S sleeping), TTY its terminal, CPU% its share of the last second, MEM its
; memory in KB: its block, the image and its libraries' instance data (procinfo_t.mem; docs/PROCESSES.md). A row is
; cut to the box's width. Each row's text, and whether it
; was selected, is kept as drawn last (row_shadow): a row is drawn again only when it changed, so a second in which
; nothing moved sends nothing. When the list is longer than the box, it scrolls to keep the selection in view.
; The text routines below build a line of text in `line`: numbers right-aligned in a width, names cut or padded.

ROW_CHARS           equ 80              ; the widest row (a 640-pixel window)
ROW_SIZE            equ ROW_CHARS + 2   ; a kept row: whether it was selected, its text and the zero
ROWS_MAX            equ 26              ; rows a box can hold (480 / 16, less the borders)
ROW_FORGOTTEN       equ 0xFF            ; a kept row's mark: nothing drawn there yet
PID_WIDTH           equ 5
NAME_WIDTH          equ 10
CPU_WIDTH           equ 3
MEM_WIDTH           equ 4               ; "%", then the KB in four places, then "K"
DECIMAL             equ 10
HELP_X              equ TITLE_X

        section .rodata
proc_header         db "  PID NAME       S TTY  CPU%  MEM", 0
proc_help           db " k kill  q quit ", 0
proc_tty            db " tty", 0
proc_count_text     db " procs ", 0
COUNT_WIDTH         equ 2

        section .bss
        alignb 2
list_top            resw 1              ; the list's first process shown (it scrolls with the selection)
count_shown         resw 1              ; the count of processes drawn in the border (FFFFh: none)
line                resb ROW_SIZE       ; the text being built
row_shadow          resb ROWS_MAX * ROW_SIZE

        section .text

; btop_proc_frame: the proc box's fixed texts: the header, and the keys in its bottom border.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_proc_frame:
        mov di, line
        mov si, proc_header
        call btop_append
        call btop_fit
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        mov cx, TEXT_X
        mov dx, [proc_top]
        add dx, BOX_PAD
        mov si, line
        call gfx_text
        mov di, line
        mov si, proc_help
        call btop_append
        mov byte [di], 0
        mov cx, HELP_X
        mov dx, [proc_bottom]
        jmp btop_border_text

; btop_rows_forget: mark every kept row as not drawn (after an expose has cleared the window).
;   in:  nothing
;   out: nothing; CX, DI changed
btop_rows_forget:
        mov word [count_shown], 0xFFFF
        mov di, row_shadow
        mov cx, ROWS_MAX
.row:   mov byte [di], ROW_FORGOTTEN
        add di, ROW_SIZE
        loop .row
        ret

; btop_rows: the rows of the list that changed (the file's header), scrolled so that the selection shows.
;   in:  list_rec, list_delta, list_count, sel_index, proc_rows
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_rows:
        cmp word [show_proc], 0
        je .done
        call btop_proc_count
        mov cx, [proc_rows]
        jcxz .done
        mov ax, [list_count]            ; the first row: no further down than the list allows,
        sub ax, cx
        jns .bottom
        xor ax, ax
.bottom:
        cmp [list_top], ax
        jbe .above
        mov [list_top], ax
.above: mov ax, [sel_index]             ; nor below the selection,
        cmp ax, [list_top]
        jae .below
        mov [list_top], ax
.below: sub ax, cx                      ; and the selection no further down than the last row
        inc ax
        jle .rows
        cmp ax, [list_top]
        jbe .rows
        mov [list_top], ax
.rows:  xor bx, bx                      ; BX = the row
.row:   mov ax, [list_top]
        add ax, bx
        call btop_row
        inc bx
        loop .row
.done:  ret

; btop_proc_count: the count of processes at the right of the proc box's top border, " 3 procs ", when it changed.
;   in:  list_count
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_proc_count:
        mov ax, [list_count]
        cmp ax, [count_shown]
        je .done
        mov [count_shown], ax
        mov di, line
        mov byte [di], ' '
        inc di
        mov cx, COUNT_WIDTH
        call btop_udec
        mov si, proc_count_text
        call btop_append
        mov dx, [proc_top]
        jmp btop_border_right
.done:  ret

; btop_row: one row: a process's line (or an empty one past the list's end), drawn when it is not what is there.
;   in:  AX = the place in the list, BX = the row in the box
;   out: nothing; AX, DX, SI, DI changed
btop_row:
        push bx
        push cx
        xor dl, dl                      ; DL = 1 for the selected row
        cmp ax, [list_count]
        jb .process
        mov di, line                    ; past the list: an empty row
        jmp .fit
.process:
        cmp ax, [sel_index]
        jne .line
        inc dl
.line:  push dx
        mov si, ax
        shl si, 1
        call btop_proc_line             ; DI = its end
        pop dx
.fit:   call btop_fit
        push dx
        mov ax, ROW_SIZE                ; DI = the kept row
        mul bx
        pop dx
        add ax, row_shadow
        mov di, ax
        mov si, line
        cmp [di], dl
        jne .changed
        inc di
        mov cx, [cols]
        inc cx                          ; (the zero too)
        repe cmpsb
        je .same
        mov di, ax
.changed:
        mov [di], dl                    ; keep it
        inc di
        mov si, line
        mov cx, [cols]
        inc cx
        rep movsb
        mov al, WIN_COLOUR_TEXT         ; and draw it, the selected row in the accent colour,
        mov ah, WIN_COLOUR_BACKGROUND
        test dl, dl
        jz .colours
        mov al, WIN_COLOUR_BACKGROUND
        mov ah, WIN_COLOUR_ACCENT
.colours:
        mov dx, bx                      ; at y = the header's + 16 a row
        inc dx
        mov cl, 4
        shl dx, cl
        add dx, [proc_top]
        add dx, BOX_PAD
        mov bx, batch
        mov cx, TEXT_X
        mov si, line
        call gfx_text
.same:  pop cx
        pop bx
        ret

; btop_proc_line: a process's line, "    2 spin       R tty1  98%   2K", in line.
;   in:  SI = its place in the list * 2
;   out: DI = the line's end; AX, CX, DX, SI changed
btop_proc_line:
        push bx
        mov ax, [list_delta + si]       ; its share: ticks * 100 / all ticks
        mov cx, PERCENT
        mul cx
        mov cx, [total_delta]
        jcxz .share
        div cx
.share: push ax
        mov bx, [list_rec + si]
        mov di, line
        mov ax, [bx + procinfo_t.pid]
        mov cx, PID_WIDTH
        call btop_udec
        mov al, ' '
        stosb
        lea si, [bx + procinfo_t.name]
        mov cx, NAME_WIDTH
        call btop_field
        mov al, ' '
        stosb
        mov al, [bx + procinfo_t.state]
        stosb
        mov si, proc_tty
        call btop_append
        mov al, [bx + procinfo_t.tty]
        add al, '0'
        stosb
        mov al, ' '
        stosb
        pop ax
        mov cx, CPU_WIDTH
        call btop_udec
        mov al, '%'
        stosb
        mov ax, [bx + procinfo_t.mem]
        mov cx, MEM_WIDTH
        call btop_udec
        mov al, 'K'
        stosb
        pop bx
        ret

; btop_fit: make the line in `line` exactly as wide as the box's inside: cut, or padded with spaces; and end it.
;   in:  DI = the line's end
;   out: nothing; AX, CX, DI changed
btop_fit:
        mov cx, line
        add cx, [cols]                  ; CX = where it must end
        sub cx, di
        jbe .cut
        mov al, ' '
        rep stosb
.cut:   mov di, line
        add di, [cols]
        mov byte [di], 0
        ret

; btop_udec: a number in decimal, right-aligned in a width (spaces before it); a width of 0 takes the digits only.
;   in:  AX = the number, CX = the width, DI = where it goes
;   out: DI = past it
btop_udec:
        push ax
        push bx
        push cx
        push dx
        push bp
        mov bp, sp                      ; the digits go on the stack, the last first
        mov bx, DECIMAL
.digit: xor dx, dx
        div bx
        push dx
        test ax, ax
        jnz .digit
        mov ax, bp
        sub ax, sp
        shr ax, 1                       ; AX = the digits
        sub cx, ax
        jbe .out
        mov al, ' '
        rep stosb
.out:   cmp sp, bp
        je .done
        pop ax
        add al, '0'
        stosb
        jmp .out
.done:  pop bp
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; btop_field: a name in a width: cut to it, or padded with spaces.
;   in:  SI = the name (zero-terminated), CX = the width, DI = where it goes
;   out: DI = past it; AX, CX, SI changed
btop_field:
        jcxz .done
.char:  lodsb
        test al, al
        jz .pad
        stosb
        loop .char
        ret
.pad:   mov al, ' '
        rep stosb
.done:  ret

; btop_append: a text copied, without its zero.
;   in:  SI = the text, DI = where it goes
;   out: DI = past it; AL, SI changed
btop_append:
        lodsb
        test al, al
        jz .done
        stosb
        jmp btop_append
.done:  ret

; btop_colon_two: a colon, then a number of two digits.
;   in:  AL = the number (0-99), DI = where they go
;   out: DI = past them; AX changed
btop_colon_two:
        mov byte [di], ':'
        inc di
; btop_two: a number of two digits.
;   in:  AL = the number (0-99), DI = where they go
;   out: DI = past them; AX changed
btop_two:
        aam                             ; AH = the tens, AL = the units
        add ax, '00'
        xchg al, ah
        stosw
        ret
