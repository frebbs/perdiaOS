; user/bin/wintest.asm: /bin/wintest, a test program: a graphical window whose program ignores being asked to close.
;
; Job: let the short check see what the window manager does with a graphical program that will not close
; (docs/WINDOWS.md, "Closing"): Alt+Q sends WIN_EV_CLOSE, which this program only reports ("wintest: close
; ignored") before it waits again; two seconds later the window manager kills it (SIGKILL) and removes its window.
; It also checks that drawing is held to the window: on each expose it fills a rectangle far larger than the
; window, starting above and left of it, in magenta (colour 13); only the window's inside may turn magenta, never
; its border or the gaps round it. It prints "wintest: open WxH" when its first expose comes, and for every expose
; "wintest: expose X,Y WxH", the part it was asked to draw (libwin's win_t.ex ...): an expose for a PART of the window
; (docs/WINDOWS.md, "Events") is filled in light green instead, that part only. The key "i" asks the window server for
; such an expose (win_invalidate: the rectangle at 16,32, 40 by 24 pixels), so the short check sees the server clear
; a part of a window, name it in the expose, and leave the rest of the picture alone. After each full fill it draws
; a small picture with WIN_REQ_BITMAP (16 x 4 pixels at 200,120: colour 14 on colour 1), a record it writes itself.
; The key "t" asks libwin for the theme's colours (win_theme) and reports colour 14's red, green and blue (0-63) as
; "wintest: theme R G B", or "wintest: no theme". A pointer event (WIN_EV_POINTER) is reported as "wintest: pointer X,Y B": where it is in the inside, and the
; buttons held.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_newline, put_udec32, complain, write
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_next_event, win_invalidate, win_theme

WINTEST_COLOUR      equ 13              ; pink
WINTEST_OUTSIDE     equ 50              ; how far above and left of the window the fill starts
WINTEST_LARGE       equ 2000            ; and how large it is
WINTEST_PART_COLOUR equ 10              ; light green: an expose's part
WINTEST_PART_X      equ 16              ; the rectangle "i" invalidates
WINTEST_PART_Y      equ 32
WINTEST_PART_W      equ 40
WINTEST_PART_H      equ 24

        section .rodata
wintest_name        db "wintest", 0
wintest_device      db "/dev/win", 0
msg_open            db "wintest: open ", 0
msg_by              db "x", 0
msg_close           db "wintest: close ignored", 0
msg_expose          db "wintest: expose ", 0
msg_pointer         db "wintest: pointer ", 0
; A WIN_REQ_BITMAP record: 16 x 4 pixels at (200, 120), the accent (14) on red (1): a row of 1s, a row of 0s, then the left
; half's right nibble and the right half's left nibble (0Fh, F0h), and its inverse.
wintest_bitmap      db WIN_REQ_BITMAP, wintest_bitmap_end - wintest_bitmap, 14, 1
                    dw 200, 120, 16, 4
                    db 0xFF, 0xFF, 0x00, 0x00, 0x0F, 0xF0, 0xF0, 0x0F
wintest_bitmap_end:
msg_theme           db "wintest: theme ", 0
msg_theme_none      db "wintest: no theme", 0
msg_comma           db ",", 0
msg_space           db " ", 0

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
exposed             resb 1
theme               resb WIN_THEME_SIZE ; win_theme's answer

        section .text

; main: open the window, then answer its events for ever: draw on an expose, ignore a close.
;   in:  CX = argc, SI = argv
;   out: AX = 1 when the window cannot be opened (else it never returns: it is killed)
main:
        mov bx, window
        mov si, wintest_name
        mov di, si
        call win_open
        jnc .opened
        mov si, wintest_device
        mov di, wintest_name
        call complain
        mov ax, 1
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
.loop:  mov bx, window
        call win_next_event
        jc .loop
        cmp al, WIN_EV_CLOSE
        je .close
        cmp al, WIN_EV_KEY
        je .key
        cmp al, WIN_EV_POINTER
        je .pointer
        cmp al, WIN_EV_EXPOSE
        jne .loop
        mov ax, [window + win_t.ew]     ; all of it, or a part?
        cmp ax, [window + win_t.w]
        jne .part
        mov ax, [window + win_t.eh]
        cmp ax, [window + win_t.h]
        jne .part
        mov bx, batch
        mov al, WINTEST_COLOUR
        mov cx, -WINTEST_OUTSIDE
        mov dx, cx
        mov si, WINTEST_LARGE
        mov di, si
        call gfx_fill
        call gfx_flush
        mov bx, [window + win_t.fd]
        mov cx, wintest_bitmap
        mov dx, wintest_bitmap_end - wintest_bitmap
        call write                      ; (after the fill: the batch is sent first)
        jmp .drawn
.part:  mov bx, batch
        mov al, WINTEST_PART_COLOUR
        mov cx, [window + win_t.ex]
        mov dx, [window + win_t.ey]
        mov si, [window + win_t.ew]
        mov di, [window + win_t.eh]
        call gfx_fill
.drawn: call gfx_flush
        call .say_expose
        cmp byte [exposed], 0
        jne .loop
        mov byte [exposed], 1
        mov si, msg_open
        call puts
        mov ax, [window + win_t.w]
        call .number
        mov si, msg_by
        call puts
        mov ax, [window + win_t.h]
        call .number
        call put_newline
        jmp .loop
.close: mov si, msg_close
        call puts
        call put_newline
        jmp .loop
.key:   cmp cl, 't'
        je .theme
        cmp cl, 'i'
        jne .loop
        mov bx, window
        mov cx, WINTEST_PART_X
        mov dx, WINTEST_PART_Y
        mov si, WINTEST_PART_W
        mov di, WINTEST_PART_H
        call win_invalidate
        jmp .loop
.theme:                                 ; "wintest: theme R G B": colour 14 as the window server loaded it
        mov bx, window
        mov di, theme
        call win_theme
        jc .no_theme
        mov si, msg_theme
        call puts
        mov al, [theme + 14 * 3]
        xor ah, ah
        call .number
        mov si, msg_space
        call puts
        mov al, [theme + 14 * 3 + 1]
        xor ah, ah
        call .number
        mov si, msg_space
        call puts
        mov al, [theme + 14 * 3 + 2]
        xor ah, ah
        call .number
        call put_newline
        jmp .loop
.no_theme:
        mov si, msg_theme_none
        call puts
        call put_newline
        jmp .loop
.pointer:                               ; "wintest: pointer X,Y B"
        mov si, msg_pointer
        call puts
        mov ax, cx
        call .number
        mov si, msg_comma
        call puts
        mov ax, dx
        call .number
        mov si, msg_space
        call puts
        mov ax, [window + win_t.event + win_event_t.c]
        call .number
        call put_newline
        jmp .loop
.say_expose:                            ; "wintest: expose X,Y WxH"
        mov si, msg_expose
        call puts
        mov ax, [window + win_t.ex]
        call .number
        mov si, msg_comma
        call puts
        mov ax, [window + win_t.ey]
        call .number
        mov si, msg_space
        call puts
        mov ax, [window + win_t.ew]
        call .number
        mov si, msg_by
        call puts
        mov ax, [window + win_t.eh]
        call .number
        jmp put_newline
.number:                                ; AX in decimal
        push cx
        push dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc_shared.inc"
