; kernel/tty.inc: the terminal devices, tty1 to tty8: each one's input queue, line, modes, signal characters, session
; and foreground group.
;
; Job: make every terminal a device of its own, as UNIX's ttys are. A terminal (vt_t, kernel/vt.inc) is a grid of
; cells drawn on the screen; a TERMINAL DEVICE (tty_t, here) is what programs read and write through /dev/ttyN: its
; own INPUT QUEUE of keys, its own line being read (kernel/console.inc), its own MODES (termios: the flags and the
; special characters, kernel/syscall/sys_tty.inc), its pending signal character (Ctrl+C) waiting to be taken, the
; SESSION it is the controlling terminal of, and its FOREGROUND PROCESS GROUP (the one Ctrl+C reaches). tty1 (unit 0) is the
; console: tty1's grid, the keyboard, COM1 for a serial terminal, and init's shell. tty2 to tty8 (units 1-7) are
; PSEUDO-TERMINALS (kernel/fs/pty.inc): each opening of /dev/ptmx takes the lowest free unit, with no grid; the window
; server's terminal windows are such terminals, drawn by the server.
;
; THE KEYBOARD'S KEYS. The keyboard's interrupt only stores each key in the keyboard's ring (drivers/kbd.inc). They are
; taken from there by tty_route_keys, run as part of the kernel's STEP (kernel/syscall/tty_session.inc): at a moment
; when the kernel may draw, never inside an interrupt handler. Each key goes first to the key hook (the screens:
; Alt+F1, Alt+F7, and every key while /dev/fb0's owner has the screen; kernel/fs/fb.inc), which may take it; any other
; key goes to tty1, into its queue, and the notify hook is told (it wakes the readers; kernel/syscall/sys_tty.inc).
; A signal character (tty_signal_key: Ctrl+C, Ctrl+\ and Ctrl+Z while ISIG is set) is not queued: it is the
; terminal's pending character, what was queued before it is thrown away (as UNIX flushes the input queue), and its
; signal goes to the terminal's foreground group. (A pseudo-terminal's keys come from its master's writes:
; kernel/fs/pty.inc; COM1's bytes are looked at in its interrupt: kernel/console.inc.)
;
; THE TERMINAL ACTED ON. kernel/console.inc's routines (putc, getkey, read_line, the INTR) act on the terminal device
; tty_this names, and kernel/ansi.inc and kernel/vt.inc on its grid (vt_this): tty_select chooses both. At rest it is
; tty1, so what the kernel itself prints goes to the console; whoever selects another puts tty1 back before it
; returns, and a reader that sleeps selects its terminal again when it wakes (tty_wait). Output to a terminal that has
; hung up (TTY_OPEN off) is dropped.
;
; MEMORY. Decided 2026-12-07: a record (tty_t, 102 bytes) is in the kernel's .bss, but its line (tty_lines_t, 124
; bytes) is in the kernel's tables (section .ktab, KTAB_SEG: kernel/pm/gdt.inc), outside the kernel's 64 KB; the
; record's .lines says where. The line's reader (console_read_line, tty_read_raw) works on its buffer through ES, and
; tty_read copies the line to the reader from there (copy_to_user_es).

TTY_MAX             equ 8               ; tty1 (the console) and seven pseudo-terminals
TTY_CONSOLE         equ 0               ; tty1's unit: units count from 0, the names from 1 ("tty" unit + 1)
TTY_CTTY            equ 0xFF            ; /dev/tty's unit: the opening process's controlling terminal
TTY_QUEUE_SIZE      equ 32              ; keys a terminal's input queue holds (a power of two; 31 in use at most:
                                        ;   two mouse reports of a terminal window, kernel/fs/pty.inc)
TTY_OPEN            equ 0x01            ; flags: the terminal is there (tty1 always; a pseudo-terminal while its master is)
TTY_HUNGUP          equ 0x02            ;   its master has closed: its unit is freed once no process reads it
TTY_DEAD            equ 0xFE            ; FILE_TTY_UNIT of an open terminal file whose terminal has hung up (tty_hangups)
TTY_PTY             equ 0x20            ;   a pseudo-terminal: no grid; its output goes to its master (kernel/fs/pty.inc)

