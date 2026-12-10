; kernel/fs/snd.inc: the sound devices of /dev: dsp (sampled sound), mixer (volumes) and dmfm0 (the FM chip).
;
; Job: the files through which programs reach the sound card (docs/SOUND.md); the hardware's side is
; kernel/drivers/sb16.inc, the requests and layouts kernel/syscall/snd_format.inc. On a machine without the card
; (or, for dmfm0, without an FM chip) every open gives ENODEV, so nothing else here runs.
;   dsp    write gives it samples: 8-bit unsigned, one channel, at the rate set by ioctl SNDCTL_DSP_SPEED (8000 Hz
;          when it is opened); on a Sound Blaster 16 also 16-bit signed samples (SNDCTL_DSP_SETFMT) and two
;          channels (SNDCTL_DSP_CHANNELS), up to 44100 Hz. The samples go into the driver's ring and the write returns; when the ring is full
;          the writer SLEEPS (on CHAN_SND) until the card's interrupt has played a block. Playing starts once two
;          blocks are written, or at SNDCTL_DSP_SYNC (which also waits for the end) or close (which does not: the
;          ring is played out after it). One process at a time has it (EBUSY for the others, and for an open while
;          the last owner's sound is still being played out); a process ended by a signal (Ctrl+C) is silenced at
;          once. Linux's number (OSS): major 14, minor 3.
;   mixer  six bytes, the volumes (MIXER_MASTER_L ...), read and written from the file's position as /dev/nvram
;          is. Decided 2026-12-07: a file of bytes, not OSS's ioctls, whose direction (read or write) is in the top
;          16 bits of the request, which perdiaOS's 16-bit ioctl does not carry; and "read two bytes" is the
;          cheapest way for a status bar to show the volume. Linux's number: major 14, minor 0.
;   dmfm0  the FM chip's registers: each write is pairs of bytes (register, value), each read one byte of status;
;          closing it releases every key. The notes, the instruments and the tunes are libsnd's (user/libsnd/).
;          Decided 2026-12-07: the chip's ports through a device, because a program cannot use ports itself (IOPL 0;
;          the 286 has no per-port permissions), and the kernel's side stays a few dozen bytes. Linux's number
;          (OSS's "direct FM" device): major 14, minor 10.
; The files' kinds are NODE_DSP, NODE_MIXER and NODE_FM (the VFS sends every kind from NODE_SND_FIRST to
; NODE_SND_LAST here; the kinds after them are other devices': kernel/fs/blk.inc's NODE_HD).

NODE_SND_FIRST      equ 24
NODE_DSP            equ 24
NODE_MIXER          equ 25
NODE_FM             equ 26
NODE_SND_LAST       equ NODE_FM
DSP_RDEV            equ 0x0E03
MIXER_RDEV          equ 0x0E00
FM_RDEV             equ 0x0E0A
CHAN_SND            equ 3               ; the channel /dev/dsp's writers sleep on (kernel/proc/sched.inc has the others)
DSP_CHUNK           equ 256             ; samples copied into the ring with interrupts off, at most
DSP_START           equ 2 * SB_BLOCK    ; samples queued before playing starts by itself

; SND_NODE kind, routine: go to a routine of this file when a file's kind is a sound device's; used where the VFS
; and ioctl sort files by kind (kernel/fs/vfs.inc, kernel/fs/dev.inc, kernel/syscall/sys_ioctl.inc).
%macro SND_NODE 2
        cmp %1, NODE_SND_FIRST
        jb %%other
        cmp %1, NODE_SND_LAST
        ja %%other
        jmp %2
%%other:
%endmacro

; SND_NODE_NEAR kind, label: the same, for a label a short jump reaches.
%macro SND_NODE_NEAR 2
        cmp %1, NODE_SND_FIRST
        jb %%other
        cmp %1, NODE_SND_LAST
        jbe %2
%%other:
%endmacro

        section .bss
        alignb 2
dsp_owner           resw 1              ; the pid of the process that has /dev/dsp open, or 0

        section .text

; snd_init: the sound hardware, at start: the speaker's tick, and the card if there is one.
;   in:  nothing
;   out: nothing
snd_init:
        call speaker_init
        jmp sb_init

