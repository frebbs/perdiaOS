; user/libsnd/tune.inc: libsnd's tunes: a melody written as text, played on the FM chip or on the speaker.
;
; Job: play a TUNE (docs/SOUND.md has the format in full): words separated by spaces or new lines, each a note, a
; rest or a setting; "#" starts a comment that runs to the end of its line.
;   c4/4      a NOTE: its letter (a-g), then "#" (sharp) or "b" (flat) if any, its octave (c4 is middle C; left
;             out: the octave set) and "/" with its length as a fraction of a whole note (/4 a quarter note; left
;             out: the length set); a "." at the end makes it half as long again
;   c4+e4+g4/2   a CHORD: up to TUNE_VOICES notes joined by "+". The FM chip plays them together; the speaker,
;             which has one voice, plays the first
;   r/8       a REST: silence for that length
;   tempo=120    quarter notes a minute (TUNE_TEMPO_MIN to TUNE_TEMPO_MAX; 120 at the start)
;   octave=4     the octave of notes written without one (0-8)
;   length=4     the length of notes written without one (1-64)
;   voice=piano  the FM instrument: piano, organ, flute, bell or lead (user/libsnd/fm.inc); the speaker ignores it
; Each note sounds for seven eighths of its time and is silent for the last eighth, so two notes of the same pitch
; are heard as two. With TUNE_CHECK the tune is only read, to find its mistakes. tune_play opens the FM chip; when the machine has none (or the caller asks for the speaker) the
; tune is played on the speaker (user/libsnd/snd.inc). It returns when the tune is over.
;
; A program includes this file after user/libsnd/snd.inc and user/libsnd/fm.inc. It calls: str_parse_uint,
; math_div32 (and what those two files call).

TUNE_SPEAKER        equ 0x01            ; tune_play's flags: the speaker, even when there is an FM chip;
TUNE_CHECK          equ 0x02            ;   read the tune and report its mistakes, but play nothing
TUNE_VOICES         equ 3               ; notes in a chord
TUNE_WORD_MAX       equ 31              ; a word's longest
TUNE_TEMPO_MIN      equ 30
TUNE_TEMPO_MAX      equ 600
TUNE_TEMPO_START    equ 120
TUNE_OCTAVE_START   equ 4
TUNE_OCTAVE_MAX     equ 8
TUNE_LENGTH_START   equ 4
TUNE_LENGTH_MAX     equ 64
TUNE_WHOLE_MS       equ 240000          ; a whole note's milliseconds at tempo 1: four quarters of a minute
TUNE_GAP_SHIFT      equ 3               ; the silent part of a note: its time shifted right this far (an eighth)
TUNE_REST           equ 0xFF            ; a "note" that is a rest
TUNE_TAB            equ 9
TUNE_LF             equ 10
TUNE_CR             equ 13

        section .rodata
; The semitone above C of each note letter, from "a" to "g".
tune_semitones      db 9, 11, 0, 2, 4, 5, 7
; The settings: each name with its "=", then the routine that takes its value.
tune_set_tempo      db "tempo=", 0
tune_set_octave     db "octave=", 0
tune_set_length     db "length=", 0
tune_set_voice      db "voice=", 0
tune_settings       dw tune_set_tempo, tune_tempo, tune_set_octave, tune_octave_set
                    dw tune_set_length, tune_length_set, tune_set_voice, tune_voice
tune_settings_end:
; The instruments' names, in fm_patches' order.
tune_voice_names    db "piano", 0, "organ", 0, "flute", 0, "bell", 0, "lead", 0, 0

        section .bss
tune_end            resw 1              ; the end of the text
tune_whole          resw 1              ; a whole note's milliseconds at the tempo set
tune_octave         resb 1
tune_length         resb 1
tune_fm             resb 1              ; 1 while the tune plays on the FM chip
tune_flags          resb 1              ; tune_play's flags
tune_count          resb 1              ; the notes of the chord being read
tune_notes          resb TUNE_VOICES
tune_word           resb TUNE_WORD_MAX + 1

        section .text

; tune_play: play a tune from its text, and return when it is over.
;   in:  SI = the text, CX = its length in bytes, AL = flags (TUNE_SPEAKER, TUNE_CHECK, or 0)
;   out: CF clear; or CF set and AX = -errno: -EINVAL for a word that is no note, rest or setting (SI = the word,
;        zero-terminated, in lower case), -EINTR when a signal ended a wait
tune_play:
        push bx
        push cx
        push dx
        push di
        add cx, si
        mov [tune_end], cx
        mov byte [tune_octave], TUNE_OCTAVE_START
        mov byte [tune_length], TUNE_LENGTH_START
        mov byte [tune_fm], 0
        mov [tune_flags], al
        push ax
        mov ax, TUNE_TEMPO_START
        call tune_set_whole
        pop ax
        test al, TUNE_SPEAKER | TUNE_CHECK
        jnz .next
        call fm_open
        jc .next                        ; no FM chip: the speaker
        mov byte [tune_fm], 1
        xor ah, ah                      ; the piano, until a voice= says otherwise
        call tune_program
