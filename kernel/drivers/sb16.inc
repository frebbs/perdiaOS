; kernel/drivers/sb16.inc: the Sound Blaster 16, driven as a Sound Blaster 2.0, and the OPL2 FM chip beside it.
;
; Job: play 8-bit sampled sound through the card's DSP by DMA, set its mixer, and write the FM chip's registers
; (docs/SOUND.md; docs/HARDWARE.md, "Sound Blaster 16"). The card is an ISA card set to the addresses nearly every
; program of its day expected: base port 220h, IRQ 5, DMA channel 1 (8-bit), FM at 388h.
;
; THE DSP ("digital sound processor": a small microcontroller on the card) takes commands and their arguments as
; bytes written to port 22Ch, once that port's bit 7 reads 0 (ready); its answers are read from 22Ah once bit 7 of
; 22Eh reads 1. Writing 1 and then 0 to 226h resets it; it answers AAh. That answer is how the card is DETECTED
; (sb_init): a machine without it reads FFh from those ports, and every sound device then gives ENODEV. Command E1h
; asks its version (4.xx on a Sound Blaster 16; 2.00 is the oldest that has the commands used here).
;
; PLAYING. Samples are one byte each, unsigned (80h is silence), one channel. The card fetches them from memory by
; DMA (kernel/storage/dma.inc explains DMA): the first 8237's channel 1 is set to AUTO-INITIALISE mode over a RING
; of SB_RING_SIZE bytes in the kernel's tables, so when it reaches the ring's end it starts again at its start, for
; ever. The DSP is told the sample rate as a TIME CONSTANT (command 40h: 256 - 1 000 000 / rate), a BLOCK size
; (command 48h: SB_BLOCK bytes, less one) and to play auto-initialised blocks (command 1Ch): it then raises IRQ 5 at
; the end of every block and plays on, with no gap. The ring holds four blocks: writers put samples in at its HEAD
; (kernel/fs/snd.inc), and each interrupt takes one block off the count of bytes QUEUED and wakes the writers.
; Nothing is ever copied at interrupt time.
;   - When the block that has just started is the last one queued, the handler sends command DAh: "stop at the end
;     of this block". The DSP then stops exactly there (SB_ENDING), and raises its interrupt as usual.
;   - If more samples have come by then, the handler starts the DSP again (1Ch); the DMA channel has kept its place.
;     If not, playing is over (SB_IDLE): the ring is empty, and the next start programs the channel afresh.
;   - A last block that is not full is filled up with silence (sb_pad).
; So a writer that falls behind costs a moment of silence, never old sound played twice. The interrupt is
; acknowledged by reading 22Eh (22Fh for 16-bit sound).
;
; THE SOUND BLASTER 16'S OWN WAY. The above is what a Sound Blaster 2.0 does, and what this driver does for 8-bit
; mono sound up to 22050 Hz, on any card. A Sound Blaster 16 (DSP 4.xx) also plays 16-bit samples (signed, low byte
; first; 0 is silence), two channels (left sample, then right), and up to 44100 Hz. For any of those (sb_format not
; 0) the driver uses the 16's commands: 41h and the rate itself, high byte first; then B6h (16-bit) or C6h (8-bit),
; a mode byte (10h signed, 20h stereo) and the block's length in samples less one, low byte first: auto-initialised
; as before. D9h, not DAh, ends 16-bit playing after the block, and D5h, not D0h, stops it at once. 16-bit samples
; travel by the SECOND 8237's channel 5, which moves a word at a time: its address and count registers (C4h, C6h)
; are in words (the physical address shifted right once), its page register (8Bh) holds bits 16-23 as it is, and
; its mask, mode and flip-flop ports are D4h, D6h and D8h. The ring is at an even address for it.
;
; THE MIXER: port 224h takes a register's number, 225h reads or writes it. Registers 30h-35h are the master, voice
; (sampled sound) and FM volumes, left and right: 5 bits each, in the byte's top bits. /dev/mixer's bytes are these.
;
; THE OPL2 (Yamaha YM3812, the AdLib's chip; the Sound Blaster 16 carries its successor, the OPL3, which answers the
; same way at the same ports): port 388h takes a register's number, 389h the value; reading 388h gives the status
; (bits 7-5: an interrupt is pending, timer 1 ran out, timer 2 ran out). The chip needs 3.3 us after the number and
; 23 us after the value: reads of the status port, about a microsecond each on the ISA bus, make the wait. It is
; DETECTED with its two timers, as every program of the day did (opl_detect): with both timers reset the status
; reads 00h; start timer 1 from FFh (it runs out after 80 us) and the status reads C0h. An AdLib card alone, with no
; Sound Blaster, is found the same way.

