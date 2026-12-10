; user/libsnd/pcm.inc: libsnd's sampled sound: /dev/dsp, a .wav file played through it, and the mixer's volumes.
;
; Job: play recorded sound on the sound card (docs/SOUND.md). SAMPLED sound ("PCM") is the height of the sound wave
; measured many times a second; perdiaOS plays what a Sound Blaster 2.0 does: one byte a sample, unsigned (80h is
; silence), one channel, 4000 to 22050 samples a second; and, on a Sound Blaster 16, also two bytes a sample (signed,
; low byte first), two channels (left, then right) and up to 44100 samples a second. A program writes the samples to /dev/dsp and the kernel
; plays them (kernel/fs/snd.inc): the write sleeps while the kernel's ring is full, so a program may write a whole
; sound in one call.
;   pcm_open, pcm_format, pcm_rate, pcm_write, pcm_close   the device: open it, say the samples' kind and rate,
;                  give it samples, and close it once everything written has been played
;   pcm_play_wav   play an open .wav file: a RIFF file whose "fmt " chunk says PCM, 1 or 2 channels, 8 or 16 bits,
;                  and whose "data" chunk holds the samples. Other kinds (24-bit, compressed), and a kind or rate
;                  the machine's card does not play, give -EINVAL.
;   mixer_get, mixer_set   the card's volumes, in percent, through /dev/mixer (its six bytes are 0-255: the card
;                  keeps 32 steps of each, so a volume read back may differ by a few percent from the one set)
; On a machine with no sound card every open gives -ENODEV: sampled sound has no fallback (the speaker plays tones).
; CONVERSION. Decided 2026-12-10: a .wav file of a kind the card does not play (16 bits, or two channels, on a card
; older than the Sound Blaster 16: pcm_format says -EINVAL) is played as 8-bit mono all the same: pcm_play_wav
; converts what it reads before it writes it (pcm_convert): a 16-bit sample keeps its high byte (signed, made
; unsigned by 80h), and the two channels of a frame are averaged. The rate is not changed: a file above 22050 Hz
; still gives -EINVAL on such a card.
;
; A RIFF file is "RIFF", its size (4 bytes), "WAVE", then CHUNKS: a 4-letter name, the chunk's size (4 bytes,
; little-endian), its bytes, and a padding byte when the size is odd.
;
; A program includes this file after user/libsnd/snd.inc. It calls: open, close, read, write, ioctl.

PCM_BUFFER_MIN      equ 512             ; pcm_play_wav's buffer: at least this (the .wav header must fit in it)
WAV_RIFF_SIZE       equ 12              ; "RIFF", a size, "WAVE"
WAV_CHUNK_HEADER    equ 8               ; a chunk's name and size
WAV_FMT_SIZE        equ 16              ; the "fmt " chunk's fields perdiaOS reads:
WAV_FMT_TAG         equ 0               ;   the format (1: PCM)
WAV_FMT_CHANNELS    equ 2
WAV_FMT_RATE        equ 4               ;   samples a second (4 bytes)
WAV_FMT_BITS        equ 14              ;   bits a sample
WAV_TAG_PCM         equ 1
MIXER_PERCENT       equ 100
MIXER_FULL          equ 255
MIXER_STEPS         equ 31              ; the card's top step (5 bits)
MIXER_STEP_SHIFT    equ 3               ; a byte's top 5 bits are the step

        section .rodata
pcm_path            db "/dev/dsp", 0
mixer_path          db "/dev/mixer", 0
wav_riff            db "RIFF"
wav_wave            db "WAVE"
wav_fmt             db "fmt "
wav_data            db "data"

        section .data
pcm_fd              dw -1               ; /dev/dsp's descriptor while it is open

        section .bss
pcm_file            resw 1              ; the .wav file being played
pcm_left            resd 1              ; the bytes of its data chunk still to play
wav_kind            resw 1              ; its samples: the bits of each (low byte) and the channels (high byte)
pcm_buffer          resw 1              ; the caller's buffer, and its size
pcm_buffer_size     resw 1
pcm_frame           resb 1              ; converting: the bytes of a frame of the file's kind (0: no conversion)
pcm_bits            resb 1              ;   the file's bits a sample,
pcm_channels        resb 1              ;   and channels
pcm_acc             resb 4              ;   the frame being collected,
pcm_acc_n           resb 1              ;   and its bytes so far
mixer_bytes         resb MIXER_BYTES

        section .text

; pcm_open: open /dev/dsp for playing (8000 Hz until pcm_rate says otherwise).
;   in:  nothing
;   out: CF clear; or CF set and AX = -errno (-ENODEV: no sound card; -EBUSY: another program is playing)
pcm_open:
        push bx
        push cx
        mov bx, pcm_path
        mov cx, O_WRONLY
        call open
        jc .done
        mov [pcm_fd], ax
