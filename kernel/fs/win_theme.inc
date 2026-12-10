; kernel/fs/win_theme.inc: the theme's colours, kept for the programs that ask (ioctl on /dev/win).
;
; Job: the window server loads a theme (16 colours) into the VGA's DAC, which no program can read (the DAC is the
; server's: user/wm/theme.inc). A graphical program that draws with a colour's number (docs/WINDOWS.md) may want to
; know the shade it will have, to choose a text colour that reads on it or to draw a picture in the same colours. So
; the server tells the kernel the 48 bytes (red, green and blue of colours 0 to 15, 6 bits each, as the DAC has them)
; with ioctl(WIN_THEME_SET) whenever it has a theme, and any program with /dev/win open asks with ioctl(WIN_THEME_GET):
; libwin's win_theme. The kernel does no more than keep the bytes (WIN_THEME_SIZE of them, in its .bss: zero until the
; server first tells). They are dispatched from win_dev_ioctl (kernel/fs/win.inc).

        section .bss
win_theme           resb WIN_THEME_SIZE ; the theme's colours the server last told

        section .text

; win_theme_get: WIN_THEME_GET: the theme's colours, for a program that draws with the colours' numbers and wants to know
; their shades (libwin's win_theme).
;   in:  DX = a buffer of WIN_THEME_SIZE bytes in the caller's segment
;   out: CF clear and AX = 0 (the buffer is filled; a bad pointer leaves it as it is)
win_theme_get:
        mov si, win_theme
        mov di, dx
        mov cx, WIN_THEME_SIZE
        call copy_to_user
        xor ax, ax
        ret

; win_theme_set: WIN_THEME_SET: the window server tells the colours of the theme it has loaded into the DAC.
;   in:  BX = the open file (the server's), DX = WIN_THEME_SIZE bytes in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = EINVAL when the caller is not the server's descriptor (or a bad
;        pointer: the theme kept, the call gives -EFAULT)
win_theme_set:
        cmp word [bx + file_t.cluster], WIN_SERVER_FILE
        jne win_dev_ioctl.invalid
        mov si, dx
        mov di, win_theme
        mov cx, WIN_THEME_SIZE
        call user_readable              ; asked first: a failed copy would zero the theme every program reads
        jc .fault
        call copy_from_user
        jc .fault                       ; (never: the range was asked above)
        xor ax, ax
        ret
.fault: ret                             ; (CF set; the call gives -EFAULT)