; One terminal device.
struc tty_t
    .vt         resw 1                  ; its grid and cursor (a vt_t: tty1's), or 0 (a pseudo-terminal)
    .flags      resb 1                  ; TTY_OPEN, TTY_HUNGUP, TTY_PTY
    .intr       resb 1                  ; the signal character typed at it and pending (Ctrl+C: 03h), or 0
    .head       resb 1                  ; its input queue: the next key to take,
    .tail       resb 1                  ; and where the next key goes
    .last       resb 1                  ; the last byte written to it (an LF after a CR needs no CR added)
    .oflag      resb 1                  ; its modes (termios, kernel/syscall/sys_tty.inc): OPOST, ONLCR
    .iflag      resw 1                  ;   ICRNL
    .lflag      resw 1                  ;   ISIG, ICANON, ECHO, TOSTOP ...
    .cc         resb TTY_CC_KEPT        ;   the special characters, VMIN and VTIME (c_cc[0] to c_cc[10])
    .pad        resb 1
    .session    resw 1                  ; the session it is the controlling terminal of (its leader's pid), or 0
    .fg_pgrp    resw 1                  ; its foreground process group: Ctrl+C's SIGINT goes to it
    .reader     resw 1                  ; the pid of the process editing a line on it, or 0
    .pending    resw 1                  ; where the unread part of its line starts,
    .pending_len resw 1                 ; and how many bytes of it are left
    .queue      resw TTY_QUEUE_SIZE     ; keys: the character, then the key code (KBD_KEY_*)
    .lines      resw 1                  ; its line and history: a tty_lines_t, an offset in KTAB_SEG
    .master     resw 1                  ; a pseudo-terminal's: the pid of the process that opened its master
    .ring       resw 1                  ;   its output on the way to the master: a ring of PTY_RING_SIZE in KTAB_SEG,
    .out_head   resw 1                  ;   the next byte the master reads,
    .out_tail   resw 1                  ;   and where the next byte written goes
    .ws_row     resb 1                  ;   its size, as the master set it (TIOCSWINSZ)
    .ws_col     resb 1
endstruc

; A terminal device's line, in the kernel's tables (KTAB_SEG).
struc tty_lines_t
    .line       resb CONSOLE_LINE_MAX + 4   ; the line read last and its newline, or a non-canonical read's bytes
endstruc

        section .rodata
; A new terminal's modes, as Linux's: tty_t from .oflag to .cc (tty_defaults).
tty_default_modes:
        db OPOST | ONLCR
        dw ICRNL
        dw ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN
        db 0x03, 0x1C, KEY_BACKSPACE, 0x15, 0x04, 0, 1, 0, 0x11, 0x13, 0x1A    ; VINTR ... VSUSP
tty_default_modes_end:

        section .data
tty_this            dw tty_table        ; the terminal device the console's routines act on

        section .bss
tty_table           resb TTY_MAX * tty_t_size
tty_table_end:

        section .ktab
tty_lines           resb TTY_MAX * tty_lines_t_size     ; unit n's is the nth

        section .text

; tty_init: tty1, the console's terminal device: open, on tty1's grid, init's process group in the foreground.
;   in:  nothing
;   out: nothing
tty_init:
        push si
        mov si, tty_table
        mov word [si + tty_t.vt], vt_tty1
        mov byte [si + tty_t.flags], TTY_OPEN
        mov word [si + tty_t.fg_pgrp], PID_INIT
        mov word [si + tty_t.session], PID_INIT ; init's session's controlling terminal
        mov word [si + tty_t.lines], tty_lines  ; unit 0's: the first
        call tty_defaults
        pop si
        ret

; tty_defaults: give a terminal device a new terminal's modes (tty_default_modes).
;   in:  SI = the terminal device
;   out: nothing
tty_defaults:
        pusha
        lea di, [si + tty_t.oflag]
        mov si, tty_default_modes
        mov cx, tty_default_modes_end - tty_default_modes
        rep movsb
        popa
        ret

; tty_record: a unit's terminal device.
;   in:  AL = the unit (0 to TTY_MAX - 1)
;   out: SI = its tty_t
tty_record:
        push ax
        push dx
        xor ah, ah
        mov si, tty_t_size
        mul si
        add ax, tty_table
        mov si, ax
        pop dx
        pop ax
        ret

; tty_select: make a terminal device the one the console's routines act on, its grid the one vt_this names. Keeps
; the flags.
;   in:  BX = the terminal device (a tty_t)
;   out: BX = the one selected before
tty_select:
        push ax
        xchg bx, [tty_this]
        mov ax, bx                      ; AX = the one before
        mov bx, [tty_this]
        mov bx, [bx + tty_t.vt]
        pushf                           ; (the flags are kept: callers carry CF across this)
        test bx, bx
        jz .no_grid                     ; a pseudo-terminal has none: vt_this is left as it was
        mov [vt_this], bx
.no_grid:
        popf
        mov bx, ax
        pop ax
        ret

; tty_alloc: the lowest pseudo-terminal's unit that is free: not open, and left by every process of its last user.
;   in:  nothing
;   out: CF clear and AL = the unit (1 to TTY_MAX - 1); or CF set when all are in use
tty_alloc:
        push si
        mov al, TTY_CONSOLE + 1
.next:  call tty_record
        cmp byte [si + tty_t.flags], 0
        je .found
        inc al
        cmp al, TTY_MAX
        jb .next
        stc
        jmp .done
.found: clc
.done:  pop si
        ret

; tty_reset: empty a unit's terminal device (closed, no grid, a new terminal's modes), for a new user.
;   in:  AL = the unit
;   out: SI = its tty_t
tty_reset:
        push ax
        push cx
        push di
        push es
        call tty_record
        push ax
        mov di, si
        mov cx, tty_t_size
        xor al, al
        rep stosb                       ; (ES = DS: the kernel's data)
        pop ax                          ; its lines: tty_lines + unit * tty_lines_t_size
        xor ah, ah
        imul ax, ax, tty_lines_t_size
        add ax, tty_lines
        mov [si + tty_t.lines], ax
        pop es
        call tty_defaults
        pop di
        pop cx
        pop ax
        ret

; tty_queue_put: add a key to a terminal's input queue; when the queue is full, the key is dropped.
;   in:  SI = the terminal device, AX = the key (AL the character, AH the key code)
;   out: nothing
tty_queue_put:
        push bx
        push cx
        mov cl, [si + tty_t.tail]
        mov ch, cl
        inc ch
        and ch, TTY_QUEUE_SIZE - 1
        cmp ch, [si + tty_t.head]
        je .full
        mov bl, cl
        xor bh, bh
        shl bx, 1
        mov [si + bx + tty_t.queue], ax
        mov [si + tty_t.tail], ch
.full:  pop cx
        pop bx
        ret

; tty_queue_take: take the next key from a terminal's input queue; never waits.
;   in:  SI = the terminal device
;   out: CF clear and AX = the key; or CF set (AX unchanged) when the queue is empty
tty_queue_take:
        push bx
        mov bl, [si + tty_t.head]
        cmp bl, [si + tty_t.tail]
        je .none
        xor bh, bh
        shl bx, 1
        mov ax, [si + bx + tty_t.queue]
        shr bx, 1
        inc bl
        and bl, TTY_QUEUE_SIZE - 1
        mov [si + tty_t.head], bl
        pop bx
        clc
        ret
.none:  pop bx
        stc
        ret

; tty_route_keys: take every key waiting in the keyboard's ring: the key hook's first, then into tty1's queue
; (Ctrl+C: its INTR), telling the notify hook of each. Part of the kernel's step: it may draw (a switch of screens),
; so never from an interrupt handler.
;   in:  nothing (interrupts on)
;   out: nothing
tty_route_keys:
        push ax
        push bx
        push si
.next:  call kbd_poll                   ; AL, AH = the key, BL = the modifiers
        jc .done
        cmp word [console_key_hook], 0
        je .route
        call [console_key_hook]
        jc .next                        ; taken: a screen's key, or /dev/fb0's owner's
.route: mov si, tty_table               ; tty1: the one terminal the keyboard types into
        cli                             ; (as from an input driver)
        call tty_signal_key
        jc .tell                        ; a signal character: not queued
        call tty_queue_put
.tell:  cmp word [console_notify], 0
        je .told
        call [console_notify]
.told:  sti
        jmp .next
.done:  pop si
        pop bx
        pop ax
        ret

; tty_signal_key: is a character typed at a terminal one of its signal characters (ISIG set: VINTR, VQUIT, VSUSP)? If
; so it is acted on: it becomes the terminal's pending character (shown as "^C" when taken), the input before it is
; thrown away, and its signal (SIGINT, SIGQUIT, SIGTSTP) goes to the terminal's foreground group.
;   in:  SI = the terminal device, AL = the character; interrupts off
;   out: CF set when it was one (it is not input); else CF clear
tty_signal_key:
        test al, al
        jz .no                          ; (a key without a character; a character set to 0 is off)
        test byte [si + tty_t.lflag], ISIG
        jz .no
        push cx
        mov cl, SIGINT
        cmp al, [si + tty_t.cc + VINTR]
        je .signal
        mov cl, SIGQUIT
        cmp al, [si + tty_t.cc + VQUIT]
        je .signal
        mov cl, SIGTSTP
        cmp al, [si + tty_t.cc + VSUSP]
        je .signal
        pop cx
.no:    clc
        ret
.signal:
        push ax
        mov [si + tty_t.intr], al
        mov al, [si + tty_t.tail]
        mov [si + tty_t.head], al       ; the keys typed before it are thrown away
        mov ax, [si + tty_t.fg_pgrp]
        call proc_signal_group
        pop ax
        pop cx
        stc
        ret
