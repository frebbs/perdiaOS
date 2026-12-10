; kernel/fs/pty.inc: pseudo-terminals: /dev/ptmx and the terminals it gives.
;
; Job: a PSEUDO-TERMINAL is a terminal device with a program at its other end instead of a screen and a keyboard, as
; UNIX's ptys are: the program that opened /dev/ptmx holds its MASTER, and the terminal itself (the SLAVE) is a
; terminal device like any other, /dev/ttyN, which a shell reads and writes. What the shell writes, the master reads;
; what the master writes, the shell reads as typed keys. The window server (step 14) runs a terminal emulator so: it
; opens /dev/ptmx for each terminal window, starts /bin/sh on the terminal it is given, and draws what it reads.
;
; Decided 2026-12-07: a pseudo-terminal is one of the terminal devices' UNITS, tty2-tty8 (kernel/tty.inc), with
; TTY_PTY set and no grid: so the line editor (kernel/console.inc), echo, Ctrl+C and its SIGINT, the foreground group,
; termios and the hangup are the same code as every terminal's. Linux names its slaves /dev/pts/N; perdiaOS's are the
; /dev/ttyN that exist already, and TIOCGPTN gives N; all seven units are pseudo-terminals' (tty1 is the console).
;
;   OUTPUT (slave to master): console_putc sends each byte of a pseudo-terminal to pty_putc, into its RING of
;   PTY_RING_SIZE bytes in the kernel's tables (KTAB_SEG); write turns LF into CR LF there as on every terminal. A
;   write that finds the ring full sleeps until the master has read (pty_wait_room); the line editor's echo is
;   dropped instead (it runs where it cannot sleep, and the master is the one typing). The master's read waits for a
;   byte, then gives all it can; the first byte into an empty ring also lets the master's owner run next
;   (sched_hand_to, once a jiffy at most), as the master's write lets the terminal's reader: a typed key's echo is
;   not held back by other programs. FIONREAD says how many wait, so a program that serves several terminals reads only
;   those with something to read; poll (kernel/syscall/sys_poll.inc) waits for any of them.
;   INPUT (master to slave): the master's write is taken as keys, as COM1's bytes are: the terminal's signal characters
;   (03h, Ctrl+C: SIGINT to its foreground group; kernel/tty.inc) are acted on, 7Fh is Backspace, LF is Enter, and a terminal's escape sequences (ESC [ A for
;   Up, ESC [ 3 ~ for Delete) become those keys, in the console's tables. Keys go into the terminal's input queue
;   (31 keys); a write that finds it full gives back what it has taken (a short write), or sleeps when it took none.
;   At most TTY_CHUNK bytes are taken per write.
;   A MOUSE REPORT (xterm's SGR form, ESC [ < b ; x ; y M or m: what the window server writes for a program that asked
;   for the mouse, user/wm/term_mouse.inc) is no key of the tables: its ESC goes in as the Esc key and the rest as
;   characters, which the program reads back as the bytes written. Decided 2026-12-10 (step/term-mouse): a report is
;   taken WHOLE OR NOT AT ALL: one that does not fit in the room the queue has left is dropped and the write goes
;   on, so a program never reads half a report, and the window server never sleeps on a program that does not read
;   (a click lost to a busy program is a click a person makes again; a key is not dropped so).
;   THE SIZE: TIOCSWINSZ on the master sets the terminal's rows and columns, which TIOCGWINSZ on the terminal reads
;   (tty1 answers with the console's); a change sends SIGWINCH to the terminal's foreground group.
;   THE CONTROLLING TERMINAL: ioctl(fd, TIOCSCTTY) makes the terminal the controlling terminal of the caller's session
;   (proc_t.tty, tty_t.session), with the caller's process group in its foreground: what a terminal emulator's child
;   does, after setsid, before it runs the shell. Decided 2026-12-10 (TD-178): only a session's leader without a
;   terminal may, as on Linux.
;   THE MASTER BELONGS to its open file (kernel/fs/files.inc): a child's copy, closed before it runs the shell, only
;   counts it down. When its last descriptor is closed (or the last process holding one ends), the terminal HANGS UP:
;   its readers get the end of file and its writers EIO, its processes SIGHUP from the kernel's step, which also takes
;   the terminal from them (kernel/syscall/tty_session.inc), and the unit is free again. tty_t.master keeps the opener's pid, to hand it the
;   CPU when output comes.

PTY_RING_SIZE       equ 1024            ; a pseudo-terminal's output on the way to its master (a power of two)
PTY_RING_MASK       equ PTY_RING_SIZE - 1
PTY_ROWS            equ 30              ; the size until the master sets one: the console's
PTY_COLS            equ 80
PTY_INT_SIZE        equ 4               ; ioctl's int
PTMX_RDEV           equ 0x0502          ; Linux's number for /dev/ptmx: major 5, minor 2

        section .ktab
pty_rings           resb (TTY_MAX - 1) * PTY_RING_SIZE  ; unit n's is the (n - 1)th

        section .bss
pty_handed          resw 1              ; the jiffy (low word) of pty_putc's last hand-off to a master's owner

        section .text

; pty_open: /dev/ptmx is opened: the lowest free unit, tty2-tty8, becomes a pseudo-terminal, its master the
; caller's.
;   in:  nothing
;   out: CF clear and AL = the unit; or CF set and AX = ENXIO when every unit is in use
pty_open:
        push bx
        push si
        call tty_alloc                  ; AL = the unit
        jc .none
        call tty_reset                  ; SI = its tty_t, empty
        mov byte [si + tty_t.flags], TTY_OPEN | TTY_PTY
        mov bx, [proc_current]
        mov bx, [bx + proc_t.pid]
        mov [si + tty_t.master], bx
        push ax
        xor ah, ah
        dec ax
        imul ax, ax, PTY_RING_SIZE
        add ax, pty_rings
        mov [si + tty_t.ring], ax
        pop ax
        mov byte [si + tty_t.ws_row], PTY_ROWS
        mov byte [si + tty_t.ws_col], PTY_COLS
        clc
        jmp .done
.none:  mov ax, ENXIO
.done:  pop si
        pop bx
        ret

; pty_close: a master's open file is closed for the last time (the close hook): the terminal hangs up (the file's
; header).
;   in:  BX = the open file (NODE_PTMX)
;   out: nothing
pty_close:
        push ax
        push si
        push di
        mov al, [bx + FILE_TTY_UNIT]
        call tty_record
        test byte [si + tty_t.flags], TTY_PTY
        jz .done
        mov byte [si + tty_t.flags], TTY_HUNGUP
        mov byte [si + tty_t.intr], 0
        mov word [si + tty_t.pending_len], 0
        mov word [si + tty_t.master], 0
        pushf
        cli
        mov ax, CHAN_TTY
        call proc_wakeup                ; its readers and writers see the hangup
        popf
