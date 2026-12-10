; user/bin/mousetest.asm: /bin/mousetest, a test program: the mouse's packets, from /dev/mouse, as text.
;
; Job: let the short check, and a person at the machine, see what the mouse device gives (kernel/fs/mouse.inc;
; docs/MOUSE.md). It opens /dev/mouse (without a mouse: "mousetest: /dev/mouse: No such device", status 1), says
; "mousetest: ready", and prints each packet it reads as a line:
;   mouse: b=1 dx=12 dy=-3 dz=0     the buttons held (bit 0 left, bit 1 right, bit 2 middle), the movement to the
;                                   right and UP, and the wheel's
; How it reads is chosen by its argument:
;   mousetest        waits in poll for the device, then reads: a line a packet, as they come (Ctrl+C ends it)
;   mousetest -b     the same without poll: it sleeps in read
;   mousetest -k     reads only when a line is typed at its terminal (Enter): then every packet that waits, found
;                    with poll and no timeout, and "mousetest: read N"; so a test moves the mouse and presses its
;                    buttons BETWEEN two reads and sees what a slow reader finds. A line starting with q ends it
;   mousetest -q     prints nothing for a movement: it adds them up, and at each change of the buttons says
;                    "mousetest: total x=X y=Y z=Z b=B n=N" (the sums since it started, the buttons now, the packets
;                    read); run in the background while other programs work, it shows that no movement is lost
;                    under load

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, puts, putchar, put_newline, put_udec32, complain

MOUSE_PACKET        equ 4               ; bytes a read gives (kernel/fs/mouse.inc)
MOUSE_BUTTONS       equ 0x07
LINE_SIZE           equ 16
EXIT_FAILURE        equ 1

        section .rodata
mouse_path          db "/dev/mouse", 0
mousetest_name      db "mousetest", 0
msg_ready           db "mousetest: ready", 13, 10, 0
msg_packet          db "mouse: b=", 0
msg_dx              db " dx=", 0
msg_dy              db " dy=", 0
msg_dz              db " dz=", 0
msg_read            db "mousetest: read ", 0
msg_total           db "mousetest: total x=", 0
msg_y               db " y=", 0
msg_z               db " z=", 0
msg_b               db " b=", 0
msg_n               db " n=", 0

        section .bss
mode                resb 1              ; the argument's letter (b, k, q), or 0
buttons             resb 1              ; the buttons of the packet before (-q)
fds                 resb pollfd_t_size
packet              resb MOUSE_PACKET
total_x             resw 1              ; -q: the sums,
total_y             resw 1
total_z             resw 1
count               resw 1              ; and the packets read (-k: in this round)
line                resb LINE_SIZE

        section .text

; main: open the device, then read and report in the way the argument names (the file's header).
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when the device cannot be opened
main:
        cmp cx, 2
        jb .open
        mov bx, [si + 2]
        mov al, [bx + 1]                ; "-k": its letter
        mov [mode], al
.open:  mov bx, mouse_path
        xor cx, cx                      ; O_RDONLY
        call open
        jnc .opened
        mov si, mouse_path
        mov di, mousetest_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.opened:
        mov [fds + pollfd_t.fd], ax
        mov word [fds + pollfd_t.events], POLLIN
        mov si, msg_ready
        call puts
        cmp byte [mode], 'k'
        je .keyed
.loop:  cmp byte [mode], 0
        jne .read                       ; -b and -q sleep in read
        mov dx, -1
        call wait_packet
        jz .loop
.read:  call read_packet
        jc .loop                        ; (a signal ends the program, not the call)
        cmp byte [mode], 'q'
        je .quiet
        call print_packet
        jmp .loop
.quiet: mov al, [packet]
        and al, MOUSE_BUTTONS
        cmp al, [buttons]
        je .loop
        mov [buttons], al
        call print_total
        jmp .loop
.keyed: xor bx, bx                      ; a line from the terminal: now look
        mov cx, line
        mov dx, LINE_SIZE
        call read
        jc .end
        test ax, ax
        jz .end
        cmp byte [line], 'q'
        je .end
        mov word [count], 0
.drain: xor dx, dx
        call wait_packet
        jz .drained
        call read_packet
        jc .drained
        call print_packet
        jmp .drain
.drained:
        mov si, msg_read
        call puts
        mov ax, [count]
        call put_number
        call put_newline
        jmp .keyed
.end:   xor ax, ax
        ret

; wait_packet: poll the device (the C library has no wrapper for poll).
;   in:  DX = the timeout in milliseconds (-1: none; 0: only look)
;   out: ZF set when nothing waits (or the call failed); AX, BX, CX changed
wait_packet:
        mov bx, fds
        mov cx, 1
        mov ax, SYS_poll
        int SYSCALL_VECTOR
        cmp ax, 1
        jne .none
        test word [fds + pollfd_t.revents], POLLIN
        ret
.none:  xor ax, ax                      ; (ZF set)
        ret

; read_packet: read one packet into packet, and add it to the sums.
;   in:  nothing
;   out: CF clear; or CF set when the read failed or gave no whole packet; AX, BX, CX, DX changed
read_packet:
        mov bx, [fds + pollfd_t.fd]
        mov cx, packet
        mov dx, MOUSE_PACKET
        call read
        jc .done
        cmp ax, MOUSE_PACKET
        jne .short
        inc word [count]
        mov al, [packet + 1]
        cbw
        add [total_x], ax
        mov al, [packet + 2]
        cbw
        add [total_y], ax
        mov al, [packet + 3]
        cbw
        add [total_z], ax
        clc
        ret
.short: stc
.done:  ret

; print_packet: "mouse: b=B dx=N dy=N dz=N" for the packet read last.
;   in:  nothing
;   out: nothing; AX, SI changed
print_packet:
        mov si, msg_packet
        call puts
        mov al, [packet]
        and ax, MOUSE_BUTTONS
        call put_number
        mov si, msg_dx
        mov al, [packet + 1]
        call put_field
        mov si, msg_dy
        mov al, [packet + 2]
        call put_field
        mov si, msg_dz
        mov al, [packet + 3]
        call put_field
        jmp put_newline

; print_total: "mousetest: total x=X y=Y z=Z b=B n=N": the sums, the buttons now, the packets read.
;   in:  nothing
;   out: nothing; AX, SI changed
print_total:
        mov si, msg_total
        call puts
        mov ax, [total_x]
        call put_number
        mov si, msg_y
        call puts
        mov ax, [total_y]
        call put_number
        mov si, msg_z
        call puts
        mov ax, [total_z]
        call put_number
        mov si, msg_b
        call puts
        mov al, [buttons]
        xor ah, ah
        call put_number
        mov si, msg_n
        call puts
        mov ax, [count]
        call put_number
        jmp put_newline

; put_field: a name and a signed byte in decimal.
;   in:  SI = the name, AL = the byte
;   out: nothing; AX changed
put_field:
        call puts
        cbw
; put_number: a signed number in decimal.
;   in:  AX = the number
;   out: nothing; AX changed
put_number:
        push cx
        push dx
        test ax, ax
        jns .digits
        push ax
        mov al, '-'
        call putchar
        pop ax
        neg ax
.digits:
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc_shared.inc"
