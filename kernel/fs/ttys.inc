; kernel/fs/ttys.inc: /dev/ttyS0, the first serial port (COM1) as raw bytes, for a program that speaks a protocol.
;
; Job: give one program at a time COM1 itself, as Linux's /dev/ttyS0 does with its terminal in raw mode. COM1 is
; normally tty1's line (kernel/console.inc): what tty1 prints goes out on it, and what arrives is typed into tty1,
; with line editing, echo, Ctrl+C as the INTR character, and LF sent as CR LF. A program that moves a file over the
; serial link (/bin/rx and /bin/tx, docs/LINK.md) needs none of that: every byte, 00h to FFh, must pass unchanged in
; both directions. So, while /dev/ttyS0 is open:
;   - the console steps aside (console_serial_pause): tty1's output is still drawn on the screen but no longer sent
;     on COM1, and the console no longer reads COM1 or looks for Ctrl+C in it;
;   - read gives the bytes that have arrived (the serial driver's ring, kernel/drivers/serial.inc), as many as are
;     there up to the count asked, waiting as a raw terminal's VMIN and VTIME say (kernel/syscall/sys_tty.inc); by
;     default VMIN 0 and VTIME 10: for one byte, at most a second (a read that waited that long for nothing returns
;     0): a protocol's receiver needs a timeout to notice a lost block. The read is interrupted by a signal (-EINTR),
;     so Ctrl+C on the keyboard still ends the program;
;   - write sends the bytes as they are (no CR is added), waiting for the chip to take each one;
;   - TCGETS and TCSETS (TCSETSW, TCSETSF) read and set its termios: VMIN, VTIME and the speed (cflag's CBAUD:
;     B1200 to B115200; another gives EINVAL). Decided 2026-12-10 (TD-150): the rest of the termios is fixed raw (no
;     echo, no signals, 8N1, no flow control) and given back so; SERIAL_BAUD, VMIN 0 and VTIME 10 come back when the
;     device is closed.
; When it is closed (or its process ends), the bytes not read are thrown away and COM1 is tty1's line again.
;
; THE BUFFER through which bytes pass between the program and the port (TTYS_CHUNK, 1 KB) is in the kernel's tables
; (section .ktab, KTAB_SEG: kernel/pm/gdt.inc), not in the kernel's 64 KB; the routines reach it through ES.
;
; ONE OWNER. Another process's open gives -EBUSY while the device is open (ttys_owner: the pid that opened it); the
; opener may open it more than once. COM1 belongs to the OPEN FILES made so (ttys_opens counts them), not to the
; process: a descriptor passed on by fork or dup keeps it, and it is given back when the last descriptor naming any
; of them is closed (the close hook, kernel/fs/files.inc), whichever process closes it.

TTYS_VTIME          equ 10              ; VTIME until it is set: a read waits a second for a first byte
TTYS_CFLAG          equ CS8 | CREAD | CLOCAL    ; the termios cflag besides the speed
TTYS_CHUNK          equ 1024            ; bytes moved between the program and the port per step: a whole block
TTYS_RDEV           equ 0x0440          ; Linux's number for ttyS0: major 4, minor 64

        section .bss
        alignb 2
ttys_owner          resw 1              ; the pid of the process that opened the device, while ttys_opens is not 0
ttys_opens          resw 1              ; the open files of it (kernel/fs/files.inc)
ttys_waiting        resb 1              ; 1 while a reader sleeps for a byte: the next byte wakes it
        alignb 2
ttys_vtime          resb 1              ; its VTIME and VMIN, in c_cc's order (ttys_ioctl; TTYS_VTIME at its first open)
ttys_vmin           resb 1
ttys_speed          resw 1              ; its cflag's speed (CBAUD's bits)

        section .rodata
; The speeds TCSETS takes: Linux's B number, then the 8250's divisor (kernel/drivers/serial.inc).
ttys_speeds         dw B1200, 96, B2400, 48, B4800, 24, B9600, 12, B19200, 6, B38400, 3, B57600, 2, B115200, 1
ttys_speeds_end:

        section .ktab
ttys_buffer         resb TTYS_CHUNK     ; the bytes on their way (KTAB_SEG)

        section .text

; ttys_open: the running process opens /dev/ttyS0: the first open takes COM1 from the console.
;   in:  nothing
;   out: CF clear; or CF set and AX = EBUSY when another process has it
ttys_open:
        push bx
        mov bx, [proc_current]
        mov bx, [bx + proc_t.pid]
        cmp word [ttys_opens], 0
        je .take
        cmp bx, [ttys_owner]
        jne .busy
        inc word [ttys_opens]
        jmp .ok
.take:  mov [ttys_owner], bx
        mov word [ttys_opens], 1
        mov word [ttys_vtime], TTYS_VTIME       ; VMIN 0, VTIME 10
        mov word [ttys_speed], B115200
        call console_serial_pause
        mov bx, ttys_filter
        call serial_set_filter
        call serial_flush               ; what tty1 was typed but did not read is not the program's
.ok:    pop bx
        clc
        ret
.busy:  pop bx
        mov ax, EBUSY
        stc
        ret

; ttys_release: an open file of /dev/ttyS0 is closed for the last time (the close hook): the last of them gives COM1
; back to the console.
;   in:  nothing
;   out: nothing
ttys_release:
        push bx
        cmp word [ttys_opens], 0
        je .done
        dec word [ttys_opens]
        jnz .done
        mov word [ttys_owner], 0
        push ax
        mov ax, SERIAL_DIVISOR
        call serial_set_divisor         ; tty1's speed again
        pop ax
        call serial_flush               ; the program's unread bytes are not tty1's keys
        call console_serial_resume