.done:  pop di
        pop si
        pop ax
        ret

; pty_putc: one byte of a pseudo-terminal's output into its ring, for the master; dropped when the ring is full.
; The master's reader is woken when the ring was empty.
;   in:  AL = the byte, SI = the terminal device
;   out: nothing
pty_putc:
        push ax
        push bx
        push dx
        push es
        mov bx, [si + tty_t.out_tail]
        mov dx, bx
        inc dx
        and dx, PTY_RING_MASK
        cmp dx, [si + tty_t.out_head]
        je .done                        ; full
        push bx
        add bx, [si + tty_t.ring]
        push KTAB_SEG
        pop es
        mov [es:bx], al
        pop bx
        mov [si + tty_t.out_tail], dx
        cmp bx, [si + tty_t.out_head]
        jne .done                       ; it was not empty: no reader sleeps
        pushf
        cli
        mov ax, CHAN_TTY
        call proc_wakeup
        mov ax, CHAN_POLL               ; (the window server waits in poll: kernel/syscall/sys_poll.inc)
        call proc_wakeup
        mov ax, [pit_jiffy_count]       ; and the master's owner runs next (sched_hand_to), so that what a program
        cmp ax, [pty_handed]            ; prints is on the screen at once even while others keep the CPU busy: once
        je .woken                       ; a jiffy at most, so that a flood of output is still read in large pieces
        mov [pty_handed], ax
        mov ax, [si + tty_t.master]
        call proc_find                  ; BX = its entry
        jc .woken
        call sched_hand_to