.done:  pop cx
        pop bx
        ret

; pcm_format: say what kind of samples will be written (8-bit mono until this is called).
;   in:  AL = the bits a sample (8 or 16), AH = the channels (1 or 2)
;   out: CF clear; or CF set and AX = -errno (-EINVAL: the card does not play that kind)
pcm_format:
        push bx
        push cx
        push dx
        push ax
        xor ah, ah
        mov cx, SNDCTL_DSP_SETFMT
        call pcm_request
        pop bx                          ; BH = the channels
        jc .done
        mov al, bh
        xor ah, ah
        mov cx, SNDCTL_DSP_CHANNELS
        call pcm_request
.done:  pop dx
        pop cx
        pop bx
        ret

; pcm_request: make a request of /dev/dsp whose argument is an int.
;   in:  CX = the request, AX = the int's value
;   out: CF clear and AX = the int as the kernel left it; or CF set and AX = -errno; BX, DX changed
pcm_request:
        xor dx, dx
        push dx                         ; the int the request reads and writes, on the stack
        push ax
        mov dx, sp
        mov bx, [pcm_fd]
        call ioctl
        pop bx                          ; BX = the int now (POP keeps CF)
        pop dx
        jc .done
        mov ax, bx
.done:  ret

; pcm_rate: set the sample rate of what is written next (what was written before is played first, at its rate).
;   in:  AX = the rate in Hz (DSP_RATE_MIN to DSP_RATE_MAX; to DSP_RATE_MAX16 on a Sound Blaster 16)
;   out: CF clear and AX = the rate the card uses (close to the one asked); or CF set and AX = -errno (-EINVAL: a
;        rate out of range)
pcm_rate:
        push bx
        push cx
        push dx
        mov cx, SNDCTL_DSP_SPEED
        call pcm_request
        pop dx
        pop cx
        pop bx
        ret

; pcm_write: give the card samples; returns when all are in the kernel's ring (not when they have been played).
;   in:  SI = the samples, CX = how many bytes of them
;   out: CF clear; or CF set and AX = -errno
pcm_write:
        push bx
        push cx
        push dx
        push si
.more:  test cx, cx                     ; (TEST clears CF)
        jz .done
        push cx
        mov dx, cx
        mov cx, si
        mov bx, [pcm_fd]
        call write                      ; AX = the samples taken
        pop cx
        jc .done
        add si, ax
        sub cx, ax
        jmp .more
.done:  pop si
        pop dx
        pop cx
        pop bx
        ret

; pcm_close: wait until everything written has been played, and close /dev/dsp.
;   in:  nothing
;   out: nothing; every register and the flags kept
pcm_close:
        pushf
        push ax
        push bx
        push cx
        mov bx, [pcm_fd]
        cmp bx, -1
        je .done
        mov cx, SNDCTL_DSP_SYNC
        call ioctl
        call close
        mov word [pcm_fd], -1
.done:  pop cx
        pop bx
        pop ax
        popf
        ret

; pcm_play_wav: play a .wav file from its start to the end of its samples, and wait until they have been played.
; The file is read into the caller's buffer and played from there, a bufferful at a time: a file that fits the
; buffer is read whole before its first sample sounds, so a slow disk (a floppy gives a few KB a second) cannot
; make gaps in it; a longer one may pause between bufferfuls.
;   in:  BX = the file's descriptor, open for reading at its start; SI = a buffer, CX = its size (PCM_BUFFER_MIN or
;        more)
;   out: CF clear; or CF set and AX = -errno (-EINVAL: not a .wav file of 8-bit mono PCM, or its rate is out of
;        range; -ENODEV: no sound card; -EBUSY: another program is playing; or a read's or write's error)
pcm_play_wav:
        push bx
        push cx
        push dx
        push si
        push di
        mov [pcm_file], bx
        mov [pcm_buffer], si
        mov [pcm_buffer_size], cx
        call pcm_fill                   ; the header and the first samples: CX = the bytes
        jc .out
        call wav_parse                  ; AX = the rate, SI = the first sample, CX = the bytes of them in the buffer
        jc .out
        mov dx, ax
        call pcm_open
        jc .out
        mov byte [pcm_frame], 0
        mov ax, [wav_kind]
        call pcm_format
        jnc .rate
        cmp ax, -EINVAL
        jne .close
        call pcm_convert_start          ; a kind this card does not play: as 8-bit mono, then
        jc .close
.rate:  mov ax, dx
        call pcm_rate
        jc .close
.play:  mov ax, [pcm_left]              ; no more than the data chunk holds
        cmp word [pcm_left + 2], 0
        jne .sized
        cmp cx, ax
        jbe .sized
        mov cx, ax
