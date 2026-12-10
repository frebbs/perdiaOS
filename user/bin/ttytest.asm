; user/bin/ttytest.asm: /bin/ttytest: a terminal's modes, through a pseudo-terminal; /dev/ttyS0's.
;
; Job: test the terminals' termios, poll and hangup (kernel/syscall/sys_tty.inc, kernel/fs/pty.inc,
; kernel/syscall/tty_session.inc), as the tty.* tests of the short check read it. It opens /dev/ptmx and the terminal
; it gives, types at that terminal through the master and reads what it gets. Each check prints a line that says what
; it saw; a check that fails prints "ttytest: FAILED: <check>" and the program exits 1; at the end "ttytest: ok".
;   ttytest          modes: a new terminal's (ISIG, ICANON, ECHO, ICRNL; VINTR, VERASE, VKILL, VEOF, VSUSP, VMIN);
;                    poll: in the canonical mode the terminal is readable only once a line's end is typed;
;                    echo: ECHO off with ICANON on reads the line and echoes nothing;
;                    vmin: VMIN 0 VTIME 0 reads nothing at once; VMIN 0 VTIME 3 waits about 0.3 s; VMIN 2 reads 2;
;                    icrnl: Enter (CR) reads as NL with ICRNL, as CR without; isig: with ISIG off Ctrl+C is a byte;
;                    flush: TCSETSF throws away what was typed;
;                    winch: a child that leads a session and has the terminal gets SIGWINCH when the size changes;
;                    hangup: once the master is closed, read gives 0 and write -EIO; the unit is free again for a new
;                      master, and the old descriptor stays hung up.
;   ttytest serial   /dev/ttyS0: its termios (B115200, VMIN 0, VTIME 10), VTIME 0 (a read that does not wait), a
;                    speed set (B9600) and one refused (B300: EINVAL); then "ttytest: serial ok" on COM1 again.

TTYTEST_PAUSE_NS    equ 100000000       ; a tenth of a second
TTYTEST_VTIME       equ 3               ; tenths of a second
TTYTEST_VTIME_MIN   equ 25              ; jiffies a VTIME 3 read must have waited at least
TTYTEST_WINCH_EXIT  equ 7

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, poll, fork, _exit, wait4, signal, setsid, nanosleep, puts, \
                    put_newline, put_udec32, str_match_word

        section .rodata
path_ptmx           db "/dev/ptmx", 0
path_serial         db "/dev/ttyS0", 0
arg_serial          db "serial", 0
text_modes          db "ttytest: modes ISIG ICANON ECHO ICRNL, VINTR 3 VERASE 8 VKILL 21 VEOF 4 VSUSP 26 VMIN 1", 13, 10, 0
text_poll           db "ttytest: poll: readable only at a line's end", 13, 10, 0
text_echo           db "ttytest: ECHO off: the line read, nothing echoed", 13, 10, 0
text_vmin           db "ttytest: VMIN 0 VTIME 0 read nothing; VMIN 0 VTIME 3 waited; VMIN 2 read 2", 13, 10, 0
text_icrnl          db "ttytest: Enter read as NL with ICRNL, as CR without; Ctrl+C a byte without ISIG", 13, 10, 0
text_flush          db "ttytest: TCSETSF threw the typed keys away", 13, 10, 0
text_winch          db "ttytest: SIGWINCH after the size changed", 13, 10, 0
text_hangup         db "ttytest: hung up: read 0, write -5; the unit free again, the old descriptor hung up", 13, 10, 0
text_serial_modes   db "ttytest: /dev/ttyS0: B115200 VMIN 0 VTIME 10", 13, 10, 0
text_serial_ok      db "ttytest: serial ok", 13, 10, 0
text_ok             db "ttytest: ok", 13, 10, 0
text_failed         db "ttytest: FAILED: ", 0
check_open          db "open", 0
check_modes         db "modes", 0
check_poll          db "poll", 0
check_echo          db "echo", 0
check_vmin          db "vmin", 0
check_icrnl         db "icrnl", 0
check_flush         db "flush", 0
check_winch         db "winch", 0
check_hangup        db "hangup", 0
check_serial        db "serial", 0
typed_ab            db "ab"
typed_nl            db 10
typed_cd            db "cd", 10
typed_xy            db "xy"
typed_cr            db 13
typed_intr          db 3

        section .data