.woken: popf
.done:  pop es
        pop dx
        pop bx
        pop ax
        ret

; pty_wait_room: before write puts a byte on a terminal: for a pseudo-terminal, wait until its ring has room for it
; and the CR that may go before it. Any other terminal goes on at once.
;   in:  DI = the terminal device (the one selected)
;   out: CF clear when the byte may go; CF set when the write must stop (a signal, or the terminal hung up)
pty_wait_room:
        test byte [di + tty_t.flags], TTY_PTY
        jz .go
        push ax
        push bx
.look:  cli
        test byte [di + tty_t.flags], TTY_PTY
        jz .stop                        ; hung up
        mov ax, [di + tty_t.out_head]
        sub ax, [di + tty_t.out_tail]
        dec ax
        and ax, PTY_RING_MASK           ; AX = the free bytes
        cmp ax, 2
        jae .room
        call proc_signalled
        jc .stop
        mov ax, CHAN_TTY
        call proc_sleep
        mov bx, di
        call tty_select                 ; (others selected theirs while it slept)
        jmp .look
.room:  sti
        pop bx
        pop ax
.go:    clc
        ret
.stop:  sti
        pop bx
        pop ax
        stc
        ret

; pty_terminal: the terminal device of a master's open file.
;   in:  BX = the open file (NODE_PTMX)
;   out: CF clear and SI = the terminal device; or CF set and AX = EIO when it has hung up
pty_terminal:
        push ax
        mov al, [bx + FILE_TTY_UNIT]
        call tty_record
        pop ax
        test byte [si + tty_t.flags], TTY_PTY
        jz .hungup
        clc
        ret
.hungup:
        mov ax, EIO
        stc
        ret

; pty_read: read(fd, buffer, count) on a master: wait for the terminal's output, then give as much as there is, up to
; count.
;   in:  BX = the open file, CX = the buffer's offset in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read; or CF set and AX = EINTR (a signal came first) or EIO (hung up)
pty_read:
        call pty_terminal               ; SI = the terminal device
        jc .done
        xor ax, ax
        test dx, dx
        jz .done                        ; (CF clear)
        cli
.look:  test byte [si + tty_t.flags], TTY_PTY
        jz .hungup
        mov ax, [si + tty_t.out_head]
        cmp ax, [si + tty_t.out_tail]
        jne .some
        call proc_signalled
        jc .signalled
        mov ax, CHAN_TTY
        call proc_sleep
        jmp .look
.some:  sti
        mov di, cx                      ; DI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes given
.piece: mov bx, [si + tty_t.out_head]
        mov cx, [si + tty_t.out_tail]
        sub cx, bx                      ; the bytes up to the tail,
        je .given
        jae .sized
        mov cx, PTY_RING_SIZE           ; or, when the ring wraps, up to its end
        sub cx, bx
.sized: cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push si
        push es
        mov ax, [si + tty_t.ring]
        add ax, bx
        mov si, ax
        push KTAB_SEG
        pop es
        call copy_to_user_es
        pop es
        pop si
        add di, cx
        add bp, cx
        sub dx, cx
        add bx, cx
        and bx, PTY_RING_MASK
        mov [si + tty_t.out_head], bx
        test dx, dx
        jnz .piece
.given: pushf
        cli
        mov ax, CHAN_TTY
        call proc_wakeup                ; a writer waiting for room
        popf
        mov ax, bp
        clc
.done:  ret
.hungup:
        sti
        mov ax, EIO
        stc
        ret
.signalled:
        sti
        mov ax, EINTR
        stc
        ret

