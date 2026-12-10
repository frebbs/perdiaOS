; kernel/console.inc: the console: one place to write text to and read keys from.
;
; Job: join the screen and the serial port into one terminal. What is printed goes to both (the screen through
; kernel/ansi.inc, which acts on ANSI escape sequences, and the terminal, kernel/vt.inc; COM1 through drivers/serial.inc,
; unchanged, so a serial terminal acts on the same sequences); keys come from either (drivers/kbd.inc, or bytes on
; COM1, so a terminal on the serial port types into perdiaOS as on a UNIX terminal line). On top of that: numbers in
; hex and decimal, and the canonical mode's line (console_read_line): as on UNIX, the terminal only erases a character
; and kills the line; moving in the line and its history are the shell's (user/sh/edit.inc, decided 2026-12-10). A
; serial terminal's cursor keys arrive as escape sequences (ESC [ A for Up) and are turned into the same keys.
;
; THE SIGNAL CHARACTERS. With ISIG set (the default), Ctrl+C (VINTR), Ctrl+\ (VQUIT, 1Ch) and Ctrl+Z (VSUSP) send
; SIGINT, SIGQUIT and SIGTSTP to the terminal's foreground group (tty_signal_key, kernel/tty.inc). COM1 shows the
; console each character the moment it arrives (console_filter, called from its interrupt handler); the keyboard's
; keys are looked at by the kernel's step (kernel/tty.inc), which runs at least once a tick while a program runs; so
; Ctrl+C is seen even while a program is busy printing and nothing reads the keyboard. Such a character is then not
; kept as a key: the input typed before it is thrown away, as UNIX flushes the input queue, and it is the terminal's
; PENDING character (tty_t.intr) until a system call or the signal's delivery acts on it: console_intr_pending says
; whether one is waiting, console_intr_take ends it and shows it ("^C", "^\" or "^Z") and a new line where it was
; typed. A read gives up when one is pending.
;
; SEVERAL TERMINALS. The console acts on the terminal device kernel/tty.inc's tty_this names (tty1 at rest): its
; input queue, its INTR, its line's history, its grid. What is written goes to tty1's grid, and to COM1 too (COM1 is
; tty1's line: a serial terminal types into tty1 and sees tty1's output), or to a pseudo-terminal's master
; (kernel/fs/pty.inc); output to a terminal that has hung up is dropped.
;
; THE KEY HOOK lets what sits above the console (the screens, kernel/fs/fb.inc) see the keyboard without the console
; knowing it: it sees each key from the keyboard before any terminal does, with its modifiers, and may take it
; (Alt+F7, and every key while /dev/fb0's owner has the screen). It is called from tty_route_keys (kernel/tty.inc), in
; the kernel's STEP: the routine console_getkey calls each time it looks for a key, and which the layer above also
; runs while programs run (console_set_step; kernel/syscall/tty_session.inc), outside any interrupt, so it may draw.
;
; COM1 STEPPING ASIDE. While a program has the serial device open (/dev/ttyS0, raw bytes: kernel/fs/ttys.inc), COM1
; is that program's: console_serial_pause stops the console's output to COM1 and its reading of COM1 (and the INTR
; check of the bytes that arrive, which are data then), and console_serial_resume gives COM1 back to tty1.
;
; WAITING FOR A KEY. With several processes, a reader must not keep the CPU while nobody types. Two HOOKS, set by
; the layer above (console_set_wait_hooks; kernel/syscall/sys_tty.inc), let the console wait without knowing about
; processes: the NOTIFY hook is called for each character as it arrives (inside the input drivers' interrupts, after
; the INTR check, with SI = the terminal device: it wakes the readers, and turns Ctrl+C into a signal); the WAIT
; hook is called, with interrupts
; off, when console_getkey finds no key (it puts the reader to sleep; it may say "give up", and the key read is then
; Ctrl+C, which abandons the line). Until they are set, the console waits with HLT.

CONSOLE_LINE_MAX    equ 120             ; the longest line console_read_line keeps
KEY_BACKSPACE       equ 8
KEY_ENTER           equ 13
KEY_ESCAPE          equ 0x1B
KEY_DELETE          equ 0x7F            ; what many serial terminals send for Backspace
KEY_CTRL_C          equ 0x03            ; Ctrl+C: the INTR character (abandons the line, stops a command)
KEY_CTRL_U          equ 0x15            ; Ctrl+U: clear the line (a UNIX terminal's "kill")
CONSOLE_ESC_TICKS   equ 5               ; jiffies (50 ms) to wait for the rest of an escape sequence from COM1

        section .data
console_key_hook    dw 0                ; console_set_key_hook: the routine that sees each key first, or 0
console_step        dw tty_route_keys   ; console_set_step: what console_getkey runs before each look for a key

        section .text

; console_set_key_hook: name the key hook (see the file's header). It gets AL = the character, AH = the key code,
; BL = the modifiers (KBD_MOD_*), and returns CF set when it took the key (the line editor then never sees it), CF
; clear to pass it on; it keeps every other register.
;   in:  BX = the key hook (in the kernel's code segment), or 0 for none
;   out: nothing
console_set_key_hook:
        mov [console_key_hook], bx
        ret

; console_init: start both halves of the console and tty1's terminal device, and have COM1 show it each character
; first (the keyboard's keys wait in its ring for the kernel's step).
;   in:  nothing
;   out: nothing
console_init:
        push bx
        call tty_init
        call serial_init
        call vt_init
        call kbd_init
        mov bx, console_filter
        call serial_set_filter
        pop bx
        ret

; console_set_step: name the routine console_getkey runs before each look for a key: the kernel's step, which takes
; the keyboard's keys to their terminals (tty_route_keys, the default) and does the work of the layers above.
;   in:  BX = the routine (it keeps every register)
;   out: nothing
console_set_step:
        mov [console_step], bx
        ret

; console_set_wait_hooks: name the routines that are told of each character that arrives, and that wait for one.
;   in:  BX = the notify hook (in: AL = the character, CF set for the INTR character, SI = the terminal device it
;        came to; interrupts off; keeps every register and the flags), DX = the wait hook (in: interrupts off; out: CF set to give the read up)
;   out: nothing
console_set_wait_hooks:
        pushf
        cli
        mov [console_notify], bx
        mov [console_wait], dx
        popf
        ret

; console_filter: what COM1's driver calls for each byte as it arrives, inside its interrupt handler: a signal
; character of tty1 (tty_signal_key) is acted on and not kept, and the input before it is thrown away. The notify
; hook hears of every byte.
;   in:  AL = the byte; interrupts off
;   out: CF set when it was a signal character (the driver then throws the unread input away); else CF clear
console_filter:
        push si
        mov si, tty_table               ; COM1 is tty1's line
        call tty_signal_key
        pushf
        cmp word [console_notify], 0
        je .done
        call [console_notify]
.done:  popf                            ; (CF is the answer)
        pop si
        ret

; console_rest: the console's wait until its hooks are set: rest the CPU until the next interrupt.
;   in:  nothing (interrupts off)
;   out: CF clear; interrupts on
console_rest:
        sti                             ; no interrupt comes between STI and HLT
        hlt
        clc
        ret

; console_intr_pending: is an INTR waiting to be acted on at the terminal? Takes in first what COM1 holds, in case
; its interrupt was missed (kernel/drivers/serial.inc), so a Ctrl+C typed there is never overlooked.
;   in:  nothing
;   out: CF set when an INTR is pending; else CF clear
console_intr_pending:
        pushf
        cli
        call serial_receive
        popf
        push si
        mov si, [tty_this]
        cmp byte [si + tty_t.intr], 1   ; CF set (below 1) when there is none
        pop si
        cmc
        ret

; console_intr_take: act on a pending signal character at the console: it is no longer pending, the byte an escape
; sequence gave back is dropped with the rest of the input, and it is shown ("^C") with a new line.
;   in:  nothing
;   out: CF set when an INTR was pending (and is now taken); CF clear when there was none
console_intr_take:
        push si
        mov si, [tty_this]
        push ax
        xor al, al
        xchg al, [si + tty_t.intr]
        test al, al
        jz .none
        cmp si, tty_table
        jne .show
        mov byte [console_pushed], 0    ; (COM1's: tty1's)
.show:  push ax
        mov al, '^'
        call console_putc
        pop ax
        add al, '@'                     ; 03h: "C", 1Ch: "\", 1Ah: "Z"
        call console_putc
        call console_newline
        pop ax
        pop si
        stc
        ret
.none:  pop ax
        pop si
        clc
        ret

; console_putc: one byte to the terminal's grid (and the screen, when it is shown), and to COM1 when the terminal is
; tty1. CR, LF and BS move the cursor as on a teletype; ESC starts an ANSI escape sequence. Nothing happens when the
; terminal has hung up; a pseudo-terminal's byte goes to its master. BEL (7) sounds the speaker, whichever terminal
; it was written to (one machine, one speaker), and is not passed on to a master.
;   in:  AL = the byte
;   out: nothing
console_putc:
        push si
        mov si, [tty_this]
        test byte [si + tty_t.flags], TTY_OPEN
        jz .done
        cmp al, ASCII_BEL
        jne .shown
        call speaker_bell               ; the bell: a tone (kernel/drivers/speaker.inc), drawn nowhere
        jmp .serial
.shown: test byte [si + tty_t.flags], TTY_PTY
        jz .grid
        call pty_putc                   ; a pseudo-terminal's output goes to its master (kernel/fs/pty.inc)
        jmp .done
.grid:  call ansi_putc
.serial:
        cmp si, tty_table
        jne .done
        cmp byte [console_serial_paused], 0
        jne .done                       ; COM1 is the serial device's for now
        call serial_putc
.done:  pop si
        ret

; console_puts: a zero-terminated string.
;   in:  DS:SI = the string
;   out: nothing
console_puts:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call console_putc
        jmp .next
.done:  pop si
        pop ax
        ret

; console_newline: CR and LF.
;   in:  nothing
;   out: nothing
console_newline:
        push ax
        mov al, 13
        call console_putc
        mov al, 10
        call console_putc
        pop ax
        ret

; console_put_hex8: AL as two hex digits. (The 8086 shifts by more than one bit only through CL.)
;   in:  AL = the number
;   out: nothing
console_put_hex8:
        push ax
        push cx
        mov ah, al
        mov cl, 4
        shr al, cl
        call .digit
        mov al, ah
        and al, 0x0F
        call .digit
        pop cx
        pop ax
        ret
.digit: push ax
        add al, '0'
        cmp al, '9'
        jbe .out
        add al, 'A' - '9' - 1
.out:   call console_putc
        pop ax
        ret

; console_put_hex16: AX as four hex digits.
;   in:  AX = the number
;   out: nothing
console_put_hex16:
        xchg al, ah
        call console_put_hex8
        xchg al, ah
        jmp console_put_hex8

; console_put_dec: AX as an unsigned decimal number. Division by 10 yields the digits last-first, so they are
; pushed on the stack and come off in order.
;   in:  AX = the number
;   out: nothing
console_put_dec:
        push ax
        push bx
        push cx
        push dx
        mov bx, 10
        xor cx, cx
.divide:
        xor dx, dx
        div bx
        push dx
        inc cx
        test ax, ax
        jnz .divide
.print: pop ax
        add al, '0'
        call console_putc
        loop .print
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; console_look: one look for a key at the terminal: first the kernel's step (console_step), which brings the
; keyboard's keys to their terminals after the key hook has seen them; then, with interrupts off, a pending signal
; character, the terminal's input queue, or (tty1's) COM1. From COM1, DEL (7Fh) is taken as Backspace, and the escape
; sequences of a terminal's cursor and editing keys as those keys (console_escape, with interrupts on).
;   in:  nothing
;   out: interrupts off; CF clear and AL = the key's ASCII code (0 if none), AH = its key code (drivers/kbd.inc,
;        KBD_KEY_*; 0 for a character from COM1); or CF set and AX = 0 when there is none, 1 when a signal character
;        is pending (it stays pending)
console_look:
        push si
        call [console_step]             ; the keyboard's keys to their terminals (it may draw)
        cli
        mov si, [tty_this]
        mov ax, 1
        call console_intr_pending
        jc .done
        call tty_queue_take
        jnc .done
        cmp si, tty_table
        jne .none                       ; COM1 types into tty1 only
        call console_serial_byte
        jc .none
        xor ah, ah
        cmp al, KEY_DELETE
        jne .not_delete
        mov al, KEY_BACKSPACE
.not_delete:
        cmp al, KEY_ESCAPE
        clc
        jne .done
        sti
        call console_escape
        cli
        jnc .done
.none:  xor ax, ax                      ; (a sequence not understood is dropped)
        stc
.done:  pop si
        ret

; console_getkey: wait for a key for the terminal (console_look); while there is none, the wait hook puts the reader
; to sleep until something arrives (or HLT rests the CPU, before the hooks are set). Interrupts are off from the look
; to the wait, so a key that comes in between is not missed.
;   in:  nothing
;   out: CF clear, AL = the key's ASCII code (0 if none), AH = its key code; or CF set when a signal character is
;        pending or the wait hook gave the read up (a signal)
console_getkey:
        pushf
.look:  call console_look
        jnc .key
        test ax, ax
        jnz .give_up                    ; a signal character
        call [console_wait]
        jnc .look
.give_up:
        popf
        stc
        ret
.key:   popf
        clc
        ret

; console_serial_byte: the next byte from COM1: the one console_escape gave back first, if any; never waits.
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set when there is none
console_serial_byte:
        cmp byte [console_serial_paused], 0
        jne .none                       ; COM1 is the serial device's for now
        cmp byte [console_pushed], 0
        je .poll
        mov byte [console_pushed], 0
        mov al, [console_pushed_byte]
        clc
        ret
.poll:  jmp serial_poll
.none:  stc
        ret

; console_serial_pause: COM1 steps aside from the console (a program opened /dev/ttyS0): nothing more is written to
; it or read from it by the console, and its bytes are no longer filtered for the INTR character.
;   in:  nothing
;   out: nothing
console_serial_pause:
        push bx
        mov byte [console_serial_paused], 1
        mov byte [console_pushed], 0
        xor bx, bx
        call serial_set_filter
        pop bx
        ret

; console_serial_resume: COM1 is the console's again (/dev/ttyS0 was closed).
;   in:  nothing
;   out: nothing
console_serial_resume:
        push bx
        mov bx, console_filter
        call serial_set_filter
        mov byte [console_serial_paused], 0
        pop bx
        ret

; console_serial_wait: the next byte from COM1, waiting for it at most CONSOLE_ESC_TICKS: a terminal sends the
; bytes of an escape sequence together, so a gap that long means there are no more.
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set (AX changed) when none came in time
console_serial_wait:
        push bx
        push dx
        call pit_jiffies
        mov bx, ax                      ; the low word is enough to time a short wait
.try:   call console_serial_byte
        jnc .done
        call pit_jiffies
        sub ax, bx
        cmp ax, CONSOLE_ESC_TICKS
        jae .late
        hlt
        jmp .try
.late:  stc
.done:  pop dx
        pop bx
        ret

; console_escape: after an ESC from COM1, read the rest of an escape sequence and make it a key. A terminal sends
; its cursor keys as ESC [ A (Up), B (Down), C (Right), D (Left), H (Home), F (End), or ESC O and the same letter
; ("application mode"), ESC O P..S for F1-F4, and editing keys as ESC [ <n> ~ (console_esc_tilde). An ESC with
; nothing after it in time is the Esc key itself; an ESC followed by anything else is the Esc key, and the byte
; after it is kept for the next read.
;   in:  nothing (the ESC has been read)
;   out: CF clear, AL = the key's ASCII code (ESC, or 0), AH = its key code (KBD_KEY_*, or 0); or CF set when the
;        sequence was not one of these (it is read to its end and dropped)
console_escape:
        push si
        call console_serial_wait
        jc .escape
        cmp al, '['
        je .sequence
        cmp al, 'O'
        je .sequence
        mov [console_pushed_byte], al   ; not a sequence: Esc, and this byte next
        mov byte [console_pushed], 1
.escape:
        mov ax, KEY_ESCAPE
        jmp .found
.sequence:
        call console_serial_wait
        jc .escape
        mov si, console_esc_final
        cmp al, '0'
        jb .look
        cmp al, '9'
        ja .look
        mov ah, al                      ; ESC [ <digit>: wait for its "~"
        call console_serial_wait
        jc .drop
        cmp al, '~'
        jne .skip
        mov al, ah
        mov si, console_esc_tilde
.look:  cmp byte [si], 0
        je .skip
        cmp al, [si]
        je .known
        add si, 2
        jmp .look
.known: mov ah, [si + 1]
        xor al, al
.found: pop si
        clc
        ret
.skip:  cmp al, '@'                     ; read up to the sequence's final byte (40h-7Eh)
        jae .drop
        call console_serial_wait
        jnc .skip
.drop:  pop si
        stc
        ret

; console_read_line: read a line in the canonical mode (as a UNIX terminal's line discipline): characters go into
; the buffer and are echoed (when ECHO is set); VERASE (Backspace) removes the last one, VKILL (Ctrl+U) the whole
; line; Enter (CR, or NL) ends it, with a newline (NL) put after it; VEOF (Ctrl+D) ends it without one, so at the
; line's start the read is empty: the end of file. Keys without a character and other control characters are not
; part of a line. A pending signal character, or a signal, abandons the line.
; The buffer is in the kernel's tables (kernel/tty.inc): the routine keeps the buffer's segment in BP and loads it
; into ES only to store a character, so the routines it calls (the key hook draws) find DS = ES = the kernel's data.
;   in:  ES:DI = the buffer (room for CONSOLE_LINE_MAX + 1 bytes; ES the kernel's data or KTAB_SEG)
;   out: CF clear and CX = the bytes (the newline included); or CF set and CX = 0 when the line was abandoned
console_read_line:
        push ax
        push bx
        push si
        push bp
        push es
        mov bp, es                      ; BP = the buffer's segment
        push ds
        pop es                          ; ES = the kernel's, while other routines run
        xor bx, bx                      ; BX = the characters so far
.key:   call console_getkey
        jc .cancel
        mov si, [tty_this]
        test al, al
        jz .key                         ; a key without a character
        cmp al, KEY_ENTER
        je .enter                       ; (CR ends a line whether ICRNL makes it NL or not)
        cmp al, ASCII_LF
        je .enter
        cmp al, [si + tty_t.cc + VERASE]
        je .erase
        cmp al, KEY_BACKSPACE
        je .erase
        cmp al, [si + tty_t.cc + VKILL]
        je .kill
        cmp al, [si + tty_t.cc + VEOF]
        je .done
        cmp al, ' '
        jb .key                         ; other control characters
        cmp al, '~'
        ja .key                         ; above 7Eh: not plain ASCII
        cmp bx, CONSOLE_LINE_MAX
        jae .key                        ; full
        call .store
        inc bx
        call .echo
        jmp .key
.erase: test bx, bx
        jz .key
        dec bx
        call .rub
        jmp .key
.kill:  test bx, bx
        jz .key
        dec bx
        call .rub
        jmp .kill
.enter: mov al, ASCII_LF
        call .store
        inc bx
        test byte [si + tty_t.lflag], ECHO
        jz .done
        call console_newline
.done:  mov cx, bx
        clc
        jmp .out
.cancel:
        xor cx, cx
        stc
.out:   pop es
        pop bp
        pop si
        pop bx
        pop ax
        ret
.store: push es                         ; AL into the buffer, at BX
        mov es, bp
        mov [es:di + bx], al
        pop es
        ret
.echo:  test byte [si + tty_t.lflag], ECHO
        jz .quiet
        call console_putc
.quiet: ret
.rub:   test byte [si + tty_t.lflag], ECHO
        jz .quiet
        jmp console_rub_out

; console_rub_out: remove the character before the cursor from the screen and the terminal: back, blank, back.
;   in:  nothing
;   out: nothing
console_rub_out:
        push ax
        mov al, KEY_BACKSPACE
        call console_putc
        mov al, ' '
        call console_putc
        mov al, KEY_BACKSPACE
        call console_putc
        pop ax
        ret

        section .rodata
; Escape sequences from a serial terminal: the byte that ends "ESC [" or "ESC O", and the number before "~".
console_esc_final   db "A", KBD_KEY_UP, "B", KBD_KEY_DOWN, "C", KBD_KEY_RIGHT, "D", KBD_KEY_LEFT
                    db "H", KBD_KEY_HOME, "F", KBD_KEY_END
                    db "P", KBD_KEY_F1, "Q", KBD_KEY_F1 + 1, "R", KBD_KEY_F1 + 2, "S", KBD_KEY_F1 + 3, 0
console_esc_tilde   db "1", KBD_KEY_HOME, "2", KBD_KEY_INSERT, "3", KBD_KEY_DELETE, "4", KBD_KEY_END
                    db "5", KBD_KEY_PGUP, "6", KBD_KEY_PGDN, "7", KBD_KEY_HOME, "8", KBD_KEY_END, 0

        section .data
console_notify      dw 0                ; the hooks (console_set_wait_hooks)
console_wait        dw console_rest

        section .bss
console_serial_paused resb 1            ; 1 while COM1 is the serial device's (console_serial_pause)
console_pushed      resb 1              ; 1 when console_pushed_byte is the next byte from COM1
console_pushed_byte resb 1
