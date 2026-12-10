; user/bin/mixer.asm: /bin/mixer: show or set the sound card's volumes.
;
; Job: the card's mixer from the command line (docs/SOUND.md), through libsnd (user/libsnd/pcm.inc) and /dev/mixer:
;   mixer                 show the card's DSP version and its three volumes, left and right, in percent:
;                             Sound Blaster DSP 4.05
;                             master  77%  77%
;                             pcm     77%  77%
;                             fm      77%  77%
;   mixer master|pcm|fm N   set one volume, both sides, to N percent (0-100)
; "master" is everything the card plays, "pcm" its sampled sound (/dev/dsp), "fm" its FM chip's music. The card
; keeps 32 steps of each, so the percent shown may differ a little from the one set.
; The exit status is 1 when the machine has no sound card ("No such device") or the arguments are wrong.

EXIT_FAILURE        equ 1
MIXER_FIELD         equ 4               ; a volume's column: three digits and a space before them

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, nanosleep, puts, putchar, put_newline, put_udec32, complain
        IMPORT_LIBC str_parse_uint, str_equal_nocase, math_div32, math_mul32
%include "user/libsnd/snd.inc"
%include "user/libsnd/pcm.inc"

        section .rodata
mixer_name          db "mixer", 0
mixer_usage         db "mixer: usage: mixer [master|pcm|fm PERCENT]", 13, 10, 0
mixer_dsp           db "Sound Blaster DSP ", 0
mixer_master        db "master", 0
mixer_pcm           db "pcm", 0
mixer_fm            db "fm", 0
mixer_names         dw mixer_master, mixer_pcm, mixer_fm
MIXER_NAMES         equ 3
mixer_pad           db "       ", 0     ; a name's column: 7 characters
MIXER_NAME_COLS     equ 7

        section .text

; main: mixer, or mixer NAME PERCENT.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        mov bx, si                      ; BX = argv
        cmp cx, 1
        je .show
        cmp cx, 3
        jne .usage
        xor dx, dx                      ; DX = the volume's number: 0 master, 1 pcm, 2 fm
.name:  mov si, [bx + 2]
        mov di, dx
        shl di, 1
        mov di, [mixer_names + di]
        call str_equal_nocase
        jnc .named
        inc dx
        cmp dx, MIXER_NAMES
        jb .name
        jmp .usage
.named: mov si, [bx + 4]
        call str_parse_uint
        jc .usage
        cmp byte [si], 0
        jne .usage
        cmp ax, MIXER_PERCENT
        ja .usage
        mov cx, ax
        call mixer_get                  ; the others stay as they are
        jc .failed
        mov bx, dx
        shl bx, 1
        mov [mixer_bytes + bx], cl
        mov [mixer_bytes + bx + 1], cl
        call mixer_set
        jc .failed
        xor ax, ax
        ret
.show:  call mixer_get
        jc .failed
        call mixer_version
        xor bx, bx                      ; BX = the volume's number
.line:  mov di, bx
        shl di, 1
        mov si, [mixer_names + di]
        call puts
        call str_len_pad
        mov al, [mixer_bytes + di]
        call mixer_percent
        mov al, [mixer_bytes + di + 1]
        call mixer_percent
        call put_newline
        inc bx
        cmp bx, MIXER_NAMES
        jb .line
        xor ax, ax
        ret
.failed:
        mov di, mixer_name
        mov si, mixer_path
        call complain
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, mixer_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; str_len_pad: pad a name just printed to its column.
;   in:  SI = the name
;   out: nothing
str_len_pad:
        push ax
        push si
        xor ax, ax
.count: cmp byte [si], 0
        je .pad
        inc si
        inc ax
        jmp .count
.pad:   mov si, mixer_pad
        add si, ax                      ; the pad, less the name's length
        call puts
        pop si
        pop ax
        ret

; mixer_percent: print a volume: right-aligned in its column, and "%".
;   in:  AL = the volume (0-100)
;   out: nothing
mixer_percent:
        push ax
        push cx
        push dx
        xor ah, ah
        xor dx, dx
        mov cx, MIXER_FIELD
        call put_udec32
        mov al, '%'
        call putchar
        pop dx
        pop cx
        pop ax
        ret

; mixer_version: print the card's DSP version, "Sound Blaster DSP 4.05", asked of /dev/dsp; nothing when the device
; is busy playing for another program.
;   in:  nothing
;   out: nothing
mixer_version:
        push ax
        push bx
        push cx
        push dx
        push si
        call pcm_open
        jc .done
        mov bx, [pcm_fd]
        mov cx, SNDCTL_DSP_VERSION
        call ioctl                      ; AX = major * 256 + minor
        push ax
        call close
        mov word [pcm_fd], -1
        mov si, mixer_dsp
        call puts
        pop bx                          ; BH = major, BL = minor
        mov al, bh
        xor ah, ah
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, '.'
        call putchar
        mov al, bl
        cmp al, 10
        jae .minor
        push ax
        mov al, '0'                     ; two digits: 4.05
        call putchar
        pop ax
.minor: xor ah, ah
        call put_udec32
        call put_newline
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

%include "user/libc/libc_shared.inc"
