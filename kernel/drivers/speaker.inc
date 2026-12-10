; kernel/drivers/speaker.inc: the PC speaker: one square-wave tone at a time.
;
; Job: make the speaker sound a tone, and stop it by itself when the tone's time is up. Every PC has this speaker:
; a small loudspeaker driven by one wire that is either high or low, so all it can play is a square wave.
;   - The 8253/8254 timer's COUNTER 2 (port 42h; kernel/drivers/pit.inc drives counter 0) makes the wave: in mode 3
;     it counts its 1 193 182 Hz clock down from a DIVISOR and flips its output each half count, so its output is a
;     square wave of 1 193 182 / divisor Hz. Command byte B6h (port 43h): counter 2, low byte then high byte, mode
;     3, binary; then the divisor's two bytes.
;   - PORT 61h (the "system control port B", once the 8255's port B) connects it: bit 0 lets counter 2 count (its
;     gate), bit 1 lets its output reach the speaker. Both set: the tone sounds; both clear: silence. The port's other
;     bits belong to other things and are kept as they are.
; A tone with a length ends from the timer's tick (speaker_tick, one of kernel/drivers/pit.inc's tick hooks): the
; kernel never waits for it, and the program that asked for it may have ended. The terminal's bell (the BEL
; character, 7: kernel/console.inc) is such a tone. Programs ask through ioctl on a terminal (speaker_ioctl:
; KIOCSOUND and KDMKTONE, kernel/syscall/snd_format.inc), as on Linux.

PIT_COUNTER2        equ 0x42
PIT_CMD_COUNTER2_MODE3 equ 0xB6         ; counter 2, low byte then high byte, mode 3 (square wave), binary
SPEAKER_PORT        equ 0x61
SPEAKER_ON          equ 0x03            ; bit 0: counter 2's gate; bit 1: its output to the speaker
ASCII_BEL           equ 7
SPEAKER_BELL_HZ     equ 750             ; the bell's tone and length, Linux's console's
SPEAKER_BELL_TICKS  equ HZ / 8          ; 120 ms
MSEC_PER_TICK       equ 1000 / HZ

        section .bss
        alignb 2
speaker_ticks       resw 1              ; the ticks the tone still lasts; 0: no tone, or one with no end set

        section .text

; speaker_init: have the tones' lengths counted by the timer.
;   in:  nothing
;   out: nothing
speaker_init:
        push bx
        mov bx, speaker_tick
        call pit_add_tick_hook
        pop bx
        ret

; speaker_tone: start a tone (the one sounding stops), or silence the speaker.
;   in:  AX = the timer's divisor (the tone is 1 193 182 / AX Hz), or 0 for silence;
;        CX = its length in ticks, or 0 to let it sound until the next call
;   out: nothing
speaker_tone:
        push ax
        pushf
        cli                             ; the tick must not count a tone half set up
        mov [speaker_ticks], cx
        test ax, ax
        jz .off
        push ax
        mov al, PIT_CMD_COUNTER2_MODE3
        out PIT_COMMAND, al
        pop ax
        out PIT_COUNTER2, al
        mov al, ah
        out PIT_COUNTER2, al
        in al, SPEAKER_PORT
        or al, SPEAKER_ON
        jmp .set
.off:   in al, SPEAKER_PORT
        and al, ~SPEAKER_ON
.set:   out SPEAKER_PORT, al
        popf
        pop ax
        ret

; speaker_tick: the timer's tick hook: count the tone's length down, and silence the speaker when it is over.
;   in:  nothing (interrupts off, DS = the kernel's segment)
;   out: nothing; every register kept
speaker_tick:
        cmp word [speaker_ticks], 0
        je .done
        dec word [speaker_ticks]
        jnz .done
        push ax
        push cx
        xor ax, ax
        xor cx, cx
        call speaker_tone
        pop cx
        pop ax
.done:  ret

; speaker_bell: the terminal's bell: a short tone.
;   in:  nothing
;   out: nothing
speaker_bell:
        push ax
        push cx
        mov ax, PIT_INPUT_HZ / SPEAKER_BELL_HZ
        mov cx, SPEAKER_BELL_TICKS
        call speaker_tone
        pop cx
        pop ax
        ret

; speaker_ioctl: the speaker's requests, made on a terminal: KIOCSOUND (a tone until the next request) and KDMKTONE
; (a tone of a given length, rounded up to whole ticks; the call returns at once).
;   in:  CX = the request, DX = the divisor (0: silence), SI = KDMKTONE's length in milliseconds
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (another request)
speaker_ioctl:
        xor ax, ax                      ; KIOCSOUND: no length
        cmp cx, KIOCSOUND
        je .tone
        cmp cx, KDMKTONE
        jne .invalid
        mov ax, si
        test ax, ax
        jnz .length
        xor dx, dx                      ; no time at all: silence
.length:
        add ax, MSEC_PER_TICK - 1
        jnc .ticks
        mov ax, -1                      ; (the longest tone: about 65 seconds)
.ticks: mov cl, MSEC_PER_TICK
        xor ch, ch
        push dx
        xor dx, dx
        div cx
        pop dx
.tone:  mov cx, ax
        mov ax, dx
        call speaker_tone
        xor ax, ax
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
