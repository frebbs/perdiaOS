; user/libsnd/system.inc: libsnd's system sounds as sampled sounds on the sound card, with the speaker as the fallback.
;
; Job: snd_system (user/libsnd/snd.inc) plays a system sound (SND_BEEP, SND_ERROR, SND_NOTIFY) as tones on the
; speaker. Decided 2026-12-10: where the machine has a sound card the system sounds are sampled sounds instead,
; the files /usr/share/sounds/system/beep.wav, error.wav and notify.wav (made by tools/mksound.py), played through
; /dev/dsp (user/libsnd/pcm.inc). snd_system_sample tries that and, when the card is missing or busy or the file is
; not there, plays snd_system's tones. /etc/sound.conf can ask for the tones always: a line "system tones" ("system
; samples", the default, takes the card when there is one). The bell of a terminal (BEL, ASCII 7) is the kernel's
; speaker tone and is not changed by this.
; A program includes this file after user/libsnd/snd.inc and user/libsnd/pcm.inc. It calls: open, close, read.

SND_CONF_SIZE       equ 512             ; the most of /etc/sound.conf that is read
SND_SAMPLE_BUFFER   equ 4096            ; the system sounds' files are smaller than this

        section .rodata
snd_conf_path       db "/etc/sound.conf", 0
snd_conf_key        db "system", 0
snd_conf_tones      db "tones", 0
snd_sample_dir      db "/usr/share/sounds/system/", 0
snd_sample_names    dw snd_sample_beep, snd_sample_error, snd_sample_notify
snd_sample_beep     db "beep.wav", 0
snd_sample_error    db "error.wav", 0
snd_sample_notify   db "notify.wav", 0

        section .bss
snd_conf_text       resb SND_CONF_SIZE + 1
snd_sample_path     resb 48
snd_sample_data     resb SND_SAMPLE_BUFFER

        section .text

; snd_system_sample: play a system sound on the card when the machine has one and /etc/sound.conf allows it, else
; as tones on the speaker; wait until it is over.
;   in:  AL = the sound (SND_BEEP, SND_ERROR, SND_NOTIFY; another number is SND_BEEP)
;   out: CF clear; or CF set and AX = -errno
snd_system_sample:
        push ax
        call snd_conf_wants_tones
        jc .tones
        call snd_sample_play
        jnc .done
        cmp ax, -EINTR
        je .interrupted                 ; Ctrl+C: not played again as tones
.tones: pop ax
        jmp snd_system
.done:  pop ax
        clc
        ret
.interrupted:
        add sp, 2
        stc
        ret

; snd_sample_play: play the sound's file through /dev/dsp.
;   in:  the sound's number on the stack's top (as snd_system_sample pushed AX)
;   out: CF clear; or CF set and AX = -errno (-ENODEV: no card; -ENOENT: no file; -EBUSY ...)
snd_sample_play:
        push bp
        mov bp, sp
        push bx
        push cx
        push dx
        push si
        push di
        mov bl, [bp + 4]                ; AL as it was pushed
        cmp bl, SND_SOUNDS
        jb .known
        xor bl, bl
.known: xor bh, bh
        shl bx, 1
        mov si, snd_sample_dir          ; the path: the directory, then the file's name
        mov di, snd_sample_path
        mov cx, 30
        call str_copy
        add di, cx
        mov si, [snd_sample_names + bx]
        mov cx, 16
        call str_copy
        mov bx, snd_sample_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .out
        mov bx, ax
        mov si, snd_sample_data
        mov cx, SND_SAMPLE_BUFFER
        call pcm_play_wav
        pushf
        push ax
        call close
        pop ax
        popf
.out:   pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop bp
        ret

; snd_conf_wants_tones: does /etc/sound.conf say "system tones"?
;   in:  nothing
;   out: CF set when it does; CF clear when it says anything else or cannot be read
snd_conf_wants_tones:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, snd_conf_path
        xor cx, cx
        call open
        jc .no
        mov bx, ax
        mov cx, snd_conf_text
        mov dx, SND_CONF_SIZE
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .no
        mov si, snd_conf_text
        add si, ax
        mov byte [si], 0
        mov si, snd_conf_text
.line:  call str_skip_spaces
        mov di, snd_conf_key
        call snd_conf_word              ; "system" at the line's start?
        jc .next
        call str_skip_spaces
        mov di, snd_conf_tones
        call snd_conf_word
        jnc .yes
.next:  lodsb                           ; to the line's end
        test al, al
        jz .no
        cmp al, 10
        jne .next
        jmp .line
.yes:   stc
        jmp .done
.no:    clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; snd_conf_word: is a word at SI, followed by a space, a line's end or the end of the text?
;   in:  SI = the text, DI = the word (zero-terminated)
;   out: CF clear and SI after the word; or CF set (SI unchanged)
snd_conf_word:
        push ax
        push si
        push di
.next:  mov al, [di]
        test al, al
        jz .ends
        cmp al, [si]
        jne .no
        inc si
        inc di
        jmp .next
.ends:  mov al, [si]
        test al, al
        jz .yes
        cmp al, ' '
        je .yes
        cmp al, 10
        je .yes
        cmp al, 13
        je .yes
.no:    pop di
        pop si
        pop ax
        stc
        ret
.yes:   pop di
        add sp, 2                       ; (SI stays after the word)
        pop ax
        clc
        ret