.next:  call tune_read_word             ; tune_word; CF set at the text's end
        jc .over
        push si
        call tune_do_word
        pop si
        jnc .next
        mov si, tune_word
        stc
        jmp .close
.over:  clc
.close: call tune_finish
        pop di
        pop dx
        pop cx
        pop bx
        ret

; tune_finish: close the FM chip if the tune used it.
;   in:  nothing
;   out: nothing; every register and the flags kept
tune_finish:
        pushf
        cmp byte [tune_fm], 0
        je .done
        call fm_close
.done:  popf
        ret

; tune_set_whole: work out a whole note's time from a tempo.
;   in:  AX = the tempo, in quarter notes a minute (TUNE_TEMPO_MIN or more)
;   out: nothing
tune_set_whole:
        push ax
        push bx
        push cx
        push dx
        mov bx, ax
        mov ax, TUNE_WHOLE_MS & 0xFFFF
        mov dx, TUNE_WHOLE_MS >> 16
        div bx                          ; (the quotient fits: the tempo is over 3)
        mov [tune_whole], ax
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; tune_program: give the chord's channels an instrument.
;   in:  AH = the instrument (FM_PIANO ...)
;   out: nothing
tune_program:
        push ax
        xor al, al
.next:  call fm_program
        inc al
        cmp al, TUNE_VOICES
        jb .next
        pop ax
        ret

; tune_read_word: the text's next word, copied in lower case into tune_word; comments are passed over.
;   in:  SI = where to read on
;   out: CF clear, tune_word = the word (cut at TUNE_WORD_MAX) and SI past it; or CF set at the text's end
tune_read_word:
        push ax
        push di
.skip:  cmp si, [tune_end]
        jae .end
        lodsb
        call tune_is_space
        je .skip
        cmp al, '#'
        jne .word
.comment:
        cmp si, [tune_end]
        jae .end
        lodsb
        cmp al, TUNE_LF
        jne .comment
        jmp .skip
.word:  mov di, tune_word
.copy:  cmp di, tune_word + TUNE_WORD_MAX
        jae .full
        call char_lower
        mov [di], al
        inc di
.full:  cmp si, [tune_end]
        jae .ended
        lodsb
        call tune_is_space
        jne .copy
.ended: mov byte [di], 0
        clc
        jmp .done
.end:   stc
.done:  pop di
        pop ax
        ret