pause_time          dd 0, TTYTEST_PAUSE_NS
slave_path          db "/dev/tty0", 0   ; its digit: the unit TIOCGPTN gives
new_size            dw 20, 50, 0, 0     ; winsize_t: rows, columns

        section .bss
master              resw 1
slave               resw 1
unit                resw 2
modes               resb termios_t_size
buffer              resb 16
count               resw 2
pfd                 resb pollfd_t_size
wait_status         resw 2
start               resw 1

        section .text

; main: the checks (the file's header), or /dev/ttyS0's with the argument "serial".
;   in:  CX = argc, SI = argv
;   out: AX = the exit status
main:
        cmp cx, 2
        jb .pty
        mov si, [si + 2]
        mov di, arg_serial
        call str_match_word
        jnc serial
.pty:   call open_pair
        call check_modes_run
        call check_poll_run
        call check_echo_run
        call check_vmin_run
        call check_icrnl_run
        call check_flush_run
        call check_winch_run
        call check_hangup_run
        mov si, text_ok
        call puts
        xor ax, ax
        ret

; failed: say which check failed, and exit 1. Does not return.
;   in:  SI = the check's name
failed: push si
        mov si, text_failed
        call puts
        pop si
        call puts
        call put_newline
        mov bx, 1
        call _exit

; open_pair: open /dev/ptmx (master) and the terminal it gives (slave).
;   in:  nothing
;   out: nothing
open_pair:
        mov bx, path_ptmx
        mov cx, O_RDWR
        call open
        mov si, check_open
        jc failed
        mov [master], ax
        mov bx, ax
        mov cx, TIOCGPTN
        mov dx, unit
        call ioctl
        mov al, [unit]
        add al, '0'
        mov [slave_path + 8], al
        mov bx, slave_path
        mov cx, O_RDWR
        call open
        jc failed
        mov [slave], ax
        ret

; get_modes: the slave's termios into "modes".
;   in:  nothing
;   out: CF set on failure
get_modes:
        mov bx, [slave]
        mov cx, TCGETS
        mov dx, modes
        jmp ioctl

; set_modes: the slave's termios from "modes".
;   in:  AX = the action (TCSANOW, TCSADRAIN, TCSAFLUSH)
;   out: AX = 0, or -errno with CF set
set_modes:
        mov bx, [slave]
        mov cx, TCSETS
        add cx, ax
        mov dx, modes
        jmp ioctl

; type_keys: the master writes bytes (keys typed at the terminal).
;   in:  CX = the bytes, DX = how many
;   out: nothing
type_keys:
        mov bx, [master]
        jmp write

; read_slave: read the slave into buffer.
;   in:  DX = the most bytes
;   out: AX = what read gave
read_slave:
        mov bx, [slave]
        mov cx, buffer
        jmp read

; drain: read and drop what the master has (the echo).
;   in:  nothing
;   out: nothing
drain:  mov bx, [master]
        mov cx, FIONREAD
        mov dx, count
        call ioctl
        mov dx, [count]
        test dx, dx
        jz .done
        mov bx, [master]
        mov cx, buffer
        cmp dx, 16
        jbe .read
        mov dx, 16
.read:  call read
        jmp drain
.done:  ret

; slave_ready: poll the slave with no time.
;   out: AX = 1 when a read would not wait, 0 when it would
;   in:  nothing
slave_ready:
        mov ax, [slave]
        mov [pfd + pollfd_t.fd], ax
        mov word [pfd + pollfd_t.fd + 2], 0
        mov word [pfd + pollfd_t.events], POLLIN
        mov bx, pfd
        mov cx, 1
        xor dx, dx
        jmp poll

; check_modes_run: a new terminal's modes, as Linux's.
;   in:  nothing
;   out: nothing
check_modes_run:
        call get_modes
        mov si, check_modes
        jc failed
        mov ax, [modes + termios_t.lflag]
        and ax, ISIG | ICANON | ECHO
        cmp ax, ISIG | ICANON | ECHO
        jne failed
        test word [modes + termios_t.iflag], ICRNL
        jz failed
        cmp word [modes + termios_t.cc + VINTR], 0x1C03         ; VINTR 3, VQUIT 1Ch
        jne failed
        cmp word [modes + termios_t.cc + VERASE], 0x1508        ; VERASE 8, VKILL 15h
        jne failed
        cmp byte [modes + termios_t.cc + VEOF], 4
        jne failed
        cmp byte [modes + termios_t.cc + VSUSP], 0x1A
        jne failed
        cmp byte [modes + termios_t.cc + VMIN], 1
        jne failed
        mov si, text_modes
        jmp puts

; check_poll_run: canonical: "ab" typed is not readable; the newline makes it so; the read gets "ab\n".
;   in:  nothing
;   out: nothing
check_poll_run:
        mov cx, typed_ab
        mov dx, 2
        call type_keys
        call slave_ready
        mov si, check_poll
        test ax, ax
        jnz failed
        mov cx, typed_nl
        mov dx, 1
        call type_keys
        call slave_ready
        cmp ax, 1
        jne failed
        mov dx, 16
        call read_slave
        cmp ax, 3
        jne failed
        call drain
        mov si, text_poll
        jmp puts

; check_echo_run: ECHO off, ICANON on: the line comes, the master gets no echo.
;   in:  nothing
;   out: nothing
check_echo_run:
        call get_modes
        and word [modes + termios_t.lflag], ~ECHO & 0xFFFF
        xor ax, ax
        call set_modes
        mov cx, typed_cd
        mov dx, 3
        call type_keys
        mov dx, 16
        call read_slave
        mov si, check_echo
        cmp ax, 3
        jne failed
        mov bx, [master]
        mov cx, FIONREAD
        mov dx, count
        call ioctl
        cmp word [count], 0
        jne failed
        mov si, text_echo
        jmp puts

; check_vmin_run: VMIN 0 VTIME 0 gives 0 at once; VMIN 0 VTIME 3 gives 0 after about 0.3 s; VMIN 2 gives "xy".
;   in:  nothing
;   out: nothing
check_vmin_run:
        call get_modes
        and word [modes + termios_t.lflag], ~(ICANON | ECHO) & 0xFFFF
        mov word [modes + termios_t.cc + VTIME], 0     ; VTIME 0, VMIN 0
        xor ax, ax
        call set_modes
        mov dx, 16
        call read_slave
        mov si, check_vmin
        test ax, ax
        jnz failed
        mov byte [modes + termios_t.cc + VTIME], TTYTEST_VTIME
        xor ax, ax
        call set_modes
        call jiffies
        mov [start], ax
        mov dx, 16
        call read_slave
        mov si, check_vmin
        test ax, ax
        jnz failed
        call jiffies
        sub ax, [start]
        cmp ax, TTYTEST_VTIME_MIN
        jb failed
        mov word [modes + termios_t.cc + VTIME], 2 << 8 ; VTIME 0, VMIN 2
        xor ax, ax
        call set_modes
        mov cx, typed_xy
        mov dx, 2
        call type_keys
        mov dx, 16
        call read_slave
        mov si, check_vmin
        cmp ax, 2
        jne failed
        mov si, text_vmin
        jmp puts

; check_icrnl_run: (non-canonical, VMIN 1) CR typed reads as NL with ICRNL, as CR without; with ISIG off, Ctrl+C is
; read as 03h.
;   in:  nothing
;   out: nothing
check_icrnl_run:
        mov word [modes + termios_t.cc + VTIME], 1 << 8 ; VMIN 1
        or word [modes + termios_t.iflag], ICRNL
        xor ax, ax
        call set_modes
        mov al, 10
        call key_reads
        and word [modes + termios_t.iflag], ~ICRNL & 0xFFFF
        and word [modes + termios_t.lflag], ~ISIG & 0xFFFF
        xor ax, ax
        call set_modes
        mov al, 13
        call key_reads
        mov cx, typed_intr
        mov dx, 1
        call type_keys
        mov dx, 1
        call read_slave
        mov si, check_icrnl
        cmp byte [buffer], 3
        jne failed
        mov si, text_icrnl
        jmp puts

; key_reads: type Enter (CR); the read must give the byte AL.
;   in:  nothing
;   out: nothing
key_reads:
        push ax
        mov cx, typed_cr
        mov dx, 1
        call type_keys
        mov dx, 1
        call read_slave
        pop ax
        mov si, check_icrnl
        cmp [buffer], al
        jne failed
        ret

; check_flush_run: keys typed, then TCSETSF: nothing is left to read.
;   in:  nothing
;   out: nothing
check_flush_run:
        mov cx, typed_xy
        mov dx, 2
        call type_keys
        mov ax, TCSAFLUSH
        call set_modes
        call slave_ready
        mov si, check_flush
        test ax, ax
        jnz failed
        mov si, text_flush
        jmp puts

; check_winch_run: a child leads a session, takes the terminal (TIOCSCTTY), and waits; the master sets a new size:
; the child's SIGWINCH handler ends it with TTYTEST_WINCH_EXIT.
;   in:  nothing
;   out: nothing
check_winch_run:
        call fork
        test ax, ax
        jnz .parent
        call setsid
        mov bx, [slave]
        mov cx, TIOCSCTTY
        xor dx, dx
        call ioctl
        mov bx, SIGWINCH
        mov cx, winch_handler
        call signal
        mov cx, 30
.wait:  call pause_once
        loop .wait
        mov bx, 1
        call _exit
.parent:
        call pause_once
        mov bx, [master]
        mov cx, TIOCSWINSZ
        mov dx, new_size
        call ioctl
        mov bx, -1
        mov cx, wait_status
        xor dx, dx
        xor si, si
        call wait4
        mov si, check_winch
        cmp word [wait_status], TTYTEST_WINCH_EXIT << 8
        jne failed
        mov si, text_winch
        jmp puts

; winch_handler: SIGWINCH's handler in check_winch_run's child: end it with TTYTEST_WINCH_EXIT. Does not return.
;   in:  AX = the signal
winch_handler:
        mov bx, TTYTEST_WINCH_EXIT
        call _exit

; check_hangup_run: the master closed: read 0, write -EIO; after the kernel's step a new master gets the same unit,
; and what it types does not reach the old descriptor.
;   in:  nothing
;   out: nothing
check_hangup_run:
        mov bx, [master]
        call close
        mov dx, 1
        call read_slave
        mov si, check_hangup
        test ax, ax
        jnz failed
        mov bx, [slave]
        mov cx, buffer
        mov dx, 1
        call write
        cmp ax, -EIO
        jne failed
        call pause_once                 ; (the kernel's step frees the unit)
        push word [unit]
        mov bx, path_ptmx
        mov cx, O_RDWR
        call open
        jc failed
        mov [master], ax
        mov bx, ax
        mov cx, TIOCGPTN
        mov dx, unit
        call ioctl
        pop ax
        cmp ax, [unit]
        jne failed
        mov cx, typed_cd
        mov dx, 3
        call type_keys
        mov dx, 16
        call read_slave
        test ax, ax
        jnz failed
        mov si, text_hangup
        jmp puts

; serial: /dev/ttyS0's termios (the file's header).
;   in:  nothing
;   out: nothing
serial: mov bx, path_serial
        mov cx, O_RDWR
        call open
        mov si, check_serial
        jc failed
        mov [slave], ax
        call get_modes
        mov ax, [modes + termios_t.cflag]
        and ax, CBAUD
        cmp ax, B115200
        jne .bad
        cmp word [modes + termios_t.cc + VTIME], 10     ; VTIME 10, VMIN 0
        jne .bad
        mov word [modes + termios_t.cc + VTIME], 0
        xor ax, ax
        call set_modes
        mov dx, 1
        call read_slave                 ; at once: nothing
        test ax, ax
        jnz .bad
        and word [modes + termios_t.cflag], ~CBAUD & 0xFFFF
        or word [modes + termios_t.cflag], B9600
        xor ax, ax
        call set_modes
        jc .bad
        call get_modes
        mov ax, [modes + termios_t.cflag]
        and ax, CBAUD
        cmp ax, B9600
        jne .bad
        and word [modes + termios_t.cflag], ~CBAUD & 0xFFFF
        or word [modes + termios_t.cflag], 0o000007     ; B300: not one perdiaOS has
        xor ax, ax
        call set_modes
        cmp ax, -EINVAL
        jne .bad
        mov bx, [slave]
        call close
        mov si, text_serial_modes
        call puts
        mov si, text_serial_ok
        call puts
        xor ax, ax
        ret
.bad:   mov bx, [slave]
        call close
        mov si, check_serial
        jmp failed

; jiffies: the kernel's clock ticks (times), its low word.
;   out: AX
;   in:  nothing
jiffies:
        push dx
        xor bx, bx
        mov ax, SYS_times
        int SYSCALL_VECTOR
        pop dx
        ret

; pause_once: sleep a tenth of a second.
;   in:  nothing
;   out: nothing
pause_once:
        push ax
        push bx
        push cx
        mov bx, pause_time
        xor cx, cx
        call nanosleep
        pop cx
        pop bx
        pop ax
        ret

%include "user/libc/libc_shared.inc"
