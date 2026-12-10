; kernel/syscall/sys_tty.inc: reading and writing the terminals; their modes, sessions and foreground process
; groups; ioctl (54).
;
; Job: what read (3) and write (4) do when the descriptor is a terminal (kernel/fs/vfs.inc sends them here). There
; are eight terminal devices (kernel/tty.inc): /dev/tty1, the console, and /dev/tty2 to /dev/tty8, pseudo-terminals
; (kernel/fs/pty.inc: the window server's terminal windows are such); /dev/tty is the calling process's CONTROLLING
; TERMINAL (proc_t.tty, kept across fork and execve). An open terminal file names its unit (FILE_TTY_UNIT,
; kernel/fs/vfs.inc); descriptors 0, 1 and 2 of init are tty1, those of a terminal window's shell its pseudo-terminal.
;   write sends the bytes to the terminal: tty1's grid, drawn while the console has the screen and kept in the grid
;   when not, and COM1 too (kernel/console.inc, which understands ANSI escape sequences); a pseudo-terminal's master.
;   With OPOST and ONLCR (the default), a newline (LF) on its own goes out as CR LF, so text written with UNIX line
;   ends starts each line at the left.
;   read in the CANONICAL mode (ICANON, the default) waits for a whole line, which the terminal edits only by erasing
;   (VERASE, Backspace) and killing (VKILL, Ctrl+U), and returns it with its newline; VEOF (Ctrl+D) at a line's start
;   is the end of file (kernel/console.inc, console_read_line). A read asking for fewer bytes than the line has gets
;   the first part; the next read gets the rest. In the NON-CANONICAL mode (ICANON off: the shell's own line editor,
;   user/sh/edit.inc; /bin/launch) a read gives the keys as they come (tty_read_raw): a key's character, or for a key
;   without one the escape sequence a terminal sends (Up is ESC [ A, Delete ESC [ 3 ~: console_esc_final and
;   console_esc_tilde), whole in one read; how long it waits is VMIN and VTIME's, as on Linux:
;     VMIN 0, VTIME 0  what has come, maybe nothing;       VMIN 0, VTIME t  the first byte, or t tenths of a second;
;     VMIN n, VTIME 0  n bytes (or the count asked);       VMIN n, VTIME t  n bytes, or t tenths after the last one.
;   ECHO shows what is typed (in either mode); ICRNL reads Enter (CR) as NL.
; Decided 2026-12-10 (TECH_DEBT.md TD-120, paid): the modes are each terminal's own (tty_t.oflag to .cc), set and read
; as Linux's struct termios with TCSETS and TCGETS: the flags perdiaOS acts on are ISIG, ICANON, ECHO, TOSTOP, ICRNL,
; OPOST and ONLCR, the characters VINTR, VQUIT, VERASE, VKILL, VEOF, VSUSP, VMIN and VTIME; the rest are kept and
; given back. The modes stay with the terminal after its process ends, as on UNIX (the shell sets its own).
; A terminal that has HUNG UP (its master closed: kernel/syscall/tty_session.inc) gives 0 to read (the end of file)
; and -EIO to write and ioctl.
;
; SESSIONS AND JOB CONTROL (docs/PROCESSES.md). A terminal is the controlling terminal of at most one SESSION
; (tty_t.session): a session's leader without a terminal takes one with ioctl(TIOCSCTTY) (setsid first: a terminal
; emulator's child does so). Each terminal has a FOREGROUND PROCESS GROUP (tty_t.fg_pgrp: init's on tty1, the shell's
; on a pseudo-terminal), which the signal characters reach; the shell gives it to the job it runs in the foreground
; with ioctl(TIOCSPGRP) and takes it back when the job ends or stops, as UNIX shells do; ioctl(TIOCGPGRP) reads it.
; A process of another group (a BACKGROUND job) that reads its controlling terminal is sent SIGTTIN, and one that
; changes its modes or its foreground group, or writes to it while TOSTOP is set, SIGTTOU (tty_background): its group
; stops, and the call starts again when it is continued; one that ignores or blocks the signal gets -EIO for a read
; and goes on for the rest, as on Linux.
;
; SEVERAL PROCESSES share a terminal (docs/PROCESSES.md). A reader with no key to read SLEEPS on CHAN_TTY
; (tty_wait, the console's wait hook), and every key or byte that arrives wakes the readers (tty_input, the console's
; notify hook). One process at a time reads a line on a terminal: another reader of the same terminal sleeps until it
; is done (tty_t.reader).
;
; THE SIGNAL CHARACTERS (Ctrl+C, Ctrl+\, Ctrl+Z: kernel/tty.inc, tty_signal_key) interrupt both, in a process of the
; terminal's foreground group. A write stops before its next byte and returns what it has written, or -EINTR when
; that is nothing, as Linux's write does when a signal interrupts it. A read whose line the character abandoned
; returns -EINTR (the line is empty; nothing was typed that counts). A call that gives up for it TAKES it
; (tty_intr_take): it shows "^C" and throws away the rest of a line not yet read, as UNIX flushes the input queue. A
; program that does not ignore the signal then ends or stops (taking the character too, if no call did); the shell,
; which ignores SIGINT, just goes back to its prompt. Unlike UNIX, the character abandons the line of a reader that
; ignores the signal: that is how the shell's prompt is renewed.

TTY_CHUNK           equ 64              ; write copies this many bytes into the kernel at a time
TTY_PGRP_SIZE       equ 4               ; ioctl's process group: a C int
%if termios_t_size > TTY_CHUNK
%error "tty_chunk is too small to hold a termios"
%endif

        section .bss
tty_chunk           resb TTY_CHUNK
tty_pgrp            resd 1              ; ioctl's argument

        section .text

; tty_of_file: the terminal device of an open terminal file: its unit's, or for /dev/tty the calling process's
; controlling terminal.
;   in:  BX = the open file (a file_t of kind NODE_TTY)
;   out: CF clear and SI = the terminal device; or CF set and AX = EIO when it has hung up (or, for /dev/tty, the
;        process has no controlling terminal)
tty_of_file:
        push ax
        mov al, [bx + FILE_TTY_UNIT]
        cmp al, TTY_CTTY
        jne .unit
        mov si, [proc_current]
        mov al, [si + proc_t.tty]
.unit:  cmp al, TTY_DEAD
        jae .gone                       ; (TTY_DEAD, or TTY_NONE)
        call tty_record
        test byte [si + tty_t.flags], TTY_OPEN
        jz .gone
        pop ax
        clc
        ret
.gone:  pop ax
        mov ax, EIO
        stc
        ret

; tty_background: job control's check before a read (SIGTTIN), or a write with TOSTOP or a change of the modes or of
; the foreground group (SIGTTOU), of the running process's controlling terminal (the file's header).
;   in:  SI = the terminal device, AL = SIGTTIN or SIGTTOU
;   out: CF clear: the call goes on; or CF set and AX = EINTR (the group was sent the signal: the call starts again
;        once it is continued) or EIO (a read by a process that ignores or blocks SIGTTIN)
tty_background:
        push bx
        push cx
        push dx
        push di
        mov cl, al                      ; CL = the signal
        mov bx, [proc_current]
        mov al, [bx + proc_t.tty]
        cmp al, TTY_DEAD
        jae .go                         ; no controlling terminal
        push si
        call tty_record
        mov ax, si
        pop si
        cmp ax, si
        jne .go                         ; not its controlling terminal
        mov ax, [bx + proc_t.pgid]
        cmp ax, [si + tty_t.fg_pgrp]
        je .go                          ; the foreground
        mov al, cl
        call proc_signal_bit
        test [bx + proc_t.ignored + di], dl
        jnz .refused
        test [bx + proc_t.blocked + di], dl
        jnz .refused
        mov ax, [bx + proc_t.pgid]
        call proc_signal_group          ; its group stops
        mov ax, EINTR
        stc
        jmp .done
.refused:
        cmp cl, SIGTTIN
        jne .go
        mov ax, EIO
        stc
        jmp .done
.go:    clc
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret

; tty_write: write bytes from the calling program to a terminal, stopping early when a signal character is pending.
;   in:  BX = the open file, CX = the buffer's offset in the caller's segment, DX = count
;   out: CF clear and AX = bytes written (fewer than DX when a signal character or a bad pointer stopped it); or CF
;        set and AX = EINTR when one stopped it before the first byte (or SIGTTOU was sent), EIO when the terminal has
;        hung up, or EFAULT (a bad buffer, nothing written)
tty_write:
        call tty_of_file
        jc .done
        test word [si + tty_t.lflag], TOSTOP
        jz .write
        mov al, SIGTTOU
        call tty_background
        jc .done
.write: mov bx, si
        call tty_select                 ; BX = the terminal selected before
        push bx
        call tty_write_here
        pop bx
        call tty_select                 ; (it keeps CF)
.done:  ret

; tty_write_here: tty_write's work, on the terminal selected (tty_this).
;   in:  CX = the buffer's offset in the caller's segment, DX = count
;   out: as tty_write's
tty_write_here:
        mov si, cx                      ; SI walks the caller's buffer
        mov bx, dx                      ; BX = bytes left
.chunk: test bx, bx
        jz .done
        mov cx, bx
        cmp cx, TTY_CHUNK
        jbe .copy
        mov cx, TTY_CHUNK
.copy:  mov di, tty_chunk
        call copy_from_user
        jc .fault                       ; a bad pointer: nothing more is written
        add si, cx
        sub bx, cx
        push si
        mov si, tty_chunk
        mov di, [tty_this]
.out:   call tty_intr_here
        jc .interrupted
        call pty_wait_room              ; a pseudo-terminal's master may be behind (kernel/fs/pty.inc)
        jc .interrupted
        lodsb
        cmp al, ASCII_LF
        jne .put
        mov ah, [di + tty_t.oflag]
        and ah, OPOST | ONLCR
        cmp ah, OPOST | ONLCR
        jne .put
        cmp byte [di + tty_t.last], 13
        je .put
        push ax
        mov al, 13                      ; onlcr: LF becomes CR LF
        call console_putc
        pop ax
.put:   mov [di + tty_t.last], al
        call console_putc
        loop .out
        pop si
        jmp .chunk
.done:  mov ax, dx
        clc
        ret
.interrupted:
        pop si
        mov ax, dx                      ; written = count - (bytes after this chunk + bytes left in it)
        sub ax, bx
        sub ax, cx
        jz .none
        clc
        ret
.none:  call tty_intr_take
        mov ax, EINTR
        stc
        ret
.fault: mov ax, dx
        sub ax, bx                      ; the bytes written before it, or EFAULT
        jmp user_fault_after

; tty_read: read from a terminal into the calling program: a line (or the rest of one), or the keys of a
; non-canonical read. Only one process at a time reads at a terminal: the others sleep until it has its bytes.
;   in:  BX = the open file, CX = the buffer's offset in the caller's segment, DX = the most bytes to read
;   out: CF clear and AX = bytes read (0: the end of file, a hung-up terminal, or VMIN 0 and nothing typed); or CF
;        set and AX = EINTR when a signal character, or a signal, abandoned the read (or SIGTTIN was sent), or EIO
;        (SIGTTIN ignored)
tty_read:
        call tty_of_file                ; SI = the terminal device (it stays in SI)
        jc .hungup
        mov al, SIGTTIN
        call tty_background
        jc .done
        cli
.lock:  test byte [si + tty_t.flags], TTY_OPEN
        jz .hungup
        cmp word [si + tty_t.pending_len], 0
        jne .give
        cmp word [si + tty_t.reader], 0
        je .read
        call proc_signalled
        jc .signalled
        mov ax, CHAN_TTY
        call proc_sleep                 ; another process is reading on this terminal
        jmp .lock
.hungup:
        sti
        xor ax, ax                      ; the end of file
        clc
        ret
.signalled:
        sti
        mov ax, EINTR
        stc
        ret
.read:  mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        mov [si + tty_t.reader], ax
        sti
        push cx                         ; nothing waiting: read from its keys (or COM1, for tty1)
        push dx
        mov bx, si
        call tty_select                 ; BX = the terminal selected before
        push bx
        push es
        push KTAB_SEG                   ; the line is in the kernel's tables (kernel/tty.inc)
        pop es
        mov di, [si + tty_t.lines]      ; (tty_lines_t.line is at its start)
        test byte [si + tty_t.lflag], ICANON
        jz .raw
        call console_read_line          ; CX = its bytes, its newline included
        jmp .got
.raw:   call tty_read_raw               ; CX = the bytes
.got:   pop es
        pop bx
        call tty_select                 ; (it keeps CF)
        mov word [si + tty_t.reader], 0
        pushf
        mov ax, CHAN_TTY
        call proc_wakeup                ; the next reader's turn
        popf
        jc .interrupted
        mov ax, [si + tty_t.lines]
        mov [si + tty_t.pending], ax    ; (an offset in KTAB_SEG)
        mov [si + tty_t.pending_len], cx
        pop dx
        pop cx
.give:  sti
        mov di, cx                      ; DI = the caller's buffer
        mov cx, [si + tty_t.pending_len]
        cmp cx, dx
        jbe .copy
        mov cx, dx                      ; the caller wants less than is left
.copy:  push si
        push es
        push KTAB_SEG
        pop es
        mov si, [si + tty_t.pending]
        call copy_to_user_es
        pop es
        pop si
        add [si + tty_t.pending], cx
        sub [si + tty_t.pending_len], cx
        mov ax, cx
        clc
.done:  ret
.interrupted:
        pop dx
        pop cx
        mov bx, si
        call tty_select
        call tty_intr_take              ; (nothing to take when a signal, not a character, abandoned the read)
        call tty_select
        mov ax, EINTR
        stc
        ret

; tty_read_raw: a non-canonical read's bytes at the terminal selected: keys as they come, each whole (its character,
; or ESC [ and its letter, or ESC [ n ~), echoed when ECHO is set, until VMIN and VTIME say the read is done (the
; file's header), or there is no room for another whole key: a read of at least 4 bytes never ends inside a key's
; sequence (a read of fewer gets the rest of one next time). Once VMIN bytes are there the read ends with the key
; that made them up: with VMIN 1, a key per read (/bin/launch reads so), the keys typed ahead left for the next.
;   in:  ES:DI = where the bytes go (the terminal's line: room for CONSOLE_LINE_MAX + 4), DX = the most wanted
;   out: CF clear and CX = the bytes (0 when VMIN is 0 and nothing came in time); or CF set and CX = 0 when a signal
;        character, or a signal, gave the read up before any byte
tty_read_raw:
        push ax
        push bx
        push dx
        push si
        push bp
        push es
        pushf
        mov bp, es                      ; BP = the buffer's segment
        push ds
        pop es
        cmp dx, CONSOLE_LINE_MAX
        jbe .sized
        mov dx, CONSOLE_LINE_MAX
.sized: xor cx, cx                      ; CX = the bytes so far
        call .now                       ; BX = where VTIME counts from
.look:  call console_look               ; (interrupts off) AX = the key
        jc .none
        call .key                       ; its bytes, into the buffer
        jcxz .look                      ; (a key with none)
        call .now                       ; VTIME counts from the last byte
        mov si, [tty_this]
        mov al, [si + tty_t.cc + VMIN]
        xor ah, ah
        test ax, ax
        jz .more                        ; VMIN 0: all that has come
        cmp cx, ax
        jae .done                       ; VMIN's bytes: a key at a time, as programs that read keys expect
.more:  mov ax, cx
        add ax, 3
        cmp ax, dx
        jb .look                        ; room for another key, whole (a sequence is at most 4 bytes)
        jmp .done
.none:  test ax, ax
        jnz .give_up                    ; a signal character is pending
        mov si, [tty_this]
        mov ax, [si + tty_t.cc + VTIME] ; AL = VTIME, AH = VMIN
        call tty_read_enough
        jc .done
        call [console_wait]             ; CF set: a signal
        jnc .look
.give_up:
        jcxz .cancel
.done:  popf
        clc
        jmp .out
.cancel:
        popf
        stc
.out:   pop es
        pop bp
        pop si
        pop dx
        pop bx
        pop ax
        ret
.now:   push dx                         ; BX = the jiffy count's low word
        call pit_jiffies
        mov bx, ax
        pop dx
        ret
.key:   push si                         ; AL, AH = the key: its bytes at BP:DI + CX
        mov si, [tty_this]
        test al, al
        jz .sequence
        cmp al, KEY_ENTER
        jne .char
        test byte [si + tty_t.iflag + 1], ICRNL >> 8
        jz .char
        mov al, ASCII_LF
.char:  call .put
        test byte [si + tty_t.lflag], ECHO
        jz .keyed
        call console_putc
        jmp .keyed
.sequence:
        mov si, console_esc_final - 2   ; ESC [ and a letter,
.final: add si, 2
        cmp byte [si], 0
        je .tilde
        cmp ah, [si + 1]
        jne .final
        call .esc
        jmp .last
.tilde: mov si, console_esc_tilde - 2   ; or ESC [ a digit ~ (Insert, Delete, Page Up, Page Down)
.digit: add si, 2
        cmp byte [si], 0
        je .keyed                       ; neither: no bytes
        cmp ah, [si + 1]
        jne .digit
        call .esc
        mov al, [si]
        call .put
        mov al, '~'
        jmp .end
.last:  mov al, [si]
.end:   call .put
.keyed: pop si
        ret
.esc:   mov al, ASCII_ESC
        call .put
        mov al, '['
.put:   push bx                         ; AL into the buffer at CX
        push es
        mov es, bp
        mov bx, di
        add bx, cx
        mov [es:bx], al
        pop es
        pop bx
        inc cx
        ret

; tty_read_enough: VMIN and VTIME's answer for a non-canonical read that finds nothing more to take (the file's
; header): is it done, or does it wait? (/dev/ttyS0's read asks too: kernel/fs/ttys.inc.) The tick wakes CHAN_TTY's
; sleepers at every jiffy, so the time is looked at often.
;   in:  CX = the bytes so far, DX = the most wanted, AL = VTIME, AH = VMIN, BX = the jiffy VTIME counts from
;   out: CF set when the read is done; CF clear when it waits
tty_read_enough:
        push ax
        push dx
        push di
        mov di, ax                      ; DI = VTIME (low byte) and VMIN (high)
        mov al, ah
        xor ah, ah                      ; AX = VMIN, or the count when that is less
        cmp ax, dx
        jbe .min
        mov ax, dx
.min:   test ax, ax
        jnz .need
        jcxz .zero
        jmp .done                       ; VMIN 0: what has come
.zero:  test di, 0x00FF
        jz .done                        ; VMIN 0, VTIME 0: nothing has come
        jmp .timed
.need:  cmp cx, ax
        jae .done
        jcxz .wait                      ; VMIN n: the first byte is waited for without a limit
        test di, 0x00FF
        jz .wait
.timed: call pit_jiffies
        sub ax, bx
        mov dx, ax                      ; DX = the jiffies since VTIME started
        mov ax, di
        mov ah, HZ / 10
        mul ah                          ; AX = VTIME in jiffies
        cmp dx, ax
        jae .done
.wait:  clc
        jmp .out
.done:  stc
.out:   pop di
        pop dx
        pop ax
        ret

; tty_readable: would a read of the terminal not wait (poll: kernel/syscall/sys_poll.inc)? Yes when the rest of a
; line waits, or a signal character is pending; else in the canonical mode when a line's end (Enter, NL, VEOF) is
; among the keys typed, or the queue is full; in the non-canonical mode when VMIN keys wait (one when VMIN is 0 or
; VTIME is set). (COM1's bytes that tty1's reader has not taken are not counted.)
;   in:  SI = the terminal device
;   out: CF set when a read would not wait; CF clear when it would
tty_readable:
        push ax
        push bx
        push cx
        cmp word [si + tty_t.pending_len], 0
        jne .yes
        cmp byte [si + tty_t.intr], 0
        jne .yes
        xor cx, cx                      ; CX = the keys waiting
        mov bl, [si + tty_t.head]
.next:  cmp bl, [si + tty_t.tail]
        je .counted
        inc cx
        xor bh, bh
        shl bx, 1
        mov al, [si + bx + tty_t.queue]
        shr bx, 1
        test byte [si + tty_t.lflag], ICANON
        jz .skip
        test al, al
        jz .skip                        ; (a key without a character)
        cmp al, KEY_ENTER
        je .yes
        cmp al, ASCII_LF
        je .yes
        cmp al, [si + tty_t.cc + VEOF]
        je .yes
.skip:  inc bx
        and bl, TTY_QUEUE_SIZE - 1
        jmp .next
.counted:
        cmp cx, TTY_QUEUE_SIZE - 1
        je .yes                         ; full
        test byte [si + tty_t.lflag], ICANON
        jnz .no
        mov al, [si + tty_t.cc + VMIN]
        cmp byte [si + tty_t.cc + VTIME], 0
        jne .one
        test al, al
        jnz .min
.one:   mov al, 1
.min:   xor ah, ah
        cmp cx, ax
        jae .yes
.no:    clc
        jmp .out
.yes:   stc
.out:   pop cx
        pop bx
        pop ax
        ret

; tty_intr_take: take a pending signal character at the terminal selected (console_intr_take shows "^C") and throw
; away the part of a line not yet read, as UNIX flushes the terminal's input queue.
;   in:  nothing
;   out: CF set when one was pending (and is now taken); CF clear when there was none
tty_intr_take:
        call console_intr_take
        jnc .done
        push si
        mov si, [tty_this]
        mov word [si + tty_t.pending_len], 0
        pop si
        stc
.done:  ret

; tty_intr_take_own: take the pending signal character at the running process's controlling terminal (a process
; acting on SIGINT, SIGQUIT or SIGTSTP).
;   in:  nothing
;   out: nothing
tty_intr_take_own:
        push ax
        push bx
        push si
        mov bx, [proc_current]
        mov al, [bx + proc_t.tty]
        cmp al, TTY_DEAD
        jae .done                       ; none
        call tty_record
        mov bx, si
        call tty_select
        call tty_intr_take
        call tty_select
.done:  pop si
        pop bx
        pop ax
        ret

; tty_intr_here: is a signal character pending for the running process at the terminal selected: typed there, and
; the process in that terminal's foreground group? (A background job goes on writing and sleeping through a Ctrl+C
; meant for another, and a Ctrl+C at one terminal does not stop what runs at another.)
;   in:  nothing
;   out: CF set when it is; else CF clear
tty_intr_here:
        push ax
        push bx
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pgid]
        mov bx, [tty_this]
        cmp ax, [bx + tty_t.fg_pgrp]
        pop bx
        pop ax
        jne .no
        jmp console_intr_pending
.no:    clc
        ret

; tty_input: the console's notify hook for each key or byte that reaches a terminal (from COM1's interrupt, or the
; kernel's step for the keyboard's keys, or a master's write): wake the terminals' readers and pollers.
;   in:  AL = the character; SI = the terminal device; interrupts off
;   out: nothing; every register kept, the flags too
tty_input:
        pushf
        push ax
        mov ax, CHAN_TTY
        call proc_wakeup
        mov ax, CHAN_POLL               ; (a program that polls its terminal: kernel/syscall/sys_poll.inc)
        call proc_wakeup
        pop ax
        popf
        ret

; tty_wait: the console's wait hook for a reader with no key to read: sleep until one comes, unless the process has a
; signal to act on (it then gives the read up). Others select other terminals while it sleeps: on waking it selects
; its own again.
;   in:  nothing (interrupts off)
;   out: CF set when the reader must give up (a signal is pending); else CF clear, once something has woken it
tty_wait:
        call proc_signalled
        jc .done
        push ax
        push bx
        mov bx, [tty_this]
        mov ax, CHAN_TTY
        call proc_sleep
        call tty_select
        pop bx
        pop ax
        clc
.done:  ret

; tty_ioctl: a terminal's part of ioctl (kernel/syscall/sys_ioctl.inc sends requests 5401h-5430h here): TCGETS (get)
; and TCSETS, TCSETSW, TCSETSF (set) its modes, a termios_t at the argument (the file's header); TIOCGPGRP (get) and
; TIOCSPGRP (set) its foreground process group, an int at the argument; TIOCSCTTY, TIOCGWINSZ and TIOCSWINSZ
; (kernel/fs/pty.inc). The group set must have a process in it, and the terminal must be the caller's controlling
; terminal; when a signal character is still pending at the terminal (typed just before the group was given it), the
; new group is sent its signal. The termios is built in tty_chunk, write's buffer, free between calls. A master's
; requests go to kernel/fs/pty.inc, /dev/ttyS0's to kernel/fs/ttys.inc.
;   in:  BX = the descriptor, CX = the request, DX = the argument (an offset in the caller's segment)
;   out: CF clear and AX = 0; or CF set and AX = EBADF, ENOTTY (not a terminal, not the caller's for TIOCSPGRP, or
;        another request), EIO (hung up), EPERM (no such group; TIOCSCTTY refused) or EINTR (SIGTTOU sent)
tty_ioctl:
        call vfs_file
        jc .done
        mov al, [bx + file_t.kind]
        cmp al, NODE_PTMX
        jne .not_master
        jmp pty_ioctl                   ; a pseudo-terminal's master (kernel/fs/pty.inc)
.not_master:
        cmp al, NODE_TTYS
        jne .not_serial
        jmp ttys_ioctl                  ; /dev/ttyS0 (kernel/fs/ttys.inc)
.not_serial:
%ifndef PERDIA_TEXT_CONSOLE
        cmp al, NODE_FB
        jne .not_fb
        jmp fb_ioctl                    ; FIONREAD on /dev/fb0 (kernel/fs/fb.inc)
.not_fb:
%endif
        cmp al, NODE_TTY
        jne .notty
        call tty_of_file                ; SI = the terminal device
        jc .done
        mov bx, si                      ; BX = the terminal device
        cmp cx, TCGETS
        je .getattr
        cmp cx, TCSETSF
        jbe .setattr
        cmp cx, TIOCSCTTY
        jne .not_ctty
        jmp pty_set_ctty
.not_ctty:
        cmp cx, TIOCGWINSZ
        jne .not_size
        jmp pty_get_size
.not_size:
        cmp cx, TIOCSWINSZ
        jne .not_set_size
        jmp pty_set_size
.not_set_size:
        cmp cx, TIOCGPGRP
        je .get
        cmp cx, TIOCSPGRP
        jne .notty
        mov di, [proc_current]          ; its controlling terminal only
        mov al, [di + proc_t.tty]
        cmp al, TTY_DEAD
        jae .notty
        call tty_record
        cmp si, bx
        jne .notty
        mov al, SIGTTOU
        call tty_background
        jc .done
        mov si, dx
        mov di, tty_pgrp
        mov cx, TTY_PGRP_SIZE
        call copy_from_user
        jc .done                        ; a bad pointer: the foreground stays (the call gives -EFAULT)
        mov ax, [tty_pgrp]
        cmp word [tty_pgrp + 2], 0
        jne .perm
        test ax, ax
        jle .perm
        mov si, proc_table              ; a process must be in that group
.find:  cmp byte [si + proc_t.state], PROC_RUNNABLE
        jb .next
        cmp byte [si + proc_t.state], PROC_ZOMBIE
        je .next
        cmp [si + proc_t.pgid], ax
        je .set
.next:  add si, proc_t_size
        cmp si, proc_table_end
        jb .find
.perm:  mov ax, EPERM
        stc
        ret
.set:   mov [bx + tty_t.fg_pgrp], ax
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        cli
        call serial_receive             ; (a Ctrl+C COM1 holds)
        mov si, bx
        mov al, [si + tty_t.intr]       ; a character typed just before the group took the terminal is meant for it
        call tty_signal_key
        sti
        jmp .ok
.get:   mov ax, [bx + tty_t.fg_pgrp]
        mov [tty_pgrp], ax
        mov word [tty_pgrp + 2], 0
        mov si, tty_pgrp
        mov di, dx
        mov cx, TTY_PGRP_SIZE
        call copy_to_user
.ok:    xor ax, ax
        clc
.done:  ret
.notty: mov ax, ENOTTY
        stc
        ret
.getattr:
        mov di, tty_chunk
        mov cx, termios_t_size
        xor al, al
        rep stosb
        mov ax, [bx + tty_t.iflag]
        mov [tty_chunk + termios_t.iflag], ax
        mov al, [bx + tty_t.oflag]
        mov [tty_chunk + termios_t.oflag], al
        mov word [tty_chunk + termios_t.cflag], B38400 | CS8 | CREAD
        mov ax, [bx + tty_t.lflag]
        mov [tty_chunk + termios_t.lflag], ax
        lea si, [bx + tty_t.cc]
        mov di, tty_chunk + termios_t.cc
        mov cx, TTY_CC_KEPT
        rep movsb
        mov si, tty_chunk
        mov di, dx
        mov cx, termios_t_size
        call copy_to_user
        jmp .ok
.setattr:
        mov si, bx
        mov al, SIGTTOU
        call tty_background
        jc .done
        push cx
        mov si, dx
        mov di, tty_chunk
        mov cx, termios_t_size
        call copy_from_user
        pop cx
        cmp word [syscall_faulted], 0
        jne .ok                         ; (the call gives -EFAULT)
        cmp cx, TCSETSF
        jne .modes
        cli                             ; TCSETSF: the input not yet read is thrown away
        mov al, [bx + tty_t.tail]
        mov [bx + tty_t.head], al
        mov word [bx + tty_t.pending_len], 0
        sti
.modes: mov ax, [tty_chunk + termios_t.iflag]
        mov [bx + tty_t.iflag], ax
        mov al, [tty_chunk + termios_t.oflag]
        mov [bx + tty_t.oflag], al
        mov ax, [tty_chunk + termios_t.lflag]
        mov [bx + tty_t.lflag], ax
        lea di, [bx + tty_t.cc]
        mov si, tty_chunk + termios_t.cc
        mov cx, TTY_CC_KEPT
        rep movsb
        jmp .ok
