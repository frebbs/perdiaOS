; user/bin/polltest.asm: /bin/polltest, a test program: the system call poll.
;
; Job: let the short check see poll (kernel/syscall/sys_poll.inc) do what Linux's does, from a program:
;   1. poll(nothing, 0, 50 ms) sleeps about that long (5 to 7 jiffies) and gives 0: "polltest: timeout ok";
;   2. a table of three: the terminal (nothing typed: not readable), a negative descriptor (skipped), a descriptor
;      that is not open (POLLNVAL): one entry has something: "polltest: table ok";
;   3. /dev/procs is readable once (the processes have changed since it was opened: the news is taken by the look),
;      then not; a child made by fork ends: it is readable again: "polltest: procs ok";
;   4. poll(the terminal, no timeout) waits for a key: the test types one, and the line is read: "polltest: key ok".
; Each step that fails says so instead ("polltest: timeout BAD" ...), and the program ends with status 1.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, fork, _exit, wait4, puts, put_newline
        cpu 286

POLLTEST_MS         equ 50              ; step 1's timeout: 5 jiffies
POLLTEST_LONG_MS    equ 3000            ; step 3's: the child ends long before
POLLTEST_NOT_OPEN   equ 15              ; a descriptor no program here has open

        section .rodata
msg_timeout         db "polltest: timeout ", 0
msg_table           db "polltest: table ", 0
msg_procs           db "polltest: procs ", 0
msg_key             db "polltest: key ", 0
msg_ok              db "ok", 0
msg_bad             db "BAD", 0
procs_path          db "/dev/procs", 0

        section .bss
fds                 resb 3 * pollfd_t_size
line                resb 16
status              resw 2
failed              resb 1

        section .text

; main: the four steps (the file's header).
;   in:  CX = argc, SI = argv
;   out: AX = 0 when every step passed, 1 when one did not
main:
        mov ax, SYS_times               ; 1: a timeout with nothing to wait for
        xor bx, bx
        int SYSCALL_VECTOR
        mov di, ax                      ; DI = the jiffy before
        mov bx, fds
        xor cx, cx
        mov dx, POLLTEST_MS
        call poll
        mov si, ax                      ; SI = its result
        mov ax, SYS_times
        xor bx, bx
        int SYSCALL_VECTOR
        sub ax, di                      ; the jiffies it took
        mov bx, msg_timeout
        test si, si
        jnz .bad1
        cmp ax, POLLTEST_MS / 10
        jb .bad1
        cmp ax, POLLTEST_MS / 10 + 2
        ja .bad1
        call ok
        jmp .two
.bad1:  call bad
.two:   mov word [fds + pollfd_t.fd], 0     ; 2: the terminal, a negative descriptor, one not open
        mov word [fds + pollfd_t.events], POLLIN
        mov word [fds + pollfd_t_size + pollfd_t.fd], -1
        mov word [fds + pollfd_t_size + pollfd_t.fd + 2], -1
        mov word [fds + pollfd_t_size + pollfd_t.events], POLLIN
        mov word [fds + 2 * pollfd_t_size + pollfd_t.fd], POLLTEST_NOT_OPEN
        mov word [fds + 2 * pollfd_t_size + pollfd_t.events], POLLIN
        mov bx, fds
        mov cx, 3
        xor dx, dx
        call poll
        mov bx, msg_table
        cmp ax, 1
        jne .bad2
        cmp word [fds + pollfd_t.revents], 0
        jne .bad2
        cmp word [fds + pollfd_t_size + pollfd_t.revents], 0
        jne .bad2
        cmp word [fds + 2 * pollfd_t_size + pollfd_t.revents], POLLNVAL
        jne .bad2
        call ok
        jmp .three
.bad2:  call bad
.three: mov bx, procs_path              ; 3: /dev/procs says when the processes change
        mov cx, O_RDONLY
        call open
        mov [fds + pollfd_t.fd], ax
        mov bx, fds
        mov cx, 1
        xor dx, dx
        call poll                       ; (changed since it was opened, or not: the look takes the news)
        mov bx, fds
        mov cx, 1
        xor dx, dx
        call poll
        mov bx, msg_procs
        test ax, ax
        jnz .bad3                       ; nothing has changed since
        call fork
        test ax, ax
        jnz .parent
        xor bx, bx
        call _exit                      ; the child: it ends at once
.parent:
        mov di, ax                      ; DI = the child
        mov bx, fds
        mov cx, 1
        mov dx, POLLTEST_LONG_MS
        call poll                       ; until it has ended
        push ax
        mov bx, di
        mov cx, status
        xor dx, dx
        xor si, si
        call wait4
        pop ax
        mov bx, msg_procs
        cmp ax, 1
        jne .bad3
        cmp word [fds + pollfd_t.revents], POLLIN
        jne .bad3
        call ok
        jmp .four
.bad3:  call bad
.four:  mov word [fds + pollfd_t.fd], 0     ; 4: the terminal, until a key is typed
        mov bx, fds
        mov cx, 1
        mov dx, -1
        call poll
        mov bx, msg_key
        cmp ax, 1
        jne .bad4
        cmp word [fds + pollfd_t.revents], POLLIN
        jne .bad4
        push bx
        xor bx, bx
        mov cx, line
        mov dx, 16
        call read                       ; the line the key starts
        pop bx
        call ok
        jmp .end
.bad4:  call bad
.end:   xor ah, ah
        mov al, [failed]
        ret

; poll: the system call (the C library has no wrapper yet).
;   in:  BX = the table, CX = its entries, DX = the timeout in milliseconds
;   out: AX = the entries with something, or -errno
poll:
        mov ax, SYS_poll
        int SYSCALL_VECTOR
        ret

; ok: print a step's name and "ok".
;   in:  BX = the step's text
;   out: nothing
ok:
        push si
        mov si, bx
        call puts
        mov si, msg_ok
        call puts
        call put_newline
        pop si
        ret

; bad: print a step's name and "BAD", and remember that a step failed.
;   in:  BX = the step's text
;   out: nothing
bad:
        push si
        mov si, bx
        call puts
        mov si, msg_bad
        call puts
        call put_newline
        mov byte [failed], 1
        pop si
        ret

%include "user/libc/libc_shared.inc"
