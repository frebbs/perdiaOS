; user/bin/dsptest.asm: /bin/dsptest: a test of /dev/dsp's harder paths (tests/sound_test.py listens to it).
;
; Job: write samples to the sound card the awkward ways a real program might, with square waves a test can tell
; apart, so that the driver's states (kernel/drivers/sb16.inc) are all passed through:
;   1. the rate is set to 8000 Hz (and a rate out of range is refused: -EINVAL);
;   2. 2048 samples of a 500 Hz wave are written: playing starts by itself; then the program sleeps 150 ms, while
;      the card plays its last queued block and is told to stop at its end;
;   3. 3072 more samples of the same wave are written while that last block plays: the driver must start the card
;      again with no gap and no sample lost: the test hears ONE tone of 500 Hz, 0.64 s long;
;   4. after a second of silence, 512 samples of a 1000 Hz wave are written and the device is closed at once,
;      without waiting: the kernel plays them out after the close;
;   5. the program opens the device again, writes 1024 samples of a 2000 Hz wave (too few for playing to start by
;      itself), resets the device (SNDCTL_DSP_RESET) and closes it: nothing of them is heard, though a close plays
;      out what is still queued.
; "dsptest kill" tests one thing more: it writes 4096 samples (half a second, the whole ring) of the 500 Hz wave and
; sends itself SIGTERM: a process ended by a signal is silenced at once, so next to nothing is heard (a program
; stopped with Ctrl+C must not play on).
; It prints "dsptest: rate 8000" and "dsptest: done", or the step that failed. On a machine with no sound card the
; open fails: "dsptest: /dev/dsp: No such device", exit status 1.

DSPTEST_RATE        equ 8000
DSPTEST_BAD_RATE    equ 3000
DSPTEST_LOW         equ 0x50            ; the square waves' two levels, around the silence at 80h
DSPTEST_HIGH        equ 0xB0
DSPTEST_BUFFER      equ 3072
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, nanosleep, puts, put_newline, put_udec32, complain, getpid, kill
        IMPORT_LIBC math_div32, math_mul32
%include "user/libsnd/snd.inc"
%include "user/libsnd/pcm.inc"

        section .rodata
dsptest_name        db "dsptest", 0
dsptest_rate        db "dsptest: rate ", 0
dsptest_done        db "dsptest: done", 13, 10, 0
dsptest_bad_rate    db "dsptest: a rate of 3000 Hz was not refused", 13, 10, 0

        section .bss
dsptest_wave        resb DSPTEST_BUFFER

        section .text

; main: the five steps of the file's header.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        mov bp, cx                      ; BP = argc: 2 for "dsptest kill"
        call pcm_open
        jc .failed
        mov ax, DSPTEST_BAD_RATE
        call pcm_rate
        jc .refused
        mov si, dsptest_bad_rate
        call puts
        jmp .exit
.refused:
        mov ax, DSPTEST_RATE
        call pcm_rate
        jc .failed
        mov si, dsptest_rate
        call puts
        xor dx, dx
        xor cx, cx
        call put_udec32
        call put_newline
        mov ax, DSPTEST_RATE / 500 / 2  ; 500 Hz: 8 samples low, 8 high
        call dsptest_fill
        cmp bp, 2
        jne .steps
        mov si, dsptest_wave            ; "dsptest kill": the ring filled, then SIGTERM for this process
        mov cx, 2048
        call pcm_write
        call pcm_write
        call getpid
        mov bx, ax
        mov cx, SIGTERM
        call kill                       ; (the signal ends the process on its way back from the call)
.steps: mov si, dsptest_wave
        mov cx, 2048
        call pcm_write
        jc .failed
        mov cx, 150
        call snd_wait
        mov si, dsptest_wave
        mov cx, 3072
        call pcm_write                  ; (both counts are whole periods: the wave goes on unbroken)
        jc .failed
        mov cx, 1000
        call snd_wait
        mov ax, DSPTEST_RATE / 1000 / 2
        call dsptest_fill
        mov si, dsptest_wave
        mov cx, 512
        call pcm_write
        jc .failed
        mov bx, [pcm_fd]
        call close                      ; no wait: the kernel plays the 512 samples out
        mov cx, 500
        call snd_wait
        call pcm_open
        jc .failed
        mov ax, DSPTEST_RATE / 2000 / 2
        call dsptest_fill
        mov si, dsptest_wave
        mov cx, 1024
        call pcm_write
        jc .failed
        mov bx, [pcm_fd]
        mov cx, SNDCTL_DSP_RESET
        call ioctl
        jc .failed
        mov bx, [pcm_fd]
        call close
        mov si, dsptest_done
        call puts
        xor ax, ax
        ret
.failed:
        mov di, dsptest_name
        mov si, pcm_path
        call complain
.exit:  mov ax, EXIT_FAILURE
        ret

; dsptest_fill: fill the buffer with a square wave.
;   in:  AX = the samples in each half of its period
;   out: nothing
dsptest_fill:
        push ax
        push bx
        push cx
        push di
        mov bx, ax                      ; BX = a half period
        mov di, dsptest_wave
        mov al, DSPTEST_LOW
.half:  mov cx, bx
.sample:
        cmp di, dsptest_wave + DSPTEST_BUFFER
        jae .done
        mov [di], al
        inc di
        loop .sample
        xor al, DSPTEST_LOW ^ DSPTEST_HIGH
        jmp .half
.done:  pop di
        pop cx
        pop bx
        pop ax
        ret

%include "user/libc/libc_shared.inc"
