; user/bin/fbtest.asm: /bin/fbtest: own the screen through /dev/fb0, as the window server does.
;
; Job: test /dev/fb0 (kernel/fs/fb.inc), as the fb.* test of the short check reads it. fbtest opens /dev/fb0, asks for
; the VGA (FBIOMAP: a selector for the planes, and the ports), and shows screen 7 (ioctl VT_ACTIVATE on its terminal).
; Then it answers the events:
;   FB_EV_ACQUIRE   it draws: the whole screen green, a yellow band across its top 16 scan lines, programming the
;                   VGA's registers itself (OUT works: IOPL 3), and prints "fbtest: acquired";
;   FB_EV_RELEASE   it prints "fbtest: released" and answers FBIORELEASED, so the console comes back;
;   FB_EV_KEY       it prints "fbtest: key " and the character; q ends it, and the console comes back.
; What it prints goes to its terminal (tty1), which is not on the screen while fbtest owns it: COM1 shows it.

EXIT_FAILURE        equ 1
STDIN_FILENO        equ 0
SCREEN_FB           equ 7
FB_COLOUR           equ 2               ; green
BAND_COLOUR         equ 11              ; yellow
SCREEN_BYTES        equ 640 / 8 * 480   ; one plane's bytes on the screen
BAND_BYTES          equ 640 / 8 * 16
VGA_SEQ_INDEX       equ 0x3C4
VGA_GC_INDEX        equ 0x3CE
SEQ_MAP_MASK        equ 0x02
GC_SET_RESET        equ 0x00
GC_ENABLE_SET_RESET equ 0x01
ALL_PLANES          equ 0x0F

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, ioctl, puts, putchar, complain

        section .rodata
path_fb             db "/dev/fb0", 0
fbtest_name         db "fbtest", 0
text_acquired       db "fbtest: acquired", 13, 10, 0
text_released       db "fbtest: released", 13, 10, 0
text_key            db "fbtest: key ", 0
text_newline        db 13, 10, 0

        section .bss
fb                  resw 1
planes              resw 1
event               resb fb_event_t_size

        section .text

; main: own the screen until q.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
main:
        mov bx, path_fb
        mov cx, O_RDWR
        call open
        jc .failed
        mov [fb], ax
        mov bx, ax
        mov cx, FBIOMAP
        xor dx, dx
        call ioctl                      ; AX = the planes' selector
        jc .failed
        mov [planes], ax
        mov bx, STDIN_FILENO
        mov cx, VT_ACTIVATE
        mov dx, SCREEN_FB
        call ioctl
        jc .failed
.next:  mov bx, [fb]
        mov cx, event
        mov dx, fb_event_t_size
        call read
        jc .failed
        mov al, [event + fb_event_t.type]
        cmp al, FB_EV_ACQUIRE
        je .acquire
        cmp al, FB_EV_RELEASE
        je .release
        cmp al, FB_EV_KEY
        jne .next
        mov si, text_key
        call puts
        mov al, [event + fb_event_t.a]
        call putchar
        mov si, text_newline
        call puts
        cmp byte [event + fb_event_t.a], "q"
        jne .next
        xor ax, ax                      ; the end closes /dev/fb0: the console comes back
        ret
.acquire:
        call draw
        mov si, text_acquired
        call puts
        jmp .next
.release:
        mov si, text_released
        call puts
        mov bx, [fb]
        mov cx, FBIORELEASED
        xor dx, dx
        call ioctl
        jmp .next
.failed:
        mov si, path_fb
        mov di, fbtest_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; draw: the screen green with a yellow band at the top, through the VGA's set/reset: every byte written puts the
; colour in all 8 of its pixels, whatever the byte.
;   in:  planes
;   out: AX, CX, DX, DI changed
draw:
        push es
        mov es, [planes]
        mov dx, VGA_SEQ_INDEX
        mov ax, ALL_PLANES << 8 | SEQ_MAP_MASK
        out dx, ax
        mov dx, VGA_GC_INDEX
        mov ax, ALL_PLANES << 8 | GC_ENABLE_SET_RESET
        out dx, ax
        mov ax, FB_COLOUR << 8 | GC_SET_RESET
        out dx, ax
        xor di, di
        mov cx, SCREEN_BYTES
        rep stosb
        mov ax, BAND_COLOUR << 8 | GC_SET_RESET
        out dx, ax
        xor di, di
        mov cx, BAND_BYTES
        rep stosb
        mov ax, GC_ENABLE_SET_RESET     ; (AH = 0: set/reset off again)
        out dx, ax
        pop es
        ret

%include "user/libc/libc_shared.inc"
