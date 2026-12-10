; user/libsnd/fm.inc: libsnd's FM music: the OPL2 chip's notes and instruments, through /dev/dmfm0.
;
; Job: turn "channel 2 plays A4 as a flute" into the FM chip's registers (docs/SOUND.md; the chip and its ports are
; described in kernel/drivers/sb16.inc). The kernel's device only writes registers: fm_reg sends it a pair of bytes.
;
; THE CHIP in short: nine CHANNELS, each one note at a time, each made of two OPERATORS: sine-wave oscillators with
; an envelope (how fast the sound rises, falls to its held level, and dies away). In FM the first operator (the
; MODULATOR) bends the pitch of the second (the CARRIER) many times a second, which is what gives the sound its
; colour; a channel may instead add the two (additive: an organ). An INSTRUMENT (a "patch") is eleven register
; values: five for each operator and one for the channel:
;   20h + op   tremolo, vibrato, "hold while the key is down" (bit 5), and the frequency multiple (bits 0-3)
;   40h + op   how loud: bits 0-5 the level, 0 the loudest; bits 6-7 make high notes quieter
;   60h + op   attack (bits 4-7) and decay (bits 0-3) rates: 15 the fastest
;   80h + op   sustain level (bits 4-7: 0 the loudest) and release rate (bits 0-3)
;   E0h + op   the wave's shape: 0 a sine (the others need register 01h's bit 5, which fm_open sets)
;   C0h + ch   feedback of the modulator on itself (bits 1-3) and FM (bit 0 clear) or additive (bit 0 set)
; "op" is the operator's place: for channel 0-8 the modulator's is fm_operators[channel], the carrier's 3 more.
; A NOTE's pitch is an F-NUMBER (10 bits) and a BLOCK (an octave, 3 bits): the frequency is
; F-number * 49716 / 2^(20 - block) Hz. Register A0h + ch takes the F-number's low 8 bits; B0h + ch its top 2 bits,
; the block (bits 2-4) and KEY ON (bit 5): setting it starts the note, clearing it lets the note die away.
;
; A program includes this file after user/libsnd/snd.inc. It calls: open, close, write.
; On a machine with no FM chip fm_open gives -ENODEV, and the program plays on the speaker instead (snd.inc), as
; user/libsnd/tune.inc does.

FM_CHANNELS         equ 9
FM_PATCH_SIZE       equ 11
FM_REG_TEST         equ 0x01            ; bit 5: the operators may use other waves than the sine
FM_WAVE_ENABLE      equ 0x20
FM_REG_MODE         equ 0x08
FM_REG_OP_FLAGS     equ 0x20            ; the operators' registers (the table above)
FM_REG_OP_LEVEL     equ 0x40
FM_REG_OP_ATTACK    equ 0x60
FM_REG_OP_SUSTAIN   equ 0x80
FM_REG_OP_WAVE      equ 0xE0
FM_REG_FNUM         equ 0xA0            ; the channels' registers
FM_REG_KEY          equ 0xB0
FM_REG_CONNECT      equ 0xC0
FM_REG_RHYTHM       equ 0xBD
FM_KEY_ON           equ 0x20
FM_CARRIER          equ 3               ; a channel's carrier is this many operators after its modulator
FM_NOTE_MIN         equ 12              ; C0: block 0
FM_NOTE_MAX         equ 107             ; B7: block 7, the chip's last
FM_PIANO            equ 0               ; the instruments of fm_patches
FM_ORGAN            equ 1
FM_FLUTE            equ 2
FM_BELL             equ 3
FM_LEAD             equ 4
FM_PATCHES          equ 5

        section .rodata
fm_path             db "/dev/dmfm0", 0
fm_operators        db 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12    ; each channel's modulator
; The F-numbers of the twelve notes of block 4 (C4, 261.63 Hz, to B4): frequency * 2^16 / 49716.
fm_fnumbers         dw 345, 365, 387, 410, 435, 460, 488, 517, 547, 580, 615, 651
; The order the operators' five registers are written in.
fm_op_registers     db FM_REG_OP_FLAGS, FM_REG_OP_LEVEL, FM_REG_OP_ATTACK, FM_REG_OP_SUSTAIN, FM_REG_OP_WAVE
; The instruments: the modulator's five values, the carrier's five, the channel's one.
fm_patches:
        db 0x01, 0x1C, 0xF2, 0x54, 0x00,  0x01, 0x00, 0xF3, 0x76, 0x00,  0x06   ; piano: struck, dying away
        db 0x22, 0x18, 0xF5, 0x05, 0x00,  0x21, 0x00, 0xF5, 0x07, 0x00,  0x01   ; organ: held, two pipes added
        db 0x21, 0x28, 0x75, 0x05, 0x00,  0x21, 0x00, 0x65, 0x07, 0x00,  0x02   ; flute: a soft start, nearly a sine
        db 0x07, 0x20, 0xF4, 0x35, 0x00,  0x01, 0x00, 0xF3, 0x35, 0x00,  0x04   ; bell: a high overtone, a long ring
        db 0x21, 0x10, 0xF0, 0x0F, 0x00,  0x21, 0x00, 0xF0, 0x0A, 0x00,  0x0E   ; lead: bright and buzzing, held

        section .data
