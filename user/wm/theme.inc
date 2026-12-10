; user/wm/theme.inc: the window server's theme: the sixteen colours it loads into the VGA's DAC.
;
; Job: keep the palette the window server's screen is shown in, and load it. A pixel of mode 12h is a number from 0
; to 15; the VGA's DAC turns each number into red, green and blue (6 bits each: 0-63). The kernel loads perdiaOS's
; default colours (lib/palette.inc, "perdia night") for its console; the window server starts from the same table
; and a configuration file may change any entry (docs/CONFIG.md):
;       palette {
;           color0 = rgb(05060a)        # the background
;           color14 = rgb(22d3ee)       # the accent
;       }
; in /etc/wm.conf itself or in a THEME, a file of its own that /etc/wm.conf names ("source = /etc/themes/NAME.conf")
; or that "wm FILE" reads. The numbers keep their roles in every theme (0 the background, 7 text, 8 lines, 14 the
; accent...: lib/palette.inc), so a program's colours stay right whatever theme is loaded.
;
; WHO WRITES THE DAC. The window server owns the VGA while it has the screen (IOPL 3 through /dev/fb0), so it writes
; the DAC itself: theme_load, when the screen comes to it (FB_EV_ACQUIRE) and when a configuration has been read.
; When the console takes the screen back the kernel loads its own colours again (kernel/fs/fb.inc, fb_hand_back), so
; a theme never reaches the console. Writing an entry: its number to port 3C8h, then red, green and blue to 3C9h; the
; DAC moves on to the next entry by itself, so the 16 are one number and 48 bytes.
;
; A GRAPHICAL PROGRAM that draws with a colour's number gets that number's shade in the theme (the roles are fixed, the
; shades are not its choice); to know the shade (to draw a picture of the same colours, or to choose a text colour
; that reads on it) it calls win_theme (libwin), which gives it the 48 bytes below: the server tells the kernel them
; whenever it has a theme (theme_publish: ioctl WIN_THEME_SET). The console's colours (tty1) are the kernel's own.
;
; theme_palette is also what draw_nearest_colour (user/wm/draw.inc) compares a configuration's rgb() with.

THEME_DAC_WRITE     equ 0x3C8           ; the first entry to write; then red, green, blue to 3C9h, entry after entry
THEME_DAC_DATA      equ 0x3C9
THEME_DAC_SHIFT     equ 2               ; 8 bits of a colour to the DAC's 6
THEME_SETTING_SIZE  equ 4               ; a colour as lib/conf_values.inc stores it: blue, green, red, 0

        section .rodata
theme_default:
        PERDIA_PALETTE

        section .bss
theme_palette       resb PALETTE_SIZE   ; the colours shown: 16 entries of red, green, blue (0-63)

        section .text

; theme_defaults: every colour back to perdiaOS's own (lib/palette.inc). Nothing is loaded into the DAC here.
;   in:  nothing
;   out: nothing
theme_defaults:
        push cx
        push si
        push di
        mov si, theme_default
        mov di, theme_palette
        mov cx, PALETTE_SIZE
        rep movsb
        call theme_publish              ; (a program may ask before the screen is the server's)
        pop di
        pop si
        pop cx
        ret

; theme_setting: take a setting conf_table_set has just stored when it is one of the palette's ("palette:colorN"):
; its 8 bits of red, green and blue become the theme's entry N, at the DAC's 6.
;   in:  BX = the setting's record in conf_wm_keys (a conf_key_t)
;   out: CF clear when it was a palette colour (taken); CF set when it is another setting
theme_setting:
        push ax
        push cx
        push si
        push di
        mov si, [bx + conf_key_t.store]
        mov di, si
        sub di, conf_wm_palette
        jb .other
        cmp di, CONF_WM_COLOURS * THEME_SETTING_SIZE
        jae .other
        mov ax, di                      ; N * 4 becomes N * 3: where entry N is
        shr ax, 1
        shr ax, 1
        sub di, ax
        add di, theme_palette
        mov cl, THEME_DAC_SHIFT
        mov al, [si + 2]                ; red
        shr al, cl
        mov [di], al
        mov al, [si + 1]                ; green
        shr al, cl
        mov [di + 1], al
        mov al, [si]                    ; blue
        shr al, cl
        mov [di + 2], al
        clc
        jmp .done
.other: stc
.done:  pop di
        pop si
        pop cx
        pop ax
        ret

; theme_publish: tell the kernel the theme's 48 bytes (the same as the DAC has), for a graphical program that asks what shade
; each colour number is: libwin's win_theme reads them (ioctl WIN_THEME_SET on the server's descriptor of /dev/win).
;   in:  nothing
;   out: nothing
theme_publish:
        pusha
        mov bx, [wm_win_fd]
        mov cx, WIN_THEME_SET
        mov dx, theme_palette
        call ioctl
        popa
        ret

; theme_load: load the theme's 16 colours into the DAC (the file's header). Only while the screen is the server's.
;   in:  nothing
;   out: nothing
theme_load:
        cmp byte [wm_on], 0
        je .off
        push ax
        push cx
        push dx
        push si
        mov dx, THEME_DAC_WRITE
        xor al, al
        out dx, al                      ; from entry 0
        inc dx                          ; THEME_DAC_DATA: red, green, blue, and on to the next entry
        mov si, theme_palette
        mov cx, PALETTE_SIZE
.dac:   lodsb
        out dx, al
        loop .dac
        call theme_publish
        pop si
        pop dx
        pop cx
        pop ax
.off:   ret