; tune_is_space: is a character one that separates words (a space, a tab, a line's end, a zero)?
;   in:  AL = the character
;   out: ZF set when it is
tune_is_space:
        cmp al, ' '
        je .done
        cmp al, TUNE_TAB
        je .done
        cmp al, TUNE_LF
        je .done
        cmp al, TUNE_CR
        je .done
        test al, al
.done:  ret

; tune_do_word: act on tune_word: a setting, or a note, chord or rest, which is played.
;   in:  tune_word
;   out: CF clear; or CF set and AX = -EINVAL (not understood) or -EINTR
tune_do_word:
        mov bx, tune_settings
.setting:
        mov si, tune_word
        mov di, [bx]
.match: mov al, [di]
        test al, al
        jz .set                         ; the whole name and its "=" matched: SI = the value
        cmp al, [si]
        jne .other
        inc si
        inc di
        jmp .match
.other: add bx, 4
        cmp bx, tune_settings_end
        jb .setting
        jmp tune_chord
.set:   jmp [bx + 2]

; tune_bad: a word that is not understood.
;   in:  nothing
;   out: CF set and AX = -EINVAL
tune_bad:
        mov ax, -EINVAL
        stc
        ret

; tune_number: a setting's value: a whole number that ends the word, within a range.
;   in:  SI = the value's text, BX = the least allowed, CX = the most
;   out: CF clear and AX = the number; or CF set
tune_number:
        call str_parse_uint
        jc .done
        cmp byte [si], 0
        jne .bad
        cmp ax, bx
        jb .bad
        cmp ax, cx
        ja .bad
        clc
        ret
.bad:   stc
.done:  ret

; tune_tempo: the setting tempo=N.
;   in:  SI = the value's text
;   out: CF clear; or CF set and AX = -EINVAL
tune_tempo:
        mov bx, TUNE_TEMPO_MIN
        mov cx, TUNE_TEMPO_MAX
        call tune_number
        jc tune_bad
        call tune_set_whole
        clc
        ret

; tune_octave_set: the setting octave=N.
;   in:  SI = the value's text
;   out: CF clear; or CF set and AX = -EINVAL
tune_octave_set:
        xor bx, bx
        mov cx, TUNE_OCTAVE_MAX
        call tune_number
        jc tune_bad
        mov [tune_octave], al
        ret

; tune_length_set: the setting length=N.
;   in:  SI = the value's text
;   out: CF clear; or CF set and AX = -EINVAL
tune_length_set:
        mov bx, 1
        mov cx, TUNE_LENGTH_MAX
        call tune_number
        jc tune_bad
        mov [tune_length], al
        ret

; tune_voice: the setting voice=NAME: the FM instrument of the notes that follow.
;   in:  SI = the value's text
;   out: CF clear; or CF set and AX = -EINVAL (no such instrument)
tune_voice:
        mov di, tune_voice_names
        xor ah, ah                      ; AH = the instrument's number
.name:  cmp byte [di], 0
        je tune_bad                     ; the list's end
        push si
.char:  mov al, [di]
        cmp al, [si]
        jne .differ
        inc si
        inc di
        test al, al
        jnz .char
        pop si                          ; the same to their zeros
        cmp byte [tune_fm], 0
        je .done
        call tune_program
.done:  clc
        ret
.differ:
        pop si
.rest:  cmp byte [di], 0                ; on to the next name
        je .next
        inc di
        jmp .rest
.next:  inc di
        inc ah
        jmp .name

; tune_chord: read tune_word as a note, a chord or a rest with its length, and play it.
;   in:  tune_word
;   out: CF clear; or CF set and AX = -EINVAL or -EINTR
tune_chord:
        mov si, tune_word
        mov byte [tune_count], 0
.note:  lodsb
        cmp al, 'r'
        jne .letter
        cmp byte [tune_count], 0        ; a rest stands alone
        jne .bad
        cmp byte [si], '+'
        je .bad
        mov ah, TUNE_REST
        jmp .keep
.letter:
        sub al, 'a'
        cmp al, 'g' - 'a'
        ja .bad
        mov bx, tune_semitones
        xlat                            ; AL = the semitone above C
        mov ah, al
        cmp byte [si], '#'
        jne .flat
        inc ah
        inc si
        jmp .octave
.flat:  cmp byte [si], 'b'
        jne .octave
        dec ah
        inc si
.octave:
        mov al, [tune_octave]
        mov bl, [si]
        sub bl, '0'
        cmp bl, TUNE_OCTAVE_MAX
        ja .number
        mov al, bl
        inc si
.number:
        inc al                          ; the note's number: 12 * (octave + 1) + the semitone (60 is c4)
        mov bl, SND_NOTES_OCTAVE
        push ax
        mul bl
        pop bx                          ; BH = the semitone
        add al, bh
        mov ah, al
.keep:  mov bl, [tune_count]
        cmp bl, TUNE_VOICES
        jae .bad
        xor bh, bh
        mov [tune_notes + bx], ah
        inc byte [tune_count]
        cmp byte [si], '+'
        jne .length
        inc si
        jmp .note
.length:
        mov al, [tune_length]
        xor ah, ah
        cmp byte [si], '/'
        jne .time
        inc si
        call str_parse_uint             ; AX = the length, SI past it
        jc .bad
        test ax, ax
        jz .bad
        cmp ax, TUNE_LENGTH_MAX
        ja .bad
.time:  mov bx, ax
        mov ax, [tune_whole]
        xor dx, dx
        div bx                          ; AX = the note's milliseconds
        cmp byte [si], '.'
        jne .ended
        inc si
        mov bx, ax
        shr bx, 1
        add ax, bx
.ended: cmp byte [si], 0
        je tune_sound
.bad:   jmp tune_bad

; tune_sound: play the chord in tune_notes for a time: sounding for seven eighths of it, silent for the rest.
;   in:  AX = the time in milliseconds, tune_notes and tune_count = the chord (TUNE_REST: silence)
;   out: CF clear; or CF set and AX = -errno (-EINTR)
tune_sound:
        test byte [tune_flags], TUNE_CHECK
        jnz .done                       ; only checking (TEST cleared CF)
        mov cx, ax
        cmp byte [tune_notes], TUNE_REST
        je .wait                        ; a rest: the whole time, silent
        mov dx, ax
        mov cl, TUNE_GAP_SHIFT
        shr dx, cl                      ; DX = the silent part
        mov cx, ax
        sub cx, dx                      ; CX = the sounding part
        cmp byte [tune_fm], 0
        jne .fm
        mov al, [tune_notes]            ; the speaker: one voice; its tone ends by itself after CX ms
        call snd_note
        jc .done
        add cx, dx                      ; the whole time
.wait:  jmp snd_wait
.fm:    xor bx, bx                      ; BX = the channel
.on:    mov al, bl
        mov ah, [tune_notes + bx]
        call fm_note_on
        inc bx
        cmp bl, [tune_count]
        jb .on
        call snd_wait
        pushf
        xor al, al
.off:   call fm_note_off
        inc al
        cmp al, [tune_count]
        jb .off
        popf
        jc .done
        mov cx, dx
        jmp snd_wait
.done:  ret