.done:  pop bx
        ret

; ttys_filter: the serial driver's filter while the device is open (serial_set_filter): every byte is kept, and a
; reader waiting for one is woken.
;   in:  AL = the byte; interrupts off
;   out: CF clear (keep it)
ttys_filter:
        cmp byte [ttys_waiting], 0
        je .done
        mov byte [ttys_waiting], 0
        push ax
        mov ax, CHAN_TTY
        call proc_wakeup
        pop ax
.done:  clc
        ret

; ttys_read: read(fd, buffer, count) on /dev/ttyS0: the bytes that have arrived, up to count (and TTYS_CHUNK),
; waiting as VMIN and VTIME say (the file's header). The sleeper is woken by a byte (ttys_filter) or by the tick, which
; wakes CHAN_TTY's sleepers every jiffy (kernel/proc/sched.inc), so the time is checked often. ES is KTAB_SEG only
; to store a byte and to copy the bytes out: the sleep (sched_switch) keeps no segment register, so a process must
; sleep with ES = the kernel's data, which the process it switches to finds, and finds it again when it wakes.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 when the time ran out); or CF set and AX = EINTR (a signal)
ttys_read:
        xor ax, ax
        test dx, dx
        jz .done
        mov di, cx                      ; DI = the caller's buffer
        cmp dx, TTYS_CHUNK
        jbe .sized
        mov dx, TTYS_CHUNK
.sized: mov si, ttys_buffer
        xor cx, cx                      ; CX = the bytes gathered
        call .now                       ; BX = where VTIME counts from
.look:  cli
        call serial_poll                ; AL = a byte
        jc .none
        push es
        push KTAB_SEG
        pop es
        mov [es:si], al
        pop es
        inc si
        inc cx
        call .now                       ; VTIME counts from the last byte
        cmp cx, dx
        jb .look
        jmp .copy
.none:  mov ax, [ttys_vtime]             ; AL = VTIME, AH = VMIN
        call tty_read_enough            ; (kernel/syscall/sys_tty.inc)
        jc .copy
        call proc_signalled
        jc .intr
        mov byte [ttys_waiting], 1
        mov ax, CHAN_TTY
        call proc_sleep
        sti
        jmp .look
.copy:  sti
        push es
        push KTAB_SEG
        pop es
        mov si, ttys_buffer
        call copy_to_user_es
        pop es
        mov ax, cx
.done:  clc
        ret
.intr:  sti
        mov ax, EINTR
        stc
        ret
.now:   push dx                         ; BX = the jiffy count's low word
        call pit_jiffies
        mov bx, ax
        pop dx
        ret

; ttys_ioctl: TCGETS, TCSETS, TCSETSW and TCSETSF on /dev/ttyS0 (the file's header); other requests give ENOTTY.
;   in:  BX = the open file, CX = the request, DX = the argument (a termios_t in the caller's segment)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (a speed it does not have) or ENOTTY
ttys_ioctl:
        cmp cx, TCGETS
        je .get
        cmp cx, TCSETSF
        ja .notty
        mov si, dx
        mov di, tty_chunk
        mov cx, termios_t_size
        call copy_from_user
        jc .notty                       ; a bad pointer: nothing set (the call gives -EFAULT)
        mov ax, [tty_chunk + termios_t.cflag]
        and ax, CBAUD
        mov si, ttys_speeds
.speed: cmp [si], ax
        je .found
        add si, 4
        cmp si, ttys_speeds_end
        jb .speed
        mov ax, EINVAL
        stc
        ret
.found: mov [ttys_speed], ax
        mov ax, [si + 2]
        call serial_set_divisor
        mov ax, [tty_chunk + termios_t.cc + VTIME]  ; (VMIN follows)
        mov [ttys_vtime], ax
        jmp .ok
.get:   mov di, tty_chunk
        mov cx, termios_t_size
        xor al, al
        rep stosb
        mov ax, [ttys_speed]
        or ax, TTYS_CFLAG
        mov [tty_chunk + termios_t.cflag], ax
        mov ax, [ttys_vtime]
        mov [tty_chunk + termios_t.cc + VTIME], ax
        mov si, tty_chunk
        mov di, dx
        mov cx, termios_t_size
        call copy_to_user
.ok:    xor ax, ax
        clc
        ret
.notty: mov ax, ENOTTY
        stc
        ret

; ttys_write: write(fd, buffer, count) on /dev/ttyS0: every byte sent as it is.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = count (or the bytes sent before a bad pointer); or CF set and AX = EFAULT
ttys_write:
        push es
        push KTAB_SEG
        pop es
        mov si, cx                      ; SI walks the caller's buffer
        mov bp, dx                      ; BP = bytes left
.chunk: test bp, bp
        jz .done
        mov cx, bp
        cmp cx, TTYS_CHUNK
        jbe .copy
        mov cx, TTYS_CHUNK
.copy:  mov di, ttys_buffer
        call copy_from_user             ; into ES:DI, the kernel's tables
        jc .fault                       ; a bad pointer: nothing more is sent
        add si, cx
        sub bp, cx
        push si
        mov si, ttys_buffer
.byte:  mov al, [es:si]
        inc si
        call serial_putc
        loop .byte
        pop si
        jmp .chunk
.done:  pop es
        mov ax, dx
        clc
        ret
.fault: pop es
        mov ax, dx
        sub ax, bp                      ; the bytes sent before it, or EFAULT
        jmp user_fault_after
