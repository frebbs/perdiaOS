; user/bin/beep.asm: /bin/beep: sound a tone on the PC speaker.
;
; Job: the smallest sound program (docs/SOUND.md): "beep" sounds the terminal's bell tone, "beep 440 500" a tone of
; 440 Hz for 500 ms, and "beep error" or "beep notify" a system sound (user/libsnd/system.inc: sampled on the sound card when there is one,
; else tones on the speaker). It returns when the
; sound is over, so that "beep 440 200" typed twice gives two tones, not one. The kernel ends each tone from its
; timer (kernel/drivers/speaker.inc), so a beep cut short by Ctrl+C leaves no tone sounding for long.
;   beep [HZ [MS]]     HZ from 20 to 20000 (750 when left out), MS from 1 to 10000 (200 when left out)
;   beep beep | error | notify
; The exit status is 1 when the arguments are wrong or the speaker cannot be reached.

BEEP_HZ             equ 750
BEEP_MS             equ 200
BEEP_HZ_MIN         equ 20
BEEP_HZ_MAX         equ 20000
BEEP_MS_MAX         equ 10000
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, nanosleep, puts, complain, str_parse_uint, str_equal_nocase
        IMPORT_LIBC str_copy, str_skip_spaces, math_div32, math_mul32
%include "user/libsnd/snd.inc"
%include "user/libsnd/pcm.inc"
%include "user/libsnd/system.inc"

        section .rodata
beep_name           db "beep", 0
beep_speaker        db "speaker", 0
beep_usage          db "beep: usage: beep [HZ [MS]] (20-20000 Hz, 1-10000 ms), or beep beep|error|notify", 13, 10, 0
beep_sound_beep     db "beep", 0
beep_sound_error    db "error", 0
beep_sound_notify   db "notify", 0
beep_sounds         dw beep_sound_beep, beep_sound_error, beep_sound_notify

        section .text

; main: beep [HZ [MS]], or beep NAME.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        mov bx, si                      ; BX = argv
        mov ax, BEEP_HZ
        mov dx, BEEP_MS
        cmp cx, 3
        ja .usage
        cmp cx, 2
        jb .sound
        call beep_named                 ; a system sound's name? AL = its number
        jnc .system
        mov si, [bx + 2]
        call beep_number
        jc .usage
        cmp ax, BEEP_HZ_MIN
        jb .usage
        cmp ax, BEEP_HZ_MAX
        ja .usage
        cmp cx, 3
        jb .sound
        push ax
        mov si, [bx + 4]
        call beep_number
        mov dx, ax
        pop ax
        jc .usage
        test dx, dx
        jz .usage
        cmp dx, BEEP_MS_MAX
        ja .usage
.sound: mov cx, dx
        call snd_beep
        jmp .played
.system:
        cmp cx, 2
        jne .usage
        call snd_system_sample          ; (the card's recording, else the speaker's tones)
.played:
        jc .failed
        xor ax, ax
        ret
.failed:
        cmp ax, -EINTR
        je .quiet
        mov di, beep_name
        mov si, beep_speaker
        call complain
.quiet: mov ax, EXIT_FAILURE
        ret
.usage: mov si, beep_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; beep_number: an argument that is a whole number and nothing else.
;   in:  SI = the argument
;   out: CF clear and AX = the number; or CF set
beep_number:
        call str_parse_uint
        jc .done
        cmp byte [si], 0
        je .done                        ; (CF is clear)
        stc
.done:  ret

; beep_named: is the first argument a system sound's name?
;   in:  BX = argv
;   out: CF clear and AL = the sound (SND_BEEP ...); or CF set
beep_named:
        push cx
        push si
        push di
        mov si, [bx + 2]
        xor cx, cx
.next:  mov di, cx
        shl di, 1
        mov di, [beep_sounds + di]
        call str_equal_nocase
        jnc .found
        inc cx
        cmp cx, SND_SOUNDS
        jb .next
        stc
        jmp .done
.found: mov al, cl
.done:  pop di
        pop si
        pop cx
        ret

%include "user/libc/libc_shared.inc"