; snd_open: a file is being opened: when it is a sound device, is its hardware there, and free?
;   in:  vfs_node = the file's node
;   out: CF clear (always, for a file that is no sound device); or CF set and AX = ENODEV (no card, or no FM chip)
;        or EBUSY (/dev/dsp is another process's)
snd_open:
        cmp byte [vfs_node + file_t.kind], NODE_SND_FIRST
        jb .ok
        cmp byte [vfs_node + file_t.kind], NODE_SND_LAST
        ja .ok
        cmp byte [vfs_node + file_t.kind], NODE_FM
        jne .card
        cmp byte [opl_present], 0
        je .nodev
        jmp .ok
.card:  mov al, SB_VERSION_MIN
        cmp byte [vfs_node + file_t.kind], NODE_MIXER
        jne .version
        mov al, SB_VERSION_MIXER
.version:
        cmp [sb_version + 1], al
        jb .nodev
        cmp byte [vfs_node + file_t.kind], NODE_DSP
        jne .ok
        call snd_pid                    ; AX = the caller's pid
        cmp word [dsp_owner], 0
        je .take
        cmp ax, [dsp_owner]
        jne .busy
.take:  cmp byte [sb_state], SB_IDLE
        jne .busy                       ; the last program's sound is still being played out, at its rate and format
        mov [dsp_owner], ax
        push dx
        mov byte [sb_format], 0         ; 8-bit, one channel,
        mov ax, DSP_RATE_DEFAULT        ; 8000 Hz
        call dsp_set_rate
        pop dx
.ok:    clc
        ret
.nodev: mov ax, ENODEV
        stc
        ret
.busy:  mov ax, EBUSY
        stc
        ret

; snd_pid: the running process's pid.
;   in:  nothing
;   out: AX = the pid
snd_pid:
        push bx
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        pop bx
        ret

; snd_close: a sound device is being closed (close, or its process's end). /dev/dsp's owner gives it up: what is
; queued is started and played out, or, when a signal is ending the process, dropped. /dev/dmfm0: every key is
; released.
;   in:  BX = the open file
;   out: nothing
snd_close:
        push ax
        cmp byte [bx + file_t.kind], NODE_FM
        jne .dsp
        call opl_silence
        jmp .done
.dsp:   cmp byte [bx + file_t.kind], NODE_DSP
        jne .done
        mov word [dsp_owner], 0         ; (the last descriptor of the open file: kernel/fs/files.inc)
        pushf
        cli
        call proc_signalled             ; a signal is pending,
        jc .stop
        push bx
        mov bx, [proc_current]
        cmp byte [bx + proc_t.status], 0    ; or has ended the process (its number is the wait status's low byte)
        pop bx
        je .flush
.stop:  call sb_stop
        jmp .closed
.flush: call dsp_flush
.closed:
        popf
.done:  pop ax
        ret

; dsp_flush: start playing what is queued, however little, when nothing plays.
;   in:  interrupts off
;   out: nothing
dsp_flush:
        cmp byte [sb_state], SB_IDLE
        jne .done
        cmp word [sb_queued], 0
        je .done
        call sb_start
.done:  ret

; dsp_sync: start what is queued and sleep until all of it has been played (or a signal is pending).
;   in:  nothing
;   out: nothing
dsp_sync:
        push ax
.wait:  cli
        call dsp_flush
        cmp byte [sb_state], SB_IDLE
        je .done
        call proc_signalled
        jc .done
        mov ax, CHAN_SND
        call proc_sleep
        sti
        jmp .wait
.done:  sti
        pop ax
        ret

; dsp_set_rate: set the sample rate: the rate itself for the Sound Blaster 16's commands, and the DSP's time
; constant for the Sound Blaster 2.0's: 256 - 1 000 000 / rate, rounded. A rate above the 2.0's needs the 16's.
;   in:  AX = the rate in Hz (DSP_RATE_MIN to DSP_RATE_MAX, or to DSP_RATE_MAX16 on a Sound Blaster 16)
;   out: AX = the rate the card will use: 1 000 000 / (256 - the constant), or the rate itself when sb_format says
;        the 16's commands are used; DX changed
dsp_set_rate:
        push cx
        mov [sb_rate], ax
        and byte [sb_format], ~SB_FMT_FAST
        cmp ax, DSP_RATE_MAX
        jbe .constant
        or byte [sb_format], SB_FMT_FAST
.constant:
        mov cx, ax
        shr ax, 1
        add ax, SB_USEC & 0xFFFF
        mov dx, SB_USEC >> 16
        adc dx, 0
        div cx                          ; AX = the microseconds a sample lasts, rounded: 45 to 250
        mov cx, ax
        neg al
        mov [sb_time_const], al
        mov ax, SB_USEC & 0xFFFF
        mov dx, SB_USEC >> 16
        div cx
        cmp byte [sb_format], 0
        je .done
        mov ax, [sb_rate]
.done:  pop cx
        ret

; snd_ioctl: ioctl on a sound device: /dev/dsp's requests (kernel/syscall/snd_format.inc).
;   in:  BX = the open file, CX = the request, DX = its argument
;   out: CF clear and AX = 0 (SNDCTL_DSP_VERSION: the DSP's version); or CF set and AX = EINVAL (another device or
;        request, a rate out of range, or a format the card does not play)
snd_ioctl:
        cmp byte [bx + file_t.kind], NODE_DSP
        jne .invalid
        cmp cx, SNDCTL_DSP_VERSION
        jne .not_version
        mov ax, [sb_version]
        clc
        ret
.not_version:
        cmp cx, SNDCTL_DSP_RESET
        jne .not_reset
        cli
        call sb_stop
        sti
        jmp .ok
.not_reset:
        cmp cx, SNDCTL_DSP_SYNC
        jne .not_sync
        call dsp_sync
        jmp .ok
.not_sync:
        mov si, dx                      ; the others carry an int in the caller's memory
        mov di, dev_buffer
        push cx
        mov cx, 4
        call copy_from_user
        pop cx
        jc .invalid                     ; a bad pointer: nothing set (the call gives -EFAULT)
        mov ax, [dev_buffer]
        cmp word [dev_buffer + 2], 0
        jne .invalid
        call dsp_sync                   ; what was written is played as it was written
        mov dl, SB_FMT_STEREO           ; DL = the format bit a request sets or clears
        cmp cx, SNDCTL_DSP_CHANNELS
        je .format                      ; 1 or 2 channels
        cmp cx, SNDCTL_DSP_SETFMT
        jne .speed
        mov dl, SB_FMT_16
        test al, AFMT_U8 - 1
        jnz .invalid
        shr ax, 3                       ; 8 or 16 bits: 1 or 2
.format:
        dec ax
        jz .clear
        dec ax
        jnz .invalid
        cmp byte [sb_version + 1], SB_VERSION_MIXER
        jb .invalid                     ; 16 bits and stereo are the Sound Blaster 16's
        or [sb_format], dl
        jmp .ok
.clear: not dl
        and [sb_format], dl
        jmp .ok
.speed: cmp cx, SNDCTL_DSP_SPEED
        jne .invalid
        cmp ax, DSP_RATE_MIN
        jb .invalid
        cmp ax, DSP_RATE_MAX
        jbe .rate
        cmp ax, DSP_RATE_MAX16
        ja .invalid
        cmp byte [sb_version + 1], SB_VERSION_MIXER
        jb .invalid
.rate:  push si
        call dsp_set_rate
        pop di
        mov [dev_buffer], ax
        mov si, dev_buffer
        mov cx, 4
        call copy_to_user               ; the rate the card uses, back to the caller
.ok:    xor ax, ax
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; snd_read: read on a sound device: /dev/mixer's volumes from the file's position; one byte of the FM chip's status.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the mixer's end); or CF set and AX = EINVAL (/dev/dsp)
snd_read:
        mov di, cx                      ; DI = the caller's buffer
        xor cx, cx                      ; CX = the bytes gathered in dev_buffer
        cmp byte [bx + file_t.kind], NODE_MIXER
        je .mixer
        cmp byte [bx + file_t.kind], NODE_FM
        jne snd_invalid
        test dx, dx
        jz .copy
        push dx
        mov dx, OPL_ADDR
        in al, dx
        pop dx
        mov [dev_buffer], al
        inc cx
        jmp .copy
.mixer: mov si, [bx + file_t.pos]
.next:  cmp si, MIXER_BYTES
        jae .read
        cmp cx, dx
        jae .read
        mov ax, si
        add al, SB_MIX_VOLUMES
        call sb_mixer_read
        push bx
        mov bx, cx
        mov [dev_buffer + bx], al
        pop bx
        inc si
        inc cx
        jmp .next
.read:  mov [bx + file_t.pos], si
.copy:  mov si, dev_buffer
        call copy_to_user
        mov ax, cx
        clc
        ret

; snd_invalid: a call the device does not have.
;   in:  nothing
;   out: CF set and AX = EINVAL
snd_invalid:
        mov ax, EINVAL
        stc
        ret

; snd_write: write on a sound device: samples to /dev/dsp (dsp_write), volumes to /dev/mixer from the file's
; position, pairs of register and value to the FM chip.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written (the FM chip: an even number, at most DEV_BUFFER_SIZE; the mixer: up to
;        its end); or CF set and AX = EINTR (/dev/dsp: a signal came while the writer slept)
snd_write:
        cmp byte [bx + file_t.kind], NODE_DSP
        je dsp_write
        mov si, cx                      ; SI = the caller's buffer
        mov cx, dx
        mov ax, DEV_BUFFER_SIZE & ~1
        cmp byte [bx + file_t.kind], NODE_FM
        je .limit
        mov ax, MIXER_BYTES
        sub ax, [bx + file_t.pos]
        jae .limit
        xor ax, ax                      ; past the mixer's end
.limit: cmp cx, ax
        jbe .sized
        mov cx, ax
.sized: mov di, dev_buffer
        call copy_from_user
        jc snd_invalid                  ; a bad pointer: no volume or FM register set (the call gives -EFAULT)
        mov si, dev_buffer
        cmp byte [bx + file_t.kind], NODE_FM
        je .fm
        mov dx, cx                      ; DX = the bytes written
        jcxz .done
        mov di, [bx + file_t.pos]
        add [bx + file_t.pos], cx
.volume:
        mov ax, di
        add al, SB_MIX_VOLUMES
        mov ah, [si]
        inc si
        call sb_mixer_write
        inc di
        loop .volume
        jmp .done
.fm:    and cx, ~1
        mov dx, cx
        shr cx, 1
        jz .done
.pair:  lodsw                           ; AL = the register, AH = the value
        call opl_write
        loop .pair
.done:  mov ax, dx
        clc
        ret

; dsp_write: write(fd, buffer, count) on /dev/dsp: the samples into the ring, at most DSP_CHUNK at a time with
; interrupts off (the card's interrupt must not find the ring half changed), sleeping while the ring is full.
;   in:  CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = count (or the bytes queued before a bad pointer); or CF set and AX = EINTR or EFAULT
dsp_write:
        mov si, cx                      ; SI walks the caller's buffer
        mov bp, dx                      ; BP = the samples left
.next:  test bp, bp
        jz .done
        cli
        mov cx, SB_RING_SIZE
        sub cx, [sb_queued]             ; CX = the room in the ring
        jnz .room
        call proc_signalled
        jc .intr
        mov ax, CHAN_SND
        call proc_sleep                 ; the card's interrupt wakes it (sb_irq)
        sti
        jmp .next
.room:  mov di, [sb_head]
        mov ax, SB_RING_SIZE
        sub ax, di                      ; AX = the bytes from the head to the ring's end
        cmp cx, ax
        jbe .fits
        mov cx, ax
.fits:  cmp cx, bp
        jbe .left
        mov cx, bp
.left:  cmp cx, DSP_CHUNK
        jbe .copy
        mov cx, DSP_CHUNK
.copy:  push es
        push KTAB_SEG
        pop es
        add di, sb_ring
        call copy_from_user             ; into ES:DI, the kernel's tables
        pop es
        jc .fault                       ; a bad pointer: nothing more is queued
        add si, cx
        sub bp, cx
        add [sb_queued], cx
        add cx, [sb_head]
        and cx, SB_RING_SIZE - 1
        mov [sb_head], cx
        cmp word [sb_queued], DSP_START
        jb .on
        call dsp_flush                  ; (it starts the card only when nothing plays)
.on:    sti
        jmp .next
.done:  mov ax, dx
        clc
        ret
.intr:  sti
        mov ax, EINTR
        stc
        ret
.fault: sti
        mov ax, dx
        sub ax, bp                      ; the bytes queued before it, or EFAULT
        jmp user_fault_after
