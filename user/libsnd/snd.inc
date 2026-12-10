; user/libsnd/snd.inc: libsnd's tones: the PC speaker, notes as tones, waiting, and the system sounds.
;
; Job: the part of libsnd (docs/SOUND.md) every machine can play: one square-wave tone at a time on the speaker.
; The kernel sounds a tone when a terminal is asked to (ioctl KDMKTONE, kernel/syscall/snd_format.inc) and ends it
; by itself, so these routines never hold the CPU: snd_tone returns at once, and a program that wants its tones one
; after another sleeps between them (snd_wait, snd_beep).
;   snd_tone    a tone of a frequency (Hz) and a length (ms), started now
;   snd_note    the same for a NOTE, numbered as MIDI numbers them: 60 is middle C (C4), 69 the A above it (A4,
;               440 Hz), one more is a semitone up
;   snd_wait    sleep for a time in milliseconds
;   snd_beep    snd_tone, then snd_wait for the same time
;   snd_system  a system sound by its number (SND_BEEP, SND_ERROR, SND_NOTIFY): a tone or two, waited for
; The speaker is reached through the program's controlling terminal, /dev/tty, opened at the first tone.
;
; libsnd is a STATIC library: a program includes the files it needs (this one first: the others use it) after
; user/libc/crt0_shared.inc and before user/libc/libc_shared.inc, as user/libapp is included, and imports from the
; C library what they call. This file calls: open, ioctl, nanosleep, math_div32, math_mul32. (Decided 2026-12-07:
; not a shared /lib/libsnd.so: the library table's four entries were taken. It has eight since 2026-12-10, so it
; could become one.)

%include "kernel/syscall/snd_format.inc"

SND_BEEP            equ 0               ; snd_system's sounds: a plain beep,
SND_ERROR           equ 1               ;   something failed (two low tones),
SND_NOTIFY          equ 2               ;   something wants attention (two rising tones)
SND_SOUNDS          equ 3
SND_HZ_MIN          equ 19              ; the lowest tone: below it the timer's divisor would not fit 16 bits
SND_NOTE_LOWEST     equ 24              ; C1, the lowest note the divisor table reaches; lower ones sound in its octave
SND_NOTES_OCTAVE    equ 12
SND_MSEC_PER_SEC    equ 1000
SND_NSEC_PER_MSEC_K equ 1000            ; a millisecond is 1000 * 1000 ns: multiplied in two steps of 16 bits

        section .rodata
snd_tty_path        db "/dev/tty", 0
; The timer's divisors for the twelve notes from C1 (32.70 Hz) to B1: 1 193 182 / frequency. A note n octaves higher
; has the divisor shifted right n times.
snd_divisors        dw 36485, 34437, 32505, 30680, 28958, 27333, 25799, 24351, 22984, 21694, 20477, 19327
; The system sounds: for each, pairs of (Hz, ms), ended by a 0.
snd_sound_beep      dw 750, 120, 0
snd_sound_error     dw 220, 150, 165, 250, 0
snd_sound_notify    dw 880, 80, 1320, 140, 0
snd_sounds          dw snd_sound_beep, snd_sound_error, snd_sound_notify

        section .data
snd_tty             dw -1               ; the terminal's descriptor, once opened

        section .bss
snd_time            resb timespec_t_size

        section .text

; snd_tone: start a tone on the speaker; it ends by itself. The tone sounding, if any, stops.
;   in:  AX = its frequency in Hz (0: silence), CX = its length in milliseconds
;   out: CF clear; or CF set and AX = -errno (the terminal cannot be opened)
snd_tone:
        push bx
        push cx
        push dx
        test ax, ax
        jz .have                        ; silence: divisor 0
        cmp ax, SND_HZ_MIN
        jae .divide
        mov ax, SND_HZ_MIN
.divide:
        mov bx, ax
        mov ax, PIT_INPUT_CLOCK & 0xFFFF
        mov dx, PIT_INPUT_CLOCK >> 16
        div bx                          ; AX = the divisor (it fits: the frequency is at least SND_HZ_MIN)