.sized: test cx, cx
        jz .close                       ; the end (CF is clear)
        sub [pcm_left], cx
        sbb word [pcm_left + 2], 0
        call pcm_convert                ; (nothing, unless the kind is converted)
        call pcm_write
        jc .close
        call pcm_fill
        jc .close
        mov si, [pcm_buffer]
        jmp .play
.close: call pcm_close                  ; (it keeps AX and the flags)
.out:   pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pcm_convert_start: the card refused the file's kind: ask for 8-bit mono and have pcm_convert make it from the file's.
;   in:  wav_kind
;   out: CF clear; or CF set and AX = -errno (the card refuses 8-bit mono too, or the kind is already 8-bit mono)
pcm_convert_start:
        push bx
        mov ax, [wav_kind]
        mov [pcm_bits], al
        mov [pcm_channels], ah
        mov bl, ah                      ; the frame: channels * bits / 8 bytes
        mov bh, al
        mov al, bl
        cmp bh, 16
        jne .size
        shl al, 1
.size:  mov [pcm_frame], al
        mov byte [pcm_acc_n], 0
        mov ax, 0x0108                  ; 8 bits, 1 channel
        call pcm_format
        jnc .done
        mov byte [pcm_frame], 0
.done:  pop bx
        ret

; pcm_convert: turn the samples just read into 8-bit mono, in place (the result is never longer than what was
; read, so the output follows the input), keeping a frame that the buffer's end cuts for the next call.
;   in:  SI = the samples, CX = how many bytes; pcm_frame = 0: nothing to do
;   out: CX = the bytes of 8-bit mono (SI is where it starts); AX changed
pcm_convert:
        cmp byte [pcm_frame], 0
        je .none
        push bx
        push di
        push si
        mov di, si
        mov bl, [pcm_acc_n]
.next:  jcxz .end
        lodsb
        xor bh, bh
        mov [pcm_acc + bx], al
        inc bl
        cmp bl, [pcm_frame]
        jb .more
        call pcm_mix
        stosb
        xor bl, bl
.more:  dec cx
        jmp .next
.end:   mov [pcm_acc_n], bl
        mov cx, di
        pop si
        sub cx, si
        pop di
        pop bx
.none:  ret

; pcm_mix: one frame, collected in pcm_acc, as an 8-bit mono sample.
;   in:  pcm_acc, pcm_bits, pcm_channels
;   out: AL = the sample (unsigned, 80h: silence); AH changed
pcm_mix:
        cmp byte [pcm_bits], 8
        jne .sixteen
        mov al, [pcm_acc]
        cmp byte [pcm_channels], 2
        jne .done
        add al, [pcm_acc + 1]           ; the two channels' average: the sum with its carry, halved
        rcr al, 1
.done:  ret
.sixteen:
        mov al, [pcm_acc + 1]           ; a 16-bit sample's high byte, signed: made unsigned
        xor al, 0x80
        cmp byte [pcm_channels], 2
        jne .done
        mov ah, [pcm_acc + 3]
        xor ah, 0x80
        add al, ah
        rcr al, 1
        ret

