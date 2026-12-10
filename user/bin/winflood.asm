; user/bin/winflood.asm: /bin/winflood, a test program: several programs drawing as fast as they can at once.
;
; Job: let the short check fill the kernel's ring of messages to the window server (kernel/fs/win.inc) from several
; programs at the same time, which a slow CPU does in the tour's multitasking scene. WINFLOOD_CHILDREN children each
; open a window and send WINFLOOD_FILLS fills in full batches of libgfx, far faster than the server draws them, so
; their writes wait for room in the ring together. Each says "winflood: child N done"; the parent collects them and
; says "winflood: ok" when all ended with status 0. Before 0.36.1 a writer that waited had its half-made message
; overwritten by another's, the ring lost its order, and every graphical program stopped for good.

WINFLOOD_CHILDREN   equ 3
WINFLOOD_FILLS      equ 600
WINFLOOD_SIZE       equ 64              ; each fill's width and height, in pixels
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC fork, wait4, _exit, puts, put_newline, put_udec32, complain
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open

        section .rodata
winflood_name       db "winflood", 0
winflood_device     db "/dev/win", 0
msg_child           db "winflood: child ", 0
msg_done            db " done", 0
msg_ok              db "winflood: ok", 0
msg_failed          db "winflood: FAILED", 0

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
status              resd 1
number              resw 1
failures            resw 1

        section .text

; main: fork the children, then collect them.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
main:
        xor cx, cx
.fork:  call fork
        jc .failed
        test ax, ax
        jz child                        ; (CX = the child's number)
        inc cx
        cmp cx, WINFLOOD_CHILDREN
        jb .fork
.wait:  mov bx, -1
        mov cx, status
        xor dx, dx
        xor si, si
        call wait4
        jc .collected                   ; no child left
        cmp word [status], 0
        je .wait
        inc word [failures]
        jmp .wait
.collected:
        mov si, msg_ok
        cmp word [failures], 0
        je .say
.failed:
        mov si, msg_failed
.say:   call puts
        call put_newline
        xor ax, ax
        cmp si, msg_ok
        je .done
        mov ax, EXIT_FAILURE
.done:  ret

; child: one child's window and its fills; it exits with 0, or EXIT_FAILURE when the window cannot be opened or a
; write fails. Does not return.
;   in:  CX = the child's number (0 to WINFLOOD_CHILDREN - 1)
child:
        mov [number], cx
        mov bx, window
        mov si, winflood_name
        mov di, si
        call win_open
        jc .failed
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
        mov bp, WINFLOOD_FILLS
.fill:  mov al, [number]
        add al, 9                       ; rose, lime, yellow: one colour a child
        xor cx, cx
        xor dx, dx
        mov si, WINFLOOD_SIZE
        mov di, si
        call gfx_fill                   ; (a full batch is sent at once)
        jc .failed
        dec bp
        jnz .fill
        call gfx_flush
        jc .failed
        mov si, msg_child
        call puts
        mov ax, [number]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, msg_done
        call puts
        call put_newline
        xor bx, bx
        call _exit
.failed:
        mov si, winflood_device
        mov di, winflood_name
        call complain
        mov bx, EXIT_FAILURE
        call _exit

%include "user/libc/libc_shared.inc"
