; user/bin/play.asm: /bin/play: play tunes and sampled sounds.
;
; Job: play each file named (docs/SOUND.md):
;   - a TUNE, a text file of notes (user/libsnd/tune.inc has the format; /usr/share/sounds holds some): on the FM
;     chip when the machine has one, else on the PC speaker; "-s" asks for the speaker in any case;
;   - a .WAV file of PCM (a file that starts with "RIFF"): through the sound card (/dev/dsp): 8-bit mono up to
;     22050 Hz on any Sound Blaster, and 16-bit, stereo and up to 44100 Hz on a Sound Blaster 16; with no card it
;     fails with "No such device", as sampled sound has no fallback. A file of up to PLAY_BUFFER_SIZE bytes is
;     read whole first, so the floppy's speed does not matter; a longer one is played a bufferful at a time.
; It returns when the last sound is over. Ctrl+C stops it: the kernel ends the speaker's tone by itself, releases
; the FM chip's keys and stops the card when the program's files are closed.
;   play [-s | -n] FILE...
; "-n" plays nothing: each tune is read and its first mistake reported, as a way to check a tune being written (a
; .wav file is then passed over).
; The exit status is 1 when a file cannot be read or played, or the arguments are wrong.

PLAY_TUNE_MAX       equ 4096            ; the largest tune
PLAY_BUFFER_SIZE    equ 32768           ; a .wav file up to this size is read whole before it plays
PLAY_MAGIC_SIZE     equ 4               ; "RIFF"
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, nanosleep, puts, putchar, put_newline, complain
        IMPORT_LIBC str_parse_uint, char_lower, math_div32, math_mul32
%include "user/libsnd/snd.inc"
%include "user/libsnd/fm.inc"
%include "user/libsnd/pcm.inc"
%include "user/libsnd/tune.inc"

        section .rodata
play_name           db "play", 0
play_usage          db "play: usage: play [-s | -n] FILE... (tunes or .wav files; -s: on the speaker; -n: only check)", 13, 10, 0
play_bad_note       db "bad note", 0
play_bad_wav        db "not a .wav file this machine's sound card plays (PCM, 8 or 16 bits)", 13, 10, 0
play_wav_magic      db "RIFF"

        section .bss
play_flags          resb 1              ; tune_play's flags (TUNE_SPEAKER after -s)
play_status         resb 1              ; the exit status so far
play_fd             resw 1
play_path           resw 1              ; the file being played
play_tune:                              ; a tune's text is read into the start of the same buffer
play_buffer         resb PLAY_BUFFER_SIZE

        section .text

; main: play [-s] FILE...
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        add si, 2                       ; past argv[0]
        mov bx, [si]
        test bx, bx
        jz .usage
        mov al, TUNE_SPEAKER
        cmp word [bx], '-s'
        je .option
        mov al, TUNE_CHECK
        cmp word [bx], '-n'
        jne .files
.option:
        cmp byte [bx + 2], 0
        jne .files
        mov [play_flags], al
        add si, 2
        cmp word [si], 0
        je .usage
.files: mov bx, [si]
        test bx, bx
        jz .done
        push si
        call play_file
        pop si
        add si, 2
        jmp .files
.done:  mov al, [play_status]
        xor ah, ah
        ret
.usage: mov si, play_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; play_file: play one file, a tune or a .wav; a failure is reported and remembered in play_status.
;   in:  BX = its path
;   out: nothing
play_file:
        mov [play_path], bx
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov [play_fd], ax
        mov bx, ax
        mov cx, play_tune
        mov dx, PLAY_MAGIC_SIZE
        call read
        jc .close_failed
        mov di, ax                      ; DI = the bytes read so far
        cmp ax, PLAY_MAGIC_SIZE
        jb .tune
        mov ax, [play_tune]
        cmp ax, [play_wav_magic]
        jne .tune
        mov ax, [play_tune + 2]
        cmp ax, [play_wav_magic + 2]
        jne .tune
        mov bx, [play_fd]               ; a .wav: from its start again
        call close
        test byte [play_flags], TUNE_CHECK
        jnz .done
        mov bx, [play_path]
        xor cx, cx
        call open
        jc .failed
        mov [play_fd], ax
        mov bx, ax
        mov si, play_buffer
        mov cx, PLAY_BUFFER_SIZE
        call pcm_play_wav
        pushf
        push ax
        mov bx, [play_fd]
        call close
        pop ax
        popf
        jnc .done
        cmp ax, -EINVAL
        jne .failed
        mov si, play_bad_wav
        jmp .explain
.tune:  mov cx, play_tune
        add cx, di
        mov dx, PLAY_TUNE_MAX
        sub dx, di
        jz .too_big
        mov bx, [play_fd]
        call read
        jc .close_failed
        add di, ax
        test ax, ax
        jnz .tune
        mov bx, [play_fd]
        call close
        mov si, play_tune
        mov cx, di
        mov al, [play_flags]
        call tune_play
        jnc .done
        cmp ax, -EINVAL
        jne .failed
        push si                         ; "play: FILE: bad note: WORD"
        call play_prefix
        mov si, play_bad_note
        call puts
        call play_separator
        pop si
        call puts
        call put_newline
        jmp .bad
.too_big:
        mov ax, -EFBIG
.close_failed:
        push ax
        mov bx, [play_fd]
        call close
        pop ax
.failed:
        cmp ax, -EINTR
        je .bad                         ; Ctrl+C: nothing to say
        mov di, play_name
        mov si, [play_path]
        call complain
.bad:   mov byte [play_status], EXIT_FAILURE
.done:  ret
.explain:
        push si
        call play_prefix
        pop si
        call puts
        jmp .bad

; play_prefix: print "play: FILE: ", the start of a complaint about the file being played.
;   in:  nothing
;   out: nothing
play_prefix:
        push si
        mov si, play_name
        call puts
        call play_separator
        mov si, [play_path]
        call puts
        call play_separator
        pop si
        ret

; play_separator: print ": ", between the parts of a complaint.
;   in:  nothing
;   out: nothing
play_separator:
        push ax
        mov al, ':'
        call putchar
        mov al, ' '
        call putchar
        pop ax
        ret

%include "user/libc/libc_shared.inc"