fm_fd               dw -1               ; /dev/dmfm0's descriptor while it is open

        section .bss
fm_keys             resb FM_CHANNELS    ; each channel's register B0h as last written (its block and F-number's top)

        section .text

; fm_open: open the FM chip and put it in a known state: every key up, other waves allowed, no rhythm mode.
;   in:  nothing
;   out: CF clear; or CF set and AX = -errno (-ENODEV: the machine has no FM chip)
fm_open:
        push bx
        push cx
        mov bx, fm_path
        mov cx, O_RDWR
        call open
        jc .done
        mov [fm_fd], ax
        mov ax, FM_WAVE_ENABLE << 8 | FM_REG_TEST
        call fm_reg
        mov ax, FM_REG_MODE
        call fm_reg
        mov ax, FM_REG_RHYTHM
        call fm_reg
        mov cx, FM_CHANNELS
        mov ax, FM_REG_KEY
.key:   call fm_reg
        inc al
        loop .key
        clc
.done:  pop cx
        pop bx
        ret

; fm_close: close the FM chip (the kernel releases every key).
;   in:  nothing
;   out: nothing
fm_close:
        push ax
        push bx
        mov bx, [fm_fd]
        cmp bx, -1
        je .done
        call close
        mov word [fm_fd], -1
.done:  pop bx
        pop ax
        ret

; fm_reg: write one register of the chip.
;   in:  AL = the register, AH = the value
;   out: CF set when the write failed
fm_reg:
        push bx
        push cx
        push dx
        push ax                         ; the pair, on the stack: the register first (SS = DS in a program)
        mov cx, sp
        mov dx, 2
        mov bx, [fm_fd]
        call write
        pop ax
        pop dx
        pop cx
        pop bx
        ret

; fm_program: give a channel an instrument.
;   in:  AL = the channel (0-8), AH = the instrument (FM_PIANO ...; one past the last is FM_PIANO)
;   out: nothing
fm_program:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov dl, al                      ; DL = the channel
        cmp ah, FM_PATCHES
        jb .known
        xor ah, ah
.known: mov al, FM_PATCH_SIZE
        mul ah
        mov si, ax
        add si, fm_patches              ; SI = the instrument's values
        mov bl, dl
        xor bh, bh
        mov dh, [fm_operators + bx]     ; DH = the modulator's place
        mov cx, 2                       ; the modulator, then the carrier
.operator:
        mov di, fm_op_registers
.value: mov al, [di]
        add al, dh
        mov ah, [si]
        call fm_reg
        inc si
        inc di
        cmp di, fm_op_registers + 5
        jb .value
        add dh, FM_CARRIER
        loop .operator
        mov al, FM_REG_CONNECT
        add al, dl
        mov ah, [si]
        call fm_reg
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; fm_note_on: start a note on a channel (the one it played stops).
;   in:  AL = the channel (0-8), AH = the note (a MIDI number: 60 is C4; kept between C0 and B7 by octaves)
;   out: nothing
fm_note_on:
        push ax
        push bx
        push cx
        push dx
        mov dl, al                      ; DL = the channel
        call fm_note_off                ; the key must go up before it can go down again
        mov al, ah
.low:   cmp al, FM_NOTE_MIN
        jae .high
        add al, SND_NOTES_OCTAVE
        jmp .low
.high:  cmp al, FM_NOTE_MAX
        jbe .pitch
        sub al, SND_NOTES_OCTAVE
        jmp .high
.pitch: sub al, FM_NOTE_MIN
        xor ah, ah
        mov cl, SND_NOTES_OCTAVE
        div cl                          ; AL = the block, AH = the semitone
        mov dh, al                      ; DH = the block
        mov bl, ah
        xor bh, bh
        shl bx, 1
        mov cx, [fm_fnumbers + bx]      ; CX = the F-number
        mov al, FM_REG_FNUM
        add al, dl
        mov ah, cl
        call fm_reg
        shl dh, 1
        shl dh, 1
        or dh, ch                       ; the block, and the F-number's top two bits
        mov bl, dl
        xor bh, bh
        mov [fm_keys + bx], dh
        mov ah, dh
        or ah, FM_KEY_ON
        mov al, FM_REG_KEY
        add al, dl
        call fm_reg
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; fm_note_off: release a channel's key: its note dies away at its instrument's release rate.
;   in:  AL = the channel (0-8)
;   out: nothing
fm_note_off:
        push ax
        push bx
        mov bl, al
        xor bh, bh
        mov ah, [fm_keys + bx]
        add al, FM_REG_KEY
        call fm_reg
        pop bx
        pop ax
        ret