; pcm_fill: read the .wav file on into the buffer, until the buffer is full or the file ends.
;   in:  pcm_file, pcm_buffer, pcm_buffer_size
;   out: CF clear and CX = the bytes read (0 at the file's end); or CF set and AX = -errno
pcm_fill:
        push bx
        push dx
        push di
        xor di, di                      ; DI = the bytes read
.more:  mov cx, [pcm_buffer]
        add cx, di
        mov dx, [pcm_buffer_size]
        sub dx, di
        jz .done                        ; full (CF is clear)
        mov bx, [pcm_file]
        call read
        jc .out
        add di, ax
        test ax, ax
        jnz .more
.done:  mov cx, di
.out:   pop di
        pop dx
        pop bx
        ret

; wav_parse: read a .wav file's header from the file's first bytes: find its "fmt " and "data" chunks.
;   in:  pcm_buffer = the file's first bytes, CX = how many
;   out: CF clear, AX = the sample rate, SI = the first sample in the buffer, CX = the bytes from there to the end
;        of what was read, pcm_left = the bytes in the data chunk, wav_kind = the bits a sample (low byte) and the
;        channels (high byte); or CF set and AX = -EINVAL
wav_parse:
        push bx
        push dx
        push di
        mov si, [pcm_buffer]
        mov bx, si
        add bx, cx                      ; BX = the end of what was read
        cmp cx, WAV_RIFF_SIZE
        jb .bad
        mov di, wav_riff
        call wav_match
        jne .bad
        add si, 8
        mov di, wav_wave
        call wav_match
        jne .bad
        add si, WAV_RIFF_SIZE - 8
        xor dx, dx                      ; DX = the rate, once "fmt " is seen
.chunk: lea ax, [si + WAV_CHUNK_HEADER]
        cmp ax, bx
        ja .bad                         ; the chunk's header is not in the buffer
        mov di, wav_data
        call wav_match
        je .data
        mov di, wav_fmt
        call wav_match
        jne .skip
        lea ax, [si + WAV_CHUNK_HEADER + WAV_FMT_SIZE]
        cmp ax, bx
        ja .bad
        cmp word [si + WAV_CHUNK_HEADER + WAV_FMT_TAG], WAV_TAG_PCM
        jne .bad
        mov ax, [si + WAV_CHUNK_HEADER + WAV_FMT_CHANNELS]
        dec ax
        cmp ax, 1
        ja .bad                         ; not 1 or 2 channels
        mov ah, [si + WAV_CHUNK_HEADER + WAV_FMT_CHANNELS]
        mov al, [si + WAV_CHUNK_HEADER + WAV_FMT_BITS]
        cmp byte [si + WAV_CHUNK_HEADER + WAV_FMT_BITS + 1], 0
        jne .bad
        cmp al, 8
        je .kind
        cmp al, 16
        jne .bad
.kind:  mov [wav_kind], ax
        cmp word [si + WAV_CHUNK_HEADER + WAV_FMT_RATE + 2], 0
        jne .bad
        mov dx, [si + WAV_CHUNK_HEADER + WAV_FMT_RATE]
.skip:  cmp word [si + 6], 0
        jne .bad                        ; a chunk of 64 KB or more before the samples
        mov ax, [si + 4]                ; the chunk's size, made even
        inc ax
        and ax, ~1
        add ax, WAV_CHUNK_HEADER
        add si, ax
        jc .bad
        jmp .chunk
.data:  test dx, dx
        jz .bad                         ; samples before their format
        mov ax, [si + 4]
        mov [pcm_left], ax
        mov ax, [si + 6]
        mov [pcm_left + 2], ax
        add si, WAV_CHUNK_HEADER
        mov cx, bx
        sub cx, si
        mov ax, dx
        clc
        jmp .done
.bad:   mov ax, -EINVAL
        stc
.done:  pop di
        pop dx
        pop bx
        ret

; wav_match: are the four bytes at SI a chunk's name?
;   in:  SI = the bytes, DI = the name (4 bytes)
;   out: ZF set when they are
wav_match:
        push ax
        mov ax, [si]
        cmp ax, [di]
        jne .done
        mov ax, [si + 2]
        cmp ax, [di + 2]
.done:  pop ax
        ret

; mixer_get: the card's volumes, in percent.
;   in:  nothing
;   out: CF clear and mixer_bytes = the six volumes (MIXER_MASTER_L ..., 0-100 each); or CF set and AX = -errno
;        (-ENODEV: no sound card)
mixer_get:
        push bx
        push cx
        push dx
        push si
        mov cx, O_RDONLY
        call mixer_open
        jc .done
        mov cx, mixer_bytes
        mov dx, MIXER_BYTES
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .done
        mov si, mixer_bytes
        mov cx, MIXER_BYTES
.next:  mov al, [si]
        shr al, 1                       ; the byte's top 5 bits: the card's step, 0-31
        shr al, 1
        shr al, 1
        mov ah, MIXER_PERCENT
        mul ah
        add ax, MIXER_STEPS / 2
        mov dl, MIXER_STEPS
        div dl                          ; AL = the percent, rounded
        mov [si], al
        inc si
        loop .next
        clc
.done:  pop si
        pop dx
        pop cx
        pop bx
        ret

; mixer_set: set the card's volumes.
;   in:  mixer_bytes = the six volumes in percent (0-100; more is 100)
;   out: CF clear; or CF set and AX = -errno
mixer_set:
        push bx
        push cx
        push dx
        push si
        mov si, mixer_bytes
        mov cx, MIXER_BYTES
.next:  mov al, [si]
        cmp al, MIXER_PERCENT
        jbe .scale
        mov al, MIXER_PERCENT
.scale: mov ah, MIXER_FULL
        mul ah
        add ax, MIXER_PERCENT / 2
        mov dl, MIXER_PERCENT
        div dl                          ; AL = 0-255
        mov [si], al
        inc si
        loop .next
        mov cx, O_WRONLY
        call mixer_open
        jc .done
        mov cx, mixer_bytes
        mov dx, MIXER_BYTES
        call write
        pushf
        push ax
        call close
        pop ax
        popf
.done:  pop si
        pop dx
        pop cx
        pop bx
        ret

; mixer_open: open /dev/mixer.
;   in:  CX = O_RDONLY or O_WRONLY
;   out: CF clear and BX = the descriptor; or CF set and AX = -errno
mixer_open:
        mov bx, mixer_path
        call open
        mov bx, ax
        ret