.have:  call snd_tone_divisor           ; (CX is still the length)
        pop dx
        pop cx
        pop bx
        ret

; snd_tone_divisor: start a tone given the timer's divisor.
;   in:  AX = the divisor (the tone is 1 193 182 / AX Hz; 0: silence), CX = its length in milliseconds
;   out: CF clear; or CF set and AX = -errno
snd_tone_divisor:
        push bx
        push cx
        push dx
        push si
        mov dx, ax
        mov si, cx
        cmp word [snd_tty], -1
        jne .open
        mov bx, snd_tty_path
        mov cx, O_RDWR
        call open
        jc .done
        mov [snd_tty], ax
.open:  mov bx, [snd_tty]
        mov cx, KDMKTONE                ; DX = the divisor, SI = the milliseconds
        call ioctl
.done:  pop si
        pop dx
        pop cx
        pop bx
        ret

; snd_note_divisor: the timer's divisor that sounds a note.
;   in:  AL = the note (a MIDI number: 60 is C4)
;   out: AX = the divisor
snd_note_divisor:
        push bx
        push cx
.low:   cmp al, SND_NOTE_LOWEST
        jae .table
        add al, SND_NOTES_OCTAVE
        jmp .low
.table: sub al, SND_NOTE_LOWEST
        xor ah, ah
        mov cl, SND_NOTES_OCTAVE
        div cl                          ; AL = the octaves above C1, AH = the semitone
        mov cl, al
        mov bl, ah
        xor bh, bh
        shl bx, 1
        mov ax, [snd_divisors + bx]
        shr ax, cl
        pop cx
        pop bx
        ret

; snd_note: start a note on the speaker, as snd_tone starts a tone.
;   in:  AL = the note (a MIDI number), CX = its length in milliseconds
;   out: CF clear; or CF set and AX = -errno
snd_note:
        call snd_note_divisor
        jmp snd_tone_divisor

; snd_wait: sleep for a time.
;   in:  CX = the milliseconds
;   out: CF clear; or CF set and AX = -errno (-EINTR: a signal ended the sleep)
snd_wait:
        push bx
        push cx
        push dx
        mov ax, cx
        xor dx, dx
        mov bx, SND_MSEC_PER_SEC
        div bx                          ; AX = the seconds, DX = the milliseconds left
        mov [snd_time + timespec_t.tv_sec], ax
        mov word [snd_time + timespec_t.tv_sec + 2], 0
        mov ax, dx
        mov bx, SND_NSEC_PER_MSEC_K
        mul bx                          ; DX:AX = microseconds
        call math_mul32                 ; DX:AX = nanoseconds
        mov [snd_time + timespec_t.tv_nsec], ax
        mov [snd_time + timespec_t.tv_nsec + 2], dx
        mov bx, snd_time
        xor cx, cx
        call nanosleep
        pop dx
        pop cx
        pop bx
        ret

; snd_beep: sound a tone and wait until it is over.
;   in:  AX = its frequency in Hz (0: silence), CX = its length in milliseconds
;   out: CF clear; or CF set and AX = -errno
snd_beep:
        call snd_tone
        jc .done
        call snd_wait
.done:  ret

; snd_system: play a system sound, and wait until it is over.
;   in:  AL = the sound (SND_BEEP, SND_ERROR, SND_NOTIFY; another number is SND_BEEP)
;   out: CF clear; or CF set and AX = -errno
snd_system:
        push bx
        push cx
        push si
        cmp al, SND_SOUNDS
        jb .known
        xor al, al
.known: mov bl, al
        xor bh, bh
        shl bx, 1
        mov si, [snd_sounds + bx]
.next:  lodsw                           ; AX = the tone
        test ax, ax
        jz .done                        ; (CF is clear)
        mov cx, [si]
        add si, 2
        call snd_beep
        jnc .next
.done:  pop si
        pop cx
        pop bx
        ret
