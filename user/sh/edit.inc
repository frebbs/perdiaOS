; user/sh/edit.inc: the shell's line editor and its history: the keys a command line is typed with.
;
; Job: read a command line from the terminal the way a UNIX shell's line editor does (readline, ksh's): the kernel's
; terminal only erases and kills (kernel/console.inc); moving in the line and bringing back earlier lines are the
; shell's own work. Decided 2026-12-10 (TECH_DEBT.md TD-004, paid): while it reads a line, the shell puts its terminal
; in the NON-CANONICAL mode (termios: ICANON, ECHO and ICRNL off, VMIN 1, VTIME 0), so each key comes to it as it is
; typed: a character, or a terminal's escape sequence for a key without one (Up is ESC [ A, Delete ESC [ 3 ~:
; kernel/syscall/sys_tty.inc). It reads a byte at a time, as UNIX shells do, so what is typed after Enter is left to
; the program the line runs; it echoes and redraws the line itself, and gives the terminal its modes back
; (canonical, echoed: what programs expect) before the line runs. Keys:
;   characters        put in at the cursor            Left, Right       move the cursor
;   Home, End         to the line's start, its end     Backspace, Delete the character before, under the cursor
;   Esc, Ctrl+U       clear the line                   Up, Down          the history: earlier lines, later ones
;   Enter             run the line                     Ctrl+D            on an empty line: the end of the input
; Ctrl+C stays the terminal's (ISIG): the kernel abandons the read with -EINTR and shows "^C", and the shell, which
; ignores SIGINT, prompts again. An ESC with nothing waiting after it (poll: the kernel has the rest of a key's
; sequence ready at once, and gives a lone ESC typed on COM1 after a short wait), or followed by anything but "[" or
; "O", is the Esc key.
; THE HISTORY keeps the last SH_HISTORY lines that were not empty, the newest last; Up walks back through them, Down
; forward to an empty line. Each shell has its own (a terminal window's shell its own, as each window had its own).
; While the line is read, SIGCHLD is let through (user/sh/jobs.inc): the shell collects its ended children then.
; Standard input that is not a terminal (a pipe, a file) is read as it is, a line per read.

SH_HISTORY          equ 8               ; lines the history keeps
KEY_ESC             equ 0x1B
KEY_DEL             equ 0x7F            ; what many terminals send for Backspace
KEY_BS              equ 0x08
KEY_CTRL_D          equ 0x04
KEY_CTRL_U          equ 0x15

        section .rodata
sh_rub              db 8, " ", 8, 0     ; a character rubbed out: back, blank, back
; The keys an escape sequence names: its last byte, then the routine (a label of sh_read_line).
sh_seq_keys:
        db "A"
        dw sh_read_line.up
        db "B"
        dw sh_read_line.down
        db "C"
        dw sh_read_line.right
        db "D"
        dw sh_read_line.left
        db "H"
        dw sh_read_line.home
        db "F"
        dw sh_read_line.end
        db "3"                          ; ESC [ 3 ~
        dw sh_read_line.delete
        db "1"                          ; ESC [ 1 ~, ESC [ 7 ~: Home
        dw sh_read_line.home
        db "7"
        dw sh_read_line.home
        db "4"                          ; ESC [ 4 ~, ESC [ 8 ~: End
        dw sh_read_line.end
        db "8"
        dw sh_read_line.end
        db 0

        section .bss
sh_raw              resb termios_t_size ; the terminal's modes while a line is read
sh_key              resb 1              ; the byte read
        alignb 2
sh_poll             resb pollfd_t_size  ; poll's entry for standard input (sh_key_waiting)
sh_len              resw 1              ; the line's characters
sh_cursor           resw 1              ; the characters before the cursor
sh_hist             resb SH_HISTORY * (SH_LINE_MAX + 1)
sh_hist_count       resw 1              ; lines kept (the newest is the last)
sh_hist_at          resw 1              ; the line Up and Down have reached (sh_hist_count: the one being typed)

        section .text

; sh_read_line: read a command line into sh_line, edited (the file's header).
;   in:  nothing
;   out: CF clear and AX = its length (sh_line ends with a zero, no newline); or CF set and AX = -EINTR (Ctrl+C
;        abandoned it: the kernel showed "^C") or 0 (the end of the input); BX, CX, DX, SI, DI changed
sh_read_line:
        mov bx, STDIN
        mov cx, sh_termios
        call tcgetattr
        jnc .terminal
        mov bx, STDIN                   ; not a terminal: a line per read
        mov cx, sh_line
        mov dx, SH_LINE_MAX
        call read
        jc .failed
        test ax, ax
        jz .eof
        mov bx, ax
        cmp byte [sh_line + bx - 1], 10
        jne .plain
        dec bx                          ; without its newline
.plain: mov byte [sh_line + bx], 0
        mov ax, bx
        clc
        ret
.failed:
        stc
        ret
.eof:   xor ax, ax
        stc
        ret
.terminal:
        or word [sh_termios + termios_t.lflag], ICANON | ECHO | ISIG     ; the modes programs get back
        or word [sh_termios + termios_t.iflag], ICRNL
        mov si, sh_termios
        mov di, sh_raw
        mov cx, termios_t_size
        rep movsb
        and word [sh_raw + termios_t.lflag], ~(ICANON | ECHO) & 0xFFFF
        and word [sh_raw + termios_t.iflag], ~ICRNL & 0xFFFF
        mov word [sh_raw + termios_t.cc + VTIME], 1 << 8     ; VTIME 0, VMIN 1
        mov dx, sh_raw
        call sh_set_modes
        xor ax, ax
        mov [sh_len], ax
        mov [sh_cursor], ax
        mov ax, [sh_hist_count]
        mov [sh_hist_at], ax
        xor bp, bp                      ; BP = 1 once Enter ends the line
        mov bx, SIG_UNBLOCK
        call sh_chld_mask               ; SIGCHLD may come now (user/sh/jobs.inc)
.key:   call sh_getc                    ; AL = the next byte typed
        jc .done
        cmp al, KEY_ESC
        je .escape
        cmp al, 13
        je .enter
        cmp al, 10
        je .enter
        cmp al, KEY_BS
        je .back
        cmp al, KEY_DEL
        je .back
        cmp al, KEY_CTRL_U
        je .clear
        cmp al, KEY_CTRL_D
        je .ctrl_d
        cmp al, ' '
        jb .key                         ; other control characters: nothing
        cmp al, '~'
        ja .key
        call sh_edit_insert
        jmp .key
.escape:
        call sh_key_waiting
        jc .clear                       ; nothing follows: the Esc key
        call sh_getc
        jc .done
        cmp al, '['
        je .sequence
        cmp al, 'O'
        je .sequence
        push ax                         ; Esc, then this byte
        call sh_edit_clear
        pop ax
        cmp al, ' '
        jb .key
        call sh_edit_insert
        jmp .key
.sequence:
        call sh_getc                    ; AL = the letter, or the digit before "~"
        jc .done
        cmp al, '0'
        jb .look
        cmp al, '9'
        ja .look
        push ax
        call sh_getc                    ; (the "~")
        pop ax
        jc .done
.look:  mov bx, sh_seq_keys
.find:  cmp byte [bx], 0
        je .key                         ; a key the editor does not use
        cmp al, [bx]
        je .run
        add bx, 3
        jmp .find
.run:   jmp [bx + 1]
.left:  call sh_edit_left
        jmp .key
.right: call sh_edit_right
        jmp .key
.home:  call sh_edit_left
        jnc .home
        jmp .key
.end:   call sh_edit_right
        jnc .end
        jmp .key
.back:  call sh_edit_left
        jc .key
.delete:
        call sh_edit_delete
        jmp .key
.clear: call sh_edit_clear
        jmp .key
.up:    mov ax, [sh_hist_at]
        test ax, ax
        jz .key                         ; the oldest already
        dec ax
        jmp .recall
.down:  mov ax, [sh_hist_at]
        cmp ax, [sh_hist_count]
        jae .key
        inc ax
.recall:
        mov [sh_hist_at], ax
        call sh_edit_recall
        jmp .key
.ctrl_d:
        cmp word [sh_len], 0
        jne .key
        xor ax, ax                      ; the end of the input
        jmp .done
.enter: call sh_edit_right
        jnc .enter                      ; (to the end, so the newline comes after the line)
        mov bx, [sh_len]
        mov byte [sh_line + bx], 0
        call put_newline
        call sh_edit_remember
        mov ax, [sh_len]
        inc bp
        clc
.done:  pushf
        push ax
        mov bx, SIG_BLOCK
        call sh_chld_mask
        mov dx, sh_termios
        call sh_set_modes
        pop ax
        popf
        jnc .ended
        cmp ax, -EINTR
        je .abandoned                   ; Ctrl+C
.ended: test bp, bp
        jnz .out                        ; (CF clear) a line
        xor ax, ax                      ; the end of the input (or a read that fails)
.abandoned:
        stc
.out:   ret

; sh_getc: the next byte typed: one byte per read, so that what is typed after Enter is left to the program the
; line runs (as UNIX shells read).
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set and AX = -errno, or 0 at the end of the input
sh_getc:
        push bx
        push cx
        push dx
        mov bx, STDIN
        mov cx, sh_key
        mov dx, 1
        call read
        jc .done
        test ax, ax
        stc
        jz .done                        ; (AX = 0: the end of the input)
        mov al, [sh_key]
        clc
.done:  pop dx
        pop cx
        pop bx
        ret

; sh_key_waiting: is a byte waiting to be read at once (the rest of a key's escape sequence)? poll with no time.
;   in:  nothing
;   out: CF clear when one is; CF set when not; AX changed
sh_key_waiting:
        push bx
        push cx
        push dx
        mov word [sh_poll + pollfd_t.fd], STDIN
        mov word [sh_poll + pollfd_t.fd + 2], 0
        mov word [sh_poll + pollfd_t.events], POLLIN
        mov bx, sh_poll
        mov cx, 1
        xor dx, dx
        call poll
        jc .none
        test ax, ax
        jz .none
        test word [sh_poll + pollfd_t.revents], POLLIN
        jz .none
        clc
        jmp .done
.none:  stc
.done:  pop dx
        pop cx
        pop bx
        ret

; sh_set_modes: set standard input's terminal modes.
;   in:  DX = a termios_t
;   out: nothing; AX, BX, CX changed
sh_set_modes:
        mov bx, STDIN
        mov cx, TCSANOW
        jmp tcsetattr

; sh_edit_insert: put a character in the line at the cursor, and show the line from there on.
;   in:  AL = the character
;   out: nothing; AX, BX, CX, DI changed
sh_edit_insert:
        mov cx, [sh_len]
        cmp cx, SH_LINE_MAX
        jae .full
        push si
        mov bx, [sh_cursor]
        sub cx, bx                      ; the characters after the cursor move up one, from the last
        lea si, [sh_line + bx]
        add si, cx
        lea di, [si + 1]
        mov byte [di], 0
        std
        dec si
        dec di
        rep movsb
        cld
        mov [sh_line + bx], al
        inc word [sh_len]
        pop si
        call putchar
        inc word [sh_cursor]
        xor al, al
        jmp sh_edit_tail
.full:  ret

; sh_edit_delete: take the character under the cursor out of the line, and show the rest again.
;   in:  nothing
;   out: nothing; AX, BX, CX, DI changed
sh_edit_delete:
        mov bx, [sh_cursor]
        mov cx, [sh_len]
        sub cx, bx
        jz .none
        push si
        lea di, [sh_line + bx]
        lea si, [di + 1]
        rep movsb                       ; the characters after it move down one
        pop si
        dec word [sh_len]
        mov al, 1
        jmp sh_edit_tail
.none:  ret

; sh_edit_tail: show the line from the cursor to its end, then AL blanks (0 or 1: over a character taken out), and
; go back to the cursor.
;   in:  AL = the blanks
;   out: nothing; AX, BX, CX changed
sh_edit_tail:
        push si
        push ax
        mov bx, [sh_cursor]
        mov cx, [sh_len]
        sub cx, bx                      ; CX = the characters to show
        push cx
        jcxz .blank
        mov dx, cx
        lea cx, [sh_line + bx]
        mov bx, STDOUT
        call write
.blank: pop cx
        pop ax
        test al, al
        jz .back
        mov al, ' '
        call putchar
        inc cx
.back:  jcxz .done
        mov al, KEY_BS
        call putchar
        loop .back
.done:  pop si
        ret

; sh_edit_left: move the cursor one character left (a backspace on the screen).
;   in:  nothing
;   out: CF set when it is at the line's start already; AX changed
sh_edit_left:
        cmp word [sh_cursor], 0
        je .start
        dec word [sh_cursor]
        mov al, KEY_BS
        call putchar
        clc
        ret
.start: stc
        ret

; sh_edit_right: move the cursor one character right (printing the character it passes).
;   in:  nothing
;   out: CF set when it is at the line's end already; AX, BX changed
sh_edit_right:
        mov bx, [sh_cursor]
        cmp bx, [sh_len]
        jae .end
        mov al, [sh_line + bx]
        call putchar
        inc word [sh_cursor]
        clc
        ret
.end:   stc
        ret

; sh_edit_clear: rub the whole line out (Esc, Ctrl+U): to its end, then back over each character.
;   in:  nothing
;   out: nothing; AX, BX changed
sh_edit_clear:
        call sh_edit_right
        jnc sh_edit_clear
.rub:   cmp word [sh_len], 0
        je .done
        dec word [sh_len]
        push si
        mov si, sh_rub
        call puts
        pop si
        jmp .rub
.done:  mov word [sh_cursor], 0
        ret

; sh_edit_recall: replace the line with a line of the history (or an empty one past the newest), and show it.
;   in:  AX = the history line's number (sh_hist_count: none)
;   out: nothing; AX, BX, CX, DI changed
sh_edit_recall:
        push si
        push ax
        call sh_edit_clear
        pop ax
        mov di, sh_line
        cmp ax, [sh_hist_count]
        jae .empty
        mov cx, SH_LINE_MAX + 1
        mul cx
        add ax, sh_hist
        mov si, ax
        mov cx, SH_LINE_MAX
        call str_copy                   ; CX = its length
        mov [sh_len], cx
.show:  mov dx, [sh_len]
        mov [sh_cursor], dx
        mov bx, STDOUT
        mov cx, sh_line
        call write
        pop si
        ret
.empty: mov byte [di], 0
        mov word [sh_len], 0
        jmp .show

; sh_edit_remember: keep the line just entered as the history's newest (not an empty one, nor the same line again),
; the oldest going when the history is full.
;   in:  nothing (sh_line, sh_len)
;   out: nothing; AX, BX, CX, DX, DI changed
sh_edit_remember:
        cmp word [sh_len], 0
        je .done
        push si
        mov ax, [sh_hist_count]
        test ax, ax
        jz .add
        dec ax
        mov cx, SH_LINE_MAX + 1
        mul cx
        add ax, sh_hist
        mov di, ax                      ; the newest: the same line is not kept twice
        mov si, sh_line
.same:  lodsb
        cmp al, [di]
        jne .other
        inc di
        test al, al
        jnz .same
        jmp .kept
.other:
        cmp word [sh_hist_count], SH_HISTORY
        jb .add
        mov di, sh_hist                 ; full: the oldest goes, the others move down one
        mov si, sh_hist + SH_LINE_MAX + 1
        mov cx, (SH_HISTORY - 1) * (SH_LINE_MAX + 1)
        rep movsb
        dec word [sh_hist_count]
.add:   mov ax, [sh_hist_count]
        mov cx, SH_LINE_MAX + 1
        mul cx
        add ax, sh_hist
        mov di, ax
        mov si, sh_line
        mov cx, SH_LINE_MAX
        call str_copy
        inc word [sh_hist_count]
.kept:  pop si
.done:  ret
