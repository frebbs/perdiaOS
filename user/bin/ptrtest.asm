; user/bin/ptrtest.asm: /bin/ptrtest, a test program: pointer events through /dev/win, with itself as the server.
;
; Job: let the short check see what the kernel's relay (kernel/fs/win.inc, kernel/fs/win_queue.inc) does with the
; pointer's events (WIN_EV_POINTER; docs/MOUSE.md, "Pointer events") without a window server that sends them: the
; program takes the server's place itself (ioctl WIN_SERVE: it fails with "Device or resource busy" while /bin/wm
; runs) and forks. The CHILD opens a window and prints every event it reads, "ptrtest: event T A,B C" (the type, a
; and b, c), until a close event. The PARENT reads the child's WIN_MSG_CREATE for the window's number, then posts
; PTR_POSTS events in ONE write, so all of them are queued before the child reads the first:
;   three movements with no button held      the child must find only the last (30,20)
;   a press of the left button at 30,20      never merged: found as it was, though movements follow it,
;   two movements with the button held       of which the first is kept after the press and the second replaces
;   a release at 60,40                       it; the release is found as it was
;   a key ("k"), then a movement, then       the key keeps its place between movements: the one before it is not
;   another                                  replaced by those after it, which become one
;   a close event                            ends the child
; So the child prints 8,30,20,0  8,30,20,1  8,50,35,1  8,60,40,0  5,107,0,0  8,80,80,0  6: seven events for the
; eleven posted, in a queue that holds seven. The parent waits for the child and says "ptrtest: done".

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, write, ioctl, fork, wait4, _exit, puts, putchar, put_newline, put_udec32, complain
%include "kernel/syscall/win_format.inc"

PTR_POSTS           equ 11
EXIT_FAILURE        equ 1

; POST type, a, b, c: one win_post_t, its window's number filled in when it is known.
%macro POST 4
        dw 0
        db %1, 0
        dw %2, %3, %4
%endmacro

        section .rodata
win_path            db "/dev/win", 0
ptrtest_name        db "ptrtest", 0
msg_event           db "ptrtest: event ", 0
msg_done            db "ptrtest: done", 13, 10, 0

        section .data
create              dw ptrtest_name, ptrtest_name   ; a win_create_t: the title and the class
posts:  POST WIN_EV_POINTER, 10, 10, 0
        POST WIN_EV_POINTER, 20, 15, 0
        POST WIN_EV_POINTER, 30, 20, 0
        POST WIN_EV_POINTER, 30, 20, WIN_BUTTON_LEFT
        POST WIN_EV_POINTER, 40, 30, WIN_BUTTON_LEFT
        POST WIN_EV_POINTER, 50, 35, WIN_BUTTON_LEFT
        POST WIN_EV_POINTER, 60, 40, 0
        POST WIN_EV_KEY, 'k', 0, 0
        POST WIN_EV_POINTER, 70, 70, 0
        POST WIN_EV_POINTER, 80, 80, 0
        POST WIN_EV_CLOSE, 0, 0, 0
posts_end:

        section .bss
server              resw 1              ; the server's descriptor
window              resw 1              ; the child's
event               resb win_event_t_size
message             resb WIN_MSG_MAX
status              resw 2

        section .text

; main: become the window server, fork the program with the window, and post its events (the file's header).
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when /dev/win cannot be served
main:
        call open_win
        jc .failed
        mov [server], ax
        mov bx, ax
        mov cx, WIN_SERVE
        xor dx, dx
        call ioctl
        jc .failed
        call fork
        test ax, ax
        jz child
        mov di, ax                      ; DI = the child
.create:
        mov bx, [server]                ; the child's window: its number is in the message
        mov cx, message
        mov dx, WIN_MSG_MAX
        call read
        jc .failed
        cmp byte [message + win_msg_t.type], WIN_MSG_CREATE
        jne .create
        mov ax, [message + win_msg_t.id]
        mov bx, posts
.number:
        mov [bx + win_post_t.id], ax
        add bx, win_post_t_size
        cmp bx, posts_end
        jb .number
        mov bx, [server]
        mov cx, posts
        mov dx, posts_end - posts
        call write                      ; every event queued before the child reads one
        mov bx, di
        mov cx, status
        xor dx, dx
        xor si, si
        call wait4
        mov si, msg_done
        call puts
        xor ax, ax
        ret
.failed:
        mov si, win_path
        mov di, ptrtest_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; open_win: open /dev/win.
;   in:  nothing
;   out: CF clear and AX = the descriptor; or CF set and AX = the errno
open_win:
        mov bx, win_path
        mov cx, O_RDWR
        jmp open

; child: the program with the window: open it, then print each event until the close.
;   in:  nothing
;   out: Does not return.
child:
        call open_win
        jc .end
        mov [window], ax
        mov bx, ax
        mov cx, WIN_CREATE
        mov dx, create
        call ioctl
        jc .end
.next:  mov bx, [window]
        mov cx, event
        mov dx, win_event_t_size
        call read
        jc .end
        test ax, ax
        jz .end                         ; the window is gone
        mov si, msg_event
        call puts
        mov al, [event + win_event_t.type]
        xor ah, ah
        mov bl, ' '
        call put_number
        mov ax, [event + win_event_t.a]
        mov bl, ','
        call put_number
        mov ax, [event + win_event_t.b]
        mov bl, ' '
        call put_number
        mov ax, [event + win_event_t.c]
        mov bl, 13
        call put_number
        mov al, 10
        call putchar
        cmp byte [event + win_event_t.type], WIN_EV_CLOSE
        jne .next
.end:   xor bx, bx
        call _exit

; put_number: a number in decimal, and a character after it.
;   in:  AX = the number, BL = the character
;   out: nothing; AX, CX, DX changed
put_number:
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, bl
        jmp putchar

%include "user/libc/libc_shared.inc"