; pty_write: write(fd, buffer, count) on a master: the bytes become keys typed at the terminal (the file's header).
;   in:  BX = the open file, CX = the buffer's offset in the caller's segment, DX = count
;   out: CF clear and AX = the bytes taken (at most TTY_CHUNK; fewer when the input queue filled); or CF set and
;        AX = EINTR (a signal came while the queue was full) or EIO (hung up); or CF set for a bad buffer (no key
;        typed: the call gives -EFAULT)
pty_write:
        call pty_terminal               ; SI = the terminal device
        jc .done
        xor bp, bp                      ; BP = 1 when the buffer is cut at TTY_CHUNK
        cmp dx, TTY_CHUNK
        jbe .copy
        mov dx, TTY_CHUNK
        inc bp
.copy:  push si
        mov si, cx
        mov di, tty_chunk
        mov cx, dx
        call copy_from_user
        pop si
        jc .done                        ; a bad pointer: no keys typed (the call gives -EFAULT)
        mov bx, tty_chunk
        add bx, dx                      ; BX = the end of the bytes
        mov di, tty_chunk               ; DI = the next byte
.byte:  cmp di, bx
        jae .taken
        mov al, [di]
        cli
        call tty_signal_key             ; a signal character (kernel/tty.inc): not a key
        sti
        jc .signal
        call pty_report                 ; a mouse report with no room: CX = its bytes, dropped whole
        jnc .decode
        add di, cx
        jmp .byte
.decode:
        call pty_decode                 ; AX = the key, CX = its bytes
        jc .taken                       ; an escape sequence cut by the chunk's end: the next write has it
        cli
        push ax
        mov al, [si + tty_t.tail]
        inc ax
        and al, TTY_QUEUE_SIZE - 1
        cmp al, [si + tty_t.head]
        pop ax
        jne .put
        sti                             ; the input queue is full
        cmp di, tty_chunk
        jne .taken                      ; some keys went in: a short write
        call proc_signalled
        mov ax, EINTR
        jc .done
        mov ax, CHAN_TTY
        cli
        call proc_sleep
        sti
        test byte [si + tty_t.flags], TTY_PTY
        jnz .byte
        mov ax, EIO
        stc
        ret
.put:   call tty_queue_put
        add di, cx
        clc                             ; (not the INTR)
        call pty_notify
        jmp .byte
.signal:
        inc di
        call pty_notify                 ; its readers give up
        jmp .byte
.taken: sti
        mov ax, [si + tty_t.reader]     ; the process editing a line there (a shell) runs next: its echo comes at once
        call proc_find                  ; BX = its entry (pid 0: no process)
        jc .count
        call sched_hand_to
.count: mov ax, di
        sub ax, tty_chunk
        clc
.done:  ret

; pty_notify: tell the terminal's readers that input came (tty_input, with interrupts off as from an input driver).
;   in:  AL = the character, SI = the terminal device
;   out: nothing; the flags kept but for IF
pty_notify:
        pushf
        cli
        call tty_input
        popf
        ret

; pty_report: do the bytes at DI start a mouse report (ESC [ < ... M or m, the final letter within the bytes written)
; that the input queue has no room for (the file's header)?
;   in:  DI = the first byte, BX = the end of the bytes, SI = the terminal device
;   out: CF set and CX = the report's bytes when it is one with no room; else CF clear (CX kept)
pty_report:
        push ax
        push di
        mov ax, bx
        sub ax, di
        cmp ax, 4                       ; ESC [ < M at the least
        jb .keep
        cmp word [di], KEY_ESCAPE | ('[' << 8)
        jne .keep
        cmp byte [di + 2], '<'
        jne .keep
        add di, 3
.scan:  cmp di, bx
        jae .keep                       ; no final letter in this write: bytes as any others
        mov al, [di]
        inc di
        cmp al, 'M'
        je .final
        cmp al, 'm'
        jne .scan
.final: pop ax                          ; AX = the report's first byte
        push ax
        push cx
        mov cx, di
        sub cx, ax                      ; CX = its bytes
        mov al, [si + tty_t.tail]
        sub al, [si + tty_t.head]
        and al, TTY_QUEUE_SIZE - 1      ; AL = the keys in the queue (one place is always left empty)
        mov ah, TTY_QUEUE_SIZE - 1
        sub ah, al                      ; AH = the room left
        cmp ah, cl
        jae .room
        add sp, 2                       ; (CX = the bytes, given back)
        stc
        jmp .done
.room:  pop cx
.keep:  clc
.done:  pop di
        pop ax
        ret

; pty_decode: the key the bytes at DI make, as a terminal sends them: a character, or an escape sequence of the
; console's tables (console_esc_final, console_esc_tilde). DEL is Backspace, LF Enter; an ESC that starts no known
; sequence is the Esc key alone.
;   in:  DI = the first byte, BX = the end of the bytes, BP = 1 when more bytes follow in the caller's buffer
;   out: CF clear, AX = the key (AL the character or 0, AH the key code or 0), CX = its bytes; or CF set when an
;        escape sequence is cut by BX and BP = 1
pty_decode:
        push dx
        push si
        mov cx, 1
        mov al, [di]
        xor ah, ah
        cmp al, KEY_DELETE
        jne .not_del
        mov al, KEY_BACKSPACE
        jmp .key
.not_del:
        cmp al, ASCII_LF
        jne .not_lf
        mov al, KEY_ENTER
        jmp .key
.not_lf:
        cmp al, KEY_ESCAPE
        jne .key
        mov dx, bx
        sub dx, di                      ; DX = the bytes from the ESC to the end
        cmp dx, 3
        jb .short
        mov al, [di + 1]
        cmp al, '['
        je .sequence
        cmp al, 'O'
        jne .escape
.sequence:
        mov al, [di + 2]
        mov si, console_esc_final
        cmp al, '0'
        jb .look
        cmp al, '9'
        ja .look
        cmp dx, 4                       ; ESC [ <digit> ~
        jb .short
        cmp byte [di + 3], '~'
        jne .escape
        mov si, console_esc_tilde
        mov cl, 4
.look:  cmp byte [si], 0
        je .escape
        cmp al, [si]
        je .found
        add si, 2
        jmp .look
.found: mov ah, [si + 1]
        xor al, al
        cmp cl, 4
        je .key
        mov cl, 3
        jmp .key
.short: test bp, bp
        jnz .cut
.escape:
        mov ax, KEY_ESCAPE
        mov cx, 1
.key:   clc
        pop si
        pop dx
        ret
.cut:   pop si
        pop dx
        stc
        ret

; pty_ioctl: a master's requests: FIONREAD (the bytes waiting), TIOCGPTN (n of its /dev/ttyn), TIOCGPGRP (its
; terminal's foreground process group: the window server names the program in it), TIOCSWINSZ and TIOCGWINSZ (its
; terminal's size).
;   in:  BX = the open file (NODE_PTMX), CX = the request, DX = the argument (an offset in the caller's segment)
;   out: CF clear and AX = 0; or CF set and AX = EIO (hung up) or EINVAL (another request)
pty_ioctl:
        call pty_terminal               ; SI = the terminal device
        jc .done
        cmp cx, FIONREAD
        jne .not_count
        mov ax, [si + tty_t.out_tail]
        sub ax, [si + tty_t.out_head]
        and ax, PTY_RING_MASK
        jmp pty_put_int
.not_count:
        cmp cx, TIOCGPTN
        jne .not_number
        mov al, [bx + FILE_TTY_UNIT]
        xor ah, ah
        inc ax                          ; ttyn: unit + 1
        jmp pty_put_int
.not_number:
        cmp cx, TIOCGPGRP
        jne .not_group
        mov ax, [si + tty_t.fg_pgrp]    ; the terminal's foreground group, as its master sees it (the window's title)
        jmp pty_put_int
.not_group:
        mov bx, si
        cmp cx, TIOCSWINSZ
        je pty_set_size
        cmp cx, TIOCGWINSZ
        je pty_get_size
        mov ax, EINVAL
        stc
.done:  ret

; pty_put_int: an ioctl's int answer: AX, as 4 bytes at the argument.
;   in:  AX = the number (0 to 32767), DX = the argument
;   out: CF clear and AX = 0
pty_put_int:
        mov [tty_pgrp], ax              ; (tty_ioctl's int, free between calls)
        mov word [tty_pgrp + 2], 0
        mov si, tty_pgrp
        mov di, dx
        mov cx, PTY_INT_SIZE
        call copy_to_user
        xor ax, ax
        clc
        ret

; pty_get_size: TIOCGWINSZ: a terminal's size in cells: a pseudo-terminal's as its master set it, tty1's its grid's.
;   in:  BX = the terminal device, DX = the argument (a winsize_t)
;   out: CF clear and AX = 0
pty_get_size:
        mov di, tty_chunk
        mov cx, winsize_t_size
        xor al, al
        rep stosb
        mov ax, [bx + tty_t.ws_row]     ; AL = rows, AH = columns
        test byte [bx + tty_t.flags], TTY_PTY
        jnz .size
        mov si, [bx + tty_t.vt]
        mov al, [si + vt_t.rows]
        mov ah, [si + vt_t.cols]
.size:  mov [tty_chunk + winsize_t.row], al
        mov [tty_chunk + winsize_t.col], ah
        mov si, tty_chunk
        mov di, dx
        mov cx, winsize_t_size
        call copy_to_user
        xor ax, ax
        clc
        ret

; pty_set_size: TIOCSWINSZ: set a pseudo-terminal's size (rows and columns, each held to 1-255).
;   in:  BX = the terminal device, DX = the argument (a winsize_t)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (not a pseudo-terminal)
pty_set_size:
        test byte [bx + tty_t.flags], TTY_PTY
        jz .invalid
        mov si, dx
        mov di, tty_chunk
        mov cx, winsize_t_size
        call copy_from_user
        jc .invalid                     ; a bad pointer: the size stays (the call gives -EFAULT)
        mov ax, [tty_chunk + winsize_t.row]
        call .clamp
        mov dl, al
        mov ax, [tty_chunk + winsize_t.col]
        call .clamp
        mov ah, al
        mov al, dl                      ; AL = rows, AH = columns
        cmp ax, [bx + tty_t.ws_row]
        je .same
        mov [bx + tty_t.ws_row], ax     ; (.ws_col follows .ws_row)
        mov ax, [bx + tty_t.fg_pgrp]
        mov cl, SIGWINCH                ; the foreground learns of its new size
        call proc_signal_group
.same:  xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
.clamp: test ah, ah
        jz .low
        mov al, 0xFF
.low:   test al, al
        jnz .held
        inc ax
.held:  ret

; pty_set_ctty: TIOCSCTTY: the terminal becomes the controlling terminal of the caller's session, with the caller's
; process group in its foreground (the file's header). Only a session's leader that has no controlling terminal may
; take one, and only one that is no other session's.
;   in:  BX = the terminal device
;   out: CF clear and AX = 0; or CF set and AX = EPERM
pty_set_ctty:
        mov si, [proc_current]
        mov ax, [si + proc_t.pid]
        cmp ax, [si + proc_t.sid]
        jne .perm                       ; not a session's leader (setsid first)
        cmp byte [si + proc_t.tty], TTY_NONE
        jne .perm                       ; it has one already
        cmp word [bx + tty_t.session], 0
        jne .perm                       ; another session's
        mov [bx + tty_t.session], ax
        mov ax, [si + proc_t.pgid]
        mov [bx + tty_t.fg_pgrp], ax
        mov ax, bx
        sub ax, tty_table
        mov cl, tty_t_size
        div cl                          ; AL = the unit
        mov [si + proc_t.tty], al
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        xor ax, ax
        clc
        ret
.perm:  mov ax, EPERM
        stc
        ret