SB_BASE             equ 0x220
SB_MIXER_ADDR       equ SB_BASE + 0x4
SB_MIXER_DATA       equ SB_BASE + 0x5
SB_RESET            equ SB_BASE + 0x6
SB_READ             equ SB_BASE + 0xA
SB_WRITE            equ SB_BASE + 0xC   ; write: a command or its argument; read: bit 7 set while the DSP is busy
SB_READ_STATUS      equ SB_BASE + 0xE   ; bit 7 set when a byte waits at SB_READ; reading it acknowledges the IRQ
                                        ; (and reading the next port, 22Fh, a 16-bit transfer's)
SB_IRQ              equ 5
SB_READY            equ 0xAA            ; the DSP's answer to a reset
SB_CMD_TIME_CONST   equ 0x40
SB_CMD_BLOCK_SIZE   equ 0x48
SB_CMD_PLAY_AUTO    equ 0x1C            ; 8-bit output, auto-initialised blocks
SB_CMD_HALT         equ 0xD0            ; stop the 8-bit transfer now
SB_CMD_SPEAKER_ON   equ 0xD1            ; connect the DAC to the output (cards before the 16 start with it off)
SB_CMD_END_AUTO     equ 0xDA            ; stop at the end of the block being played
SB_CMD_VERSION      equ 0xE1
SB_CMD_RATE         equ 0x41            ; the Sound Blaster 16's: the output rate in Hz, high byte then low
SB_CMD_PLAY16       equ 0xB6            ;   16-bit output, auto-initialised, then a mode byte and the length
SB_CMD_PLAY8        equ 0xC6            ;   8-bit output the same way
SB_CMD_HALT16       equ 0xD5            ;   stop the 16-bit transfer now
SB_CMD_END_AUTO16   equ 0xD9            ;   stop 16-bit playing at the end of the block
SB_MODE_SIGNED      equ 0x10            ; the mode byte: signed samples (16-bit sound),
SB_MODE_STEREO      equ 0x20            ;   two channels
SB_FMT_16           equ 0x01            ; sb_format: 16-bit samples,
SB_FMT_STEREO       equ 0x02            ;   two channels,
SB_FMT_FAST         equ 0x80            ;   a rate above the Sound Blaster 2.0's; 0: the 2.0's commands do
SB_VERSION_MIN      equ 2               ; auto-initialised blocks came with DSP 2.00
SB_VERSION_MIXER    equ 4               ; the mixer registers 30h-35h came with the Sound Blaster 16 (DSP 4.xx)
SB_MIX_VOLUMES      equ 0x30            ; the first of the six volume registers
SB_SILENCE          equ 0x80            ; an unsigned 8-bit sample at rest
SB_BLOCK            equ 1024            ; bytes between two interrupts
SB_RING_SIZE        equ 4 * SB_BLOCK    ; a power of two
SB_USEC             equ 1000000         ; the time constant counts microseconds: 256 - SB_USEC / rate
SB_IDLE             equ 0               ; sb_state: nothing plays, the ring is empty or being filled from its start
SB_RUNNING          equ 1               ;   the DSP plays block after block
SB_ENDING           equ 2               ;   the DSP was told to stop at the end of the block it plays
DMA_CH1_ADDRESS     equ 0x02            ; the first 8237's channel 1 (kernel/storage/dma.inc lists the registers)
DMA_CH1_COUNT       equ 0x03
DMA_CH1_PAGE        equ 0x83
DMA_CHANNEL_SB      equ 1
DMA_MODE_AUTO_READ  equ 0x58            ; single mode, address counts up, auto-initialise, memory to the device
DMA16_CH5_ADDRESS   equ 0xC4            ; the second 8237 (16-bit channels 4-7): channel 5's address, in words,
DMA16_CH5_COUNT     equ 0xC6            ;   its count, in words less one,
DMA16_CH5_PAGE      equ 0x8B            ;   its page register,
DMA16_SINGLE_MASK   equ 0xD4            ;   and the controller's mask, mode and flip-flop ports
DMA16_MODE          equ 0xD6
DMA16_CLEAR_FLIPFLOP equ 0xD8
DMA16_CHANNEL_SB    equ 1               ; channel 5 is the second controller's channel 1
OPL_ADDR            equ 0x388           ; the register's number; read: the status
OPL_DATA            equ 0x389
OPL_REG_TIMER1      equ 0x02
OPL_REG_TIMERS      equ 0x04            ; timer control: 60h masks both, 80h clears the flags, 21h starts timer 1
OPL_TIMERS_MASK     equ 0x60
OPL_TIMERS_CLEAR    equ 0x80
OPL_TIMER1_START    equ 0x21
OPL_STATUS_TIMERS   equ 0xE0            ; the status bits the detection reads
OPL_STATUS_TIMER1   equ 0xC0            ; "an interrupt is pending" and "timer 1 ran out"
OPL_REG_KEY         equ 0xB0            ; channel n's key-on bit and pitch are in register B0h + n
OPL_CHANNELS        equ 9
OPL_ADDR_WAIT       equ 6               ; status reads after the number,
OPL_DATA_WAIT       equ 35              ; and after the value
OPL_DETECT_TICKS    equ 2               ; the detection's wait for timer 1: more than one whole tick

        section .bss
        alignb 2
sb_version          resw 1              ; the DSP's version, major * 256 + minor; 0: no card
sb_head             resw 1              ; where in the ring the next written sample goes
sb_queued           resw 1              ; the samples written and not yet played, counted from the start of the
                                        ; block being played (from the ring's start while idle)
sb_state            resb 1              ; SB_IDLE, SB_RUNNING or SB_ENDING
sb_time_const       resb 1              ; the sample rate, as the DSP's time constant
sb_format           resb 1              ; SB_FMT_ bits: 0 for 8-bit mono up to 22050 Hz
        alignb 2
sb_rate             resw 1              ; the sample rate in Hz
opl_present         resb 1              ; 1 when an FM chip answered at start (opl_detect)

        section .ktab
        alignb 2                        ; (the 16-bit DMA channel addresses words)
sb_ring             resb SB_RING_SIZE   ; the samples on their way to the card (KTAB_SEG)

SB_RING_PHYSICAL    equ KTAB_BASE + (sb_ring - ktab_start)  ; where the DMA controller finds it

        section .text

; sb_init: look for the FM chip, then for the card: reset the DSP, and when it answers ask its version, connect its
; output and take its interrupt.
;   in:  nothing (interrupts on, the kernel's timer running)
;   out: nothing (sb_version: 0 when there is no card)
sb_init:
        call opl_detect
        push ax
        push bx
        push dx
        mov dx, SB_RESET
        mov al, 1
        out dx, al
        in al, dx                       ; (a few microseconds with the reset line high)
        in al, dx
        in al, dx
        in al, dx
        xor al, al
        out dx, al
        call sb_dsp_read
        jc .done
        cmp al, SB_READY
        jne .done
        mov al, SB_CMD_VERSION
        call sb_dsp_write
        call sb_dsp_read
        mov ah, al
        call sb_dsp_read
        cmp ah, SB_VERSION_MIN
        jb .done
        mov [sb_version], ax
        mov bx, SB_RING_SIZE / SB_BLOCK ; the ring starts as silence, block by block (it was zeros: a sample at its
.quiet: mov word [sb_queued], 0         ; lowest), so a block the card reaches before it is written is silent
        call sb_pad
        dec bx
        jnz .quiet
        mov [sb_queued], bx
        mov al, SB_CMD_SPEAKER_ON
        call sb_dsp_write
        mov al, SB_IRQ
        mov bx, sb_irq
        call pic_set_handler
        call pic_unmask
.done:  pop dx
        pop bx
        pop ax
        ret

; sb_dsp_write: send the DSP a command or an argument, once it is ready (or after 65536 looks: a DSP that never
; becomes ready is broken, and the byte is lost either way).
;   in:  AL = the byte
;   out: nothing
sb_dsp_write:
        push cx
        push dx
        push ax
        mov dx, SB_WRITE
        xor cx, cx
.wait:  in al, dx
        test al, al
        jns .ready
        loop .wait
.ready: pop ax
        out dx, al
        pop dx
        pop cx
        ret

; sb_dsp_read: a byte the DSP answers with.
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set when none came (after 65536 looks)
sb_dsp_read:
        push cx
        push dx
        mov dx, SB_READ_STATUS
        xor cx, cx
.wait:  in al, dx
        test al, al
        js .ready
        loop .wait
        stc
        jmp .done
.ready: mov dx, SB_READ
        in al, dx
        clc
.done:  pop dx
        pop cx
        ret

; sb_start: start playing what is queued in the ring, from its start: the DMA channel over the whole ring,
; auto-initialised (channel 1, or channel 5 for 16-bit samples), then the DSP's rate (and, the Sound Blaster 2.0's
; way, its block size), then sb_go.
;   in:  sb_state = SB_IDLE, sb_queued not 0; interrupts off
;   out: nothing
sb_start:
        push ax
        test byte [sb_format], SB_FMT_16
        jnz .words
        mov al, DMA_MASK_SET | DMA_CHANNEL_SB
        out DMA_SINGLE_MASK, al         ; masked while it is set up
        out DMA_CLEAR_FLIPFLOP, al
        mov al, DMA_MODE_AUTO_READ | DMA_CHANNEL_SB
        out DMA_MODE, al
        mov al, SB_RING_PHYSICAL & 0xFF
        out DMA_CH1_ADDRESS, al
        mov al, (SB_RING_PHYSICAL >> 8) & 0xFF
        out DMA_CH1_ADDRESS, al
        mov al, SB_RING_PHYSICAL >> 16
        out DMA_CH1_PAGE, al
        mov al, (SB_RING_SIZE - 1) & 0xFF
        out DMA_CH1_COUNT, al
        mov al, (SB_RING_SIZE - 1) >> 8
        out DMA_CH1_COUNT, al
        mov al, DMA_CHANNEL_SB          ; unmasked: it answers the card's requests
        out DMA_SINGLE_MASK, al
        jmp .rate
.words: mov al, DMA_MASK_SET | DMA16_CHANNEL_SB
        out DMA16_SINGLE_MASK, al
        out DMA16_CLEAR_FLIPFLOP, al
        mov al, DMA_MODE_AUTO_READ | DMA16_CHANNEL_SB
        out DMA16_MODE, al
        mov al, (SB_RING_PHYSICAL >> 1) & 0xFF      ; the address and the count in words
        out DMA16_CH5_ADDRESS, al
        mov al, (SB_RING_PHYSICAL >> 9) & 0xFF
        out DMA16_CH5_ADDRESS, al
        mov al, SB_RING_PHYSICAL >> 16
        out DMA16_CH5_PAGE, al
        mov al, (SB_RING_SIZE / 2 - 1) & 0xFF
        out DMA16_CH5_COUNT, al
        mov al, (SB_RING_SIZE / 2 - 1) >> 8
        out DMA16_CH5_COUNT, al
        mov al, DMA16_CHANNEL_SB
        out DMA16_SINGLE_MASK, al
.rate:  cmp byte [sb_format], 0
        je .compatible
        mov al, SB_CMD_RATE             ; the Sound Blaster 16's way: the rate itself
        mov ah, [sb_rate + 1]
        call sb_dsp_write2
        mov al, [sb_rate]
        call sb_dsp_write
        jmp .go
.compatible:
        mov al, SB_CMD_TIME_CONST
        mov ah, [sb_time_const]
        call sb_dsp_write2
        mov al, SB_CMD_BLOCK_SIZE
        mov ah, (SB_BLOCK - 1) & 0xFF
        call sb_dsp_write2
        mov al, (SB_BLOCK - 1) >> 8
        call sb_dsp_write
.go:    pop ax
; sb_go: have the DSP play blocks from where the DMA channel is: the first one made whole, and "stop after this
; block" at once when it is the only one. The Sound Blaster 16's commands carry the format and the block's length
; in samples each time.
;   in:  sb_queued not 0, the DSP stopped; interrupts off
;   out: nothing
sb_go:
        push ax
        push cx
        call sb_pad
        mov al, SB_CMD_PLAY_AUTO
        mov ah, [sb_format]
        test ah, ah
        jz .play                        ; the Sound Blaster 2.0's command says it all
        mov al, SB_CMD_PLAY8
        mov cx, SB_BLOCK - 1
        test ah, SB_FMT_16
        jz .mode
        mov al, SB_CMD_PLAY16
        mov cx, SB_BLOCK / 2 - 1
.mode:  and ah, SB_FMT_16 | SB_FMT_STEREO   ; the mode byte: signed when 16-bit, stereo
        shl ah, 4                       ; (SB_FMT_16 becomes SB_MODE_SIGNED, SB_FMT_STEREO SB_MODE_STEREO)
        call sb_dsp_write2
        mov al, cl
        call sb_dsp_write
        mov al, ch
.play:  call sb_dsp_write
        mov byte [sb_state], SB_RUNNING
        call sb_last
        pop cx
        pop ax
        ret

; sb_dsp_write2: send the DSP two bytes.
;   in:  AL = the first, AH = the second
;   out: nothing; AL = the second
sb_dsp_write2:
        call sb_dsp_write
        mov al, ah
        jmp sb_dsp_write

; sb_pad: make the block being played whole: when fewer than SB_BLOCK samples are queued, silence fills it up, and
; the head moves to the next block.
;   in:  interrupts off
;   out: nothing
sb_pad:
        push ax
        push cx
        push di
        push es
        mov cx, SB_BLOCK
        sub cx, [sb_queued]
        jbe .done
        push KTAB_SEG
        pop es
        mov di, [sb_head]
        add di, sb_ring
        mov al, SB_SILENCE
        test byte [sb_format], SB_FMT_16
        jz .fill
        xor al, al                      ; 16-bit samples are signed: silence is 0
.fill:  rep stosb
        sub di, sb_ring
        and di, SB_RING_SIZE - 1
        mov [sb_head], di
        mov word [sb_queued], SB_BLOCK
.done:  pop es
        pop di
        pop cx
        pop ax
        ret

; sb_last: when the block being played is the last one queued, tell the DSP to stop at its end.
;   in:  sb_state = SB_RUNNING; interrupts off
;   out: nothing
sb_last:
        cmp word [sb_queued], SB_BLOCK
        ja .done
        push ax
        mov al, SB_CMD_END_AUTO
        test byte [sb_format], SB_FMT_16
        jz .end
        mov al, SB_CMD_END_AUTO16
.end:   call sb_dsp_write
        mov byte [sb_state], SB_ENDING
        pop ax
.done:  ret

; sb_stop: stop playing at once and empty the ring.
;   in:  interrupts off
;   out: nothing
sb_stop:
        cmp byte [sb_state], SB_IDLE
        je .idle
        push ax
        mov al, SB_CMD_HALT
        test byte [sb_format], SB_FMT_16
        jz .halt
        mov al, SB_CMD_HALT16
.halt:  call sb_dsp_write
        pop ax
        mov byte [sb_state], SB_IDLE
.idle:  mov word [sb_queued], 0
        mov word [sb_head], 0
        ret

; sb_irq: IRQ 5's handler: the DSP has played a block. One block less is queued; the DSP is started again if it
; stopped with samples still queued, or told to stop when its new block is the last; the writers are woken.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
sb_irq:
        pusha
        push ds
        push SEL_KDATA
        pop ds
        cld                             ; (sb_pad fills forwards, whatever the interrupted program's direction flag)
        mov dx, SB_READ_STATUS
        in al, dx                       ; the card lowers its interrupt line (8-bit sound's,
        inc dx
        in al, dx                       ; and 16-bit sound's)
        cmp byte [sb_state], SB_RUNNING
        jb .eoi                         ; (idle: not ours)
        pushf                           ; (the flags of that compare, for after the count)
        sub word [sb_queued], SB_BLOCK
        popf
        je .running
        mov byte [sb_state], SB_IDLE    ; it was ending: the DSP has stopped
        cmp word [sb_queued], 0
        je .empty
        call sb_go                      ; more came in the meantime
        jmp .eoi
.empty: mov word [sb_head], 0
        jmp .eoi
.running:
        call sb_pad
        call sb_last
.eoi:   mov al, SB_IRQ
        call pic_eoi
        mov ax, CHAN_SND
        call proc_wakeup
        pop ds
        popa
        iret

; sb_mixer_read: read a mixer register.
;   in:  AL = the register
;   out: AL = its value
sb_mixer_read:
        push dx
        mov dx, SB_MIXER_ADDR
        out dx, al
        inc dx
        in al, dx
        pop dx
        ret

; sb_mixer_write: write a mixer register.
;   in:  AL = the register, AH = the value
;   out: nothing
sb_mixer_write:
        push ax
        push dx
        mov dx, SB_MIXER_ADDR
        out dx, al
        inc dx
        mov al, ah
        out dx, al
        pop dx
        pop ax
        ret

; opl_write: write a register of the FM chip, with the waits it needs.
;   in:  AL = the register, AH = the value
;   out: nothing
opl_write:
        push ax
        push cx
        push dx
        mov dx, OPL_ADDR
        out dx, al
        mov cx, OPL_ADDR_WAIT
.wait1: in al, dx
        loop .wait1
        inc dx
        mov al, ah
        out dx, al
        dec dx
        mov cx, OPL_DATA_WAIT
.wait2: in al, dx
        loop .wait2
        pop dx
        pop cx
        pop ax
        ret

; opl_silence: release every channel's key (registers B0h-B8h to 0), so no note sounds on.
;   in:  nothing
;   out: nothing
opl_silence:
        push ax
        mov ax, OPL_REG_KEY             ; AL = the register, AH = 0
.next:  call opl_write
        inc al
        cmp al, OPL_REG_KEY + OPL_CHANNELS
        jb .next
        pop ax
        ret

; opl_detect: is there an FM chip? Its timer 1, started from FFh, must run out and say so in the status. The wait
; for it is two ticks of the kernel's timer (the chip needs 80 us; a tick is the shortest time the kernel measures),
; spent only on a machine whose status port answered like a chip's. Run once, at start (interrupts on).
;   in:  nothing
;   out: nothing (opl_present: 1 when there is one)
opl_detect:
        push ax
        push dx
        mov ax, OPL_TIMERS_MASK << 8 | OPL_REG_TIMERS
        call opl_write                  ; both timers stopped and masked,
        mov ah, OPL_TIMERS_CLEAR
        call opl_write                  ; and their flags cleared
        mov dx, OPL_ADDR
        in al, dx
        test al, OPL_STATUS_TIMERS
        jnz .none
        mov ax, 0xFF << 8 | OPL_REG_TIMER1
        call opl_write
        mov ax, OPL_TIMER1_START << 8 | OPL_REG_TIMERS
        call opl_write
        push dx
        mov ax, OPL_DETECT_TICKS
        xor dx, dx
        call pit_wait
        pop dx
        in al, dx
        mov dl, al
        mov ax, OPL_TIMERS_MASK << 8 | OPL_REG_TIMERS
        call opl_write
        mov ah, OPL_TIMERS_CLEAR
        call opl_write
        and dl, OPL_STATUS_TIMERS
        cmp dl, OPL_STATUS_TIMER1
        jne .none
        mov byte [opl_present], 1
.none:  pop dx
        pop ax
        ret
