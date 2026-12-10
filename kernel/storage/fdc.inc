; kernel/storage/fdc.inc: the floppy disk controller (NEC 765 / Intel 82077 compatible), the kernel's own.
;
; Job: read and write runs of 512-byte sectors on the floppy drives without the BIOS, for the block cache
; (kernel/storage/bcache.inc, through disk_read_run and disk_write_run; the writing is kernel/storage/fdc_write.inc). It is code of the storage segment (kernel/storage/storage.inc);
; its interrupt handler and timer tick are in the kernel's segment (kernel/storage/gate.inc), its variables in the
; kernel's .bss. The controller is a small processor of its
; own that takes COMMANDS: the CPU writes a command byte and its parameters, one by one, into the controller's data
; register (the FIFO), the controller does the work (moves the heads, reads the disk), raises IRQ 6 when it is done,
; and hands back RESULT bytes through the same register. Data read from the disk goes to memory by DMA, through
; channel 2 of the 8237 (kernel/storage/dma.inc), not through the CPU.
;
; Its registers, at the AT's addresses:
;   3F2h  DOR, digital output (written): bits 0-1 select a drive, bit 2 clear holds the controller in reset, bit 3
;         lets its IRQ and DMA requests out, bits 4-7 switch on the motors of drives 0-3
;   3F4h  MSR, main status (read): bit 7 RQM, the FIFO is ready for a byte; bit 6 DIO, the byte goes from the
;         controller to the CPU (1) or from the CPU to the controller (0); bit 4 a command is under way
;   3F5h  the FIFO: command bytes in, result bytes out
;   3F7h  CCR, configuration control (written): the data rate, bits 0-1: 0 = 500 kbit/s (1.44 MB, 1.2 MB disks),
;         1 = 300, 2 = 250 (720 KB, 360 KB), 3 = 1 Mbit/s (2.88 MB)
;
; The commands used (each command's first byte, then its parameters; "drive" = head * 4 + drive):
;   SPECIFY 03h, step rate and head unload time, head load time and the no-DMA bit: no result, no interrupt
;   RECALIBRATE 07h, drive: steps the heads out to cylinder 0, then interrupts
;   SEEK 0Fh, drive, cylinder: moves the heads, then interrupts
;   SENSE INTERRUPT STATUS 08h: after a reset, RECALIBRATE or SEEK, gives ST0 (status register 0) and the
;     cylinder the heads are on; it is how the CPU learns why the controller interrupted
;   READ DATA 46h (06h, with 40h for MFM, the double-density recording every 3.5" disk uses), drive, cylinder, head,
;     sector, the size (2: 128 << 2 = 512 bytes), the track's last sector, the gap length (1Bh), the data length
;     (FFh, as the size is given); after the data, an interrupt and seven result bytes: ST0, ST1, ST2, then the
;     cylinder, head, sector and size it stopped at. ST0 bits 6-7 are 00 for a normal end; ST1 and ST2 say what went
;     wrong (no address mark, CRC error, sector not found...). The controller reads sector after sector up to the
;     track's last; with the MULTI-TRACK bit (80h: C6h) it goes on from head 0's last sector to head 1's first, so
;     one command reads to the end of the CYLINDER. The DMA chip ends the transfer when its count runs out (TC), and
;     that ends the command: the count says how many sectors are read.
;   WRITE DATA 45h (C5h multi-track), the same bytes and results as READ DATA, the data going the other way (the
;     8237 reads memory); ST1's bit 1 (NW) says the disk is write-protected (since step 11c: fdc_write.inc)
;
; WHOLE TRACKS. Decided 2026-12-10 (PLAN.md, "Speed, memory and the hard disk", phase 1a): a read is a RUN, from
; the sector asked for to the end of its cylinder (at most the track buffer's DISK_TRACK_SECTORS), in one READ DATA,
; into the track buffer (kernel/storage/disk.inc); the block cache keeps every block of it. Read one sector a
; command, each sector waited most of a turn of the disk (200 ms at 300 rpm) to come round under the head again; a
; cylinder read at once costs two turns for 18 or 36 sectors. A run that fails is tried again as the first two
; sectors alone (the block asked for), so a bad sector further on costs only the read-ahead.
; After a reset (the DOR's bit 2 low, then high) the controller interrupts once and wants four SENSE INTERRUPT
; STATUS, one for each drive it might have; then the data rate and SPECIFY again.
;
; THE MEDIA. The data rate depends on the disk, which the driver learns from its geometry (the BPB's sectors per
; track, in the blockdev_t): 9 a track is a 720 KB disk at 250 kbit/s, 18 a 1.44 MB disk at 500 kbit/s (fdc_media).
; Before the BPB has been read (fat_mount reads sector 0 with a geometry of 1), the rates are tried in the table's
; order until sector 1 of cylinder 0 reads; the rate that worked is kept for the drive and named by fdc_media_name.
;
; ERRORS. A read that fails (a bad status, no interrupt, the heads on the wrong cylinder) is tried FDC_TRIES times
; in all; before each new try the controller is reset and the drive recalibrated, as the BIOS did. A seek moves the
; heads only when they are on another cylinder (fdc_cylinder keeps where each drive's are).
;
; THE MOTOR. A motor takes about half a second to reach its speed, so it is left running after a read and switched
; off after FDC_MOTOR_IDLE_TICKS without one. Decided 2026-12-07: the switch-off is driven by the timer: storage_tick
; (kernel/storage/gate.inc) runs at every tick of kernel/drivers/pit.inc (pit_add_tick_hook) and counts the idle time down; the next read
; stops the count first, so the tick and the driver never write the DOR at the same time.
;
; THE BIOS. The BIOS's own timer handler (still called at 18.2 Hz from pit.inc, for the BIOS's time of day and the
; hard disk, which go through the BIOS until step 11) counts down the motor timeout at 0040:0040 and, when it
; reaches 0, writes 0Ch to the DOR: motors off, drive 0 selected. IBM's BIOS counts down whatever the count is, so a
; count of 0 only wraps round to FFh and reaches 0 again 14 seconds later. Decided 2026-12-07: storage_tick sets the
; count to FFh at every tick (100 a second), so the BIOS never gets to 0 and never touches the DOR; the BIOS's floppy
; state at 0040:003E-003F is not kept, and int 13h is closed to floppies (kernel/drivers/bios_disk.inc), so the
; BIOS never acts on it. The motor state the BIOS leaves (0040:003F bits 0-3: the boot sector's reads left drive
; 0's motor running) is taken over at fdc_init, so the first read need not wait for a spin-up.
;
; TWO DRIVES. Drive 0 is A:, drive 1 is B:; the DOR selects one (bits 0-1) and runs each one's motor (bits 4-5),
; and every command names its drive in its "drive" byte. Each drive keeps where its heads are (fdc_cylinder) and the
; kind of disk it last read (fdc_drive_media), as the two can hold different disks: the boot floppy (720 KB, 250
; kbit/s) in A: and a 1.44 MB pfs floppy (500 kbit/s) in B:. The data rate belongs to the controller, not the drive,
; so it is written to the CCR before every READ DATA (fdc_transfer), for the drive being read. A reset forgets both
; drives' heads; each is recalibrated at its next read. A disk with no geometry of its own (no BPB) is probed: read
; with one sector a track, sector 1 of cylinder 0 is tried at each rate, and fdc_drive_spt then names the kind that
; read (kernel/storage/disk.inc, disk_probe).
;
; THE PS/2. The commands and the registers above are the 765's and the 82077's, common to every PC. The PS/2 Model
; 30-286 adds status registers A and B at 3F0h/3F1h (not used here) and reads the disk-change line in 3F7h's bit 7
; the other way round from an AT (not used either: a disk change is not noticed, TECH_DEBT.md). On an 82077 in PS/2
; mode the DOR's bit 3 is ignored (IRQ and DMA are always on); it is set all the same.

FDC_DOR             equ 0x3F2
FDC_MSR             equ 0x3F4
FDC_FIFO            equ 0x3F5
FDC_CCR             equ 0x3F7
FDC_DOR_RUN         equ 0x04            ; clear: the controller is held in reset
FDC_DOR_DMA         equ 0x08            ; its IRQ and DMA requests reach the bus
FDC_DOR_MOTOR0      equ 0x10            ; drive n's motor: this shifted left by n
FDC_DOR_MOTORS      equ 0xF0
FDC_DOR_SELECT      equ 0x03
FDC_MSR_RQM         equ 0x80            ; the FIFO is ready
FDC_MSR_DIO         equ 0x40            ; the next byte goes to the CPU
FDC_CMD_SPECIFY     equ 0x03
FDC_CMD_RECALIBRATE equ 0x07
FDC_CMD_SENSE_INT   equ 0x08
FDC_CMD_SEEK        equ 0x0F
FDC_CMD_READ_MFM    equ 0x46            ; READ DATA (06h), double density (40h)
FDC_CMD_WRITE_MFM   equ 0x45            ; WRITE DATA (05h), double density
FDC_CMD_MULTI_TRACK equ 0x80            ; READ DATA (WRITE DATA) goes on from head 0 to head 1
FDC_SPECIFY_STEP    equ 0xDF            ; step rate Dh (3 ms at 500 kbit/s, 6 at 250), head unload Fh
FDC_SPECIFY_LOAD    equ 0x02            ; head load 1 (4 ms at 500 kbit/s), bit 0 clear: DMA
FDC_SIZE_512        equ 2               ; a sector is 128 << 2 bytes
FDC_GAP             equ 0x1B            ; the gap length of 3.5" disks (720 KB and 1.44 MB)
FDC_DATA_LENGTH     equ 0xFF            ; unused when the size is given
FDC_ST0_CODE        equ 0xC0            ; ST0's interrupt code: 00 a normal end
FDC_ST0_SEEK_END    equ 0x20            ; ST0: a seek or recalibrate ended
FDC_ST0_INVALID     equ 0x80            ; ST0 alone: no interrupt was waiting
FDC_RESULT_BYTES    equ 7
FDC_READ_BYTES      equ 9               ; READ DATA and its eight parameters
FDC_RESET_SENSES    equ 4               ; one SENSE INTERRUPT STATUS per drive after a reset
FDC_DRIVES          equ 2
FDC_HEADS           equ 2
FDC_MAX_CYLINDER    equ 0xFF            ; the command's cylinder is one byte
FDC_NO_CYLINDER     equ 0xFF            ; fdc_cylinder: where the heads are is not known (recalibrate)
FDC_TRIES           equ 3
FDC_RECAL_TRIES     equ 2               ; a 765 steps at most 77 times a RECALIBRATE; an 80-track drive may need 2
FDC_IRQ             equ 6
FDC_IRQ_TICKS       equ 2 * HZ          ; the longest a command may take (a seek across the disk and two turns)
FDC_IO_TICKS        equ HZ / 2          ; the longest the FIFO may stay not ready
FDC_SPINUP_TICKS    equ HZ / 2          ; a motor's spin-up
FDC_RESET_HOLD_TICKS equ 1              ; the reset bit is held low this long
FDC_SETTLE_TICKS    equ 2               ; the heads' settling after a seek (15 ms on 3.5" drives)
FDC_MOTOR_IDLE_TICKS equ 3 * HZ         ; a motor is switched off after this long without a read
FDC_RATE_500K       equ 0               ; CCR values
FDC_RATE_250K       equ 2
FDC_RATE_1M         equ 3
BDA_FLOPPY_MOTORS   equ 0x003F          ; the BIOS's floppy motor bits (bits 0-3: drives 0-3 running)
BDA_FLOPPY_COUNT    equ 0x0040          ; the BIOS's motor timeout, in its ticks
BDA_FLOPPY_COUNT_FULL equ 0xFF

; A kind of disk: its sectors per track, the data rate it is recorded at, and its name.
struc fdc_media_t
    .spt        resb 1
    .rate       resb 1                  ; the CCR value
    .name       resw 1
endstruc

        section .storage
; The kinds of disk, the order the rates are tried in when the geometry is not known yet: perdiaOS's own disk first.
; (In the storage segment: read with CS:. The names are the kernel's, for the banner.)
fdc_media:
        db 9, FDC_RATE_250K
        dw fdc_name_720k
        db 18, FDC_RATE_500K
        dw fdc_name_1440k
        db 15, FDC_RATE_500K
        dw fdc_name_1200k
        db 36, FDC_RATE_1M
        dw fdc_name_2880k
fdc_media_end:

        section .rodata
fdc_name_720k       db "720 KB, 250 kbit/s", 0
fdc_name_1440k      db "1.44 MB, 500 kbit/s", 0
fdc_name_1200k      db "1.2 MB, 500 kbit/s", 0
fdc_name_2880k      db "2.88 MB, 1 Mbit/s", 0

        section .bss
fdc_dor_value       resb 1              ; what was last written to the DOR (it cannot be read on an AT)
fdc_irq_seen        resb 1              ; set by fdc_irq; cleared before each command that interrupts
fdc_motor_ticks     resw 1              ; ticks until the motors go off (0: the count is stopped)
fdc_cylinder        resb FDC_DRIVES     ; the cylinder each drive's heads are on (FDC_NO_CYLINDER: not known)
fdc_drive_media     resw FDC_DRIVES     ; the fdc_media row each drive last read with (0: none yet)
fdc_drive           resb 1              ; the read under way: drive, cylinder, head and sector
fdc_track           resb 1
fdc_head            resb 1
fdc_sector          resb 1
fdc_count           resb 1              ; the sectors the run reads (or writes)
fdc_writing         resb 1              ; 1: the run under way is a WRITE DATA (fdc_write.inc)
        alignb 2
fdc_offset          resw 1              ; where the run is in the track buffer (a write's later commands: not 0)
fdc_command         resb FDC_READ_BYTES ; the READ DATA command being sent
fdc_result          resb FDC_RESULT_BYTES

        section .storage

; fdc_init: take the floppy controller over from the BIOS: the motors it left running, then a reset. Its interrupt
; and the timer's tick are set up before (storage_init, kernel/storage/gate.inc). A controller that does not answer
; is not an error here: every read from it then fails with EIO.
;   in:  nothing (the timer runs; IRQ 6 reaches fdc_irq)
;   out: nothing
fdc_init:
        push ax
        push bx
        push cx
        push dx
        push es
        mov word [fdc_cylinder], FDC_NO_CYLINDER | FDC_NO_CYLINDER << 8
        mov ax, BDA_SEGMENT
        mov es, ax
        pushf
        cli
        mov al, [es:BDA_FLOPPY_MOTORS]  ; the motors the BIOS left running, into the DOR's bits 4-7
        and al, FDC_DOR_MOTORS >> 4
        mov cl, 4
        shl al, cl
        or al, FDC_DOR_RUN | FDC_DOR_DMA
        mov [fdc_dor_value], al
        mov word [fdc_motor_ticks], FDC_MOTOR_IDLE_TICKS
        popf
        call fdc_reset
        pop es
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; fdc_write_dor: write the DOR, keeping a copy of what was written.
;   in:  AL = the value
;   out: nothing
fdc_write_dor:
        push dx
        mov [fdc_dor_value], al
        mov dx, FDC_DOR
        out dx, al
        pop dx
        ret

; fdc_reset: reset the controller: the DOR's reset bit low then high, the interrupt that follows and its four
; SENSE INTERRUPT STATUS, then SPECIFY. Every drive must be recalibrated after it.
;   in:  nothing
;   out: CF clear; or CF set when the controller does not answer
fdc_reset:
        push ax
        push cx
        push dx
        mov word [fdc_cylinder], FDC_NO_CYLINDER | FDC_NO_CYLINDER << 8
        mov byte [fdc_irq_seen], 0
        mov al, [fdc_dor_value]
        and al, ~FDC_DOR_RUN & 0xFF     ; (the IRQ gate stays open: the interrupt that ends the reset needs it)
        call fdc_write_dor
        mov ax, FDC_RESET_HOLD_TICKS    ; hold it (a few microseconds would do), touching no register: QEMU
        xor dx, dx                      ; takes a read of the MSR as the end of the reset
        KCALL pit_wait
        mov al, [fdc_dor_value]
        or al, FDC_DOR_RUN | FDC_DOR_DMA
        call fdc_write_dor
        call fdc_wait_irq
        jc .done
        mov cx, FDC_RESET_SENSES
.sense: call fdc_sense_int
        jc .done
        loop .sense
        mov al, FDC_CMD_SPECIFY
        call fdc_send
        jc .done
        mov al, FDC_SPECIFY_STEP
        call fdc_send
        jc .done
        mov al, FDC_SPECIFY_LOAD
        call fdc_send
.done:  pop dx
        pop cx
        pop ax
        ret

; fdc_wait_irq: wait for the controller's interrupt, resting the CPU with HLT, for at most FDC_IRQ_TICKS.
;   in:  nothing
;   out: CF clear (and fdc_irq_seen cleared); or CF set when no interrupt came in time
fdc_wait_irq:
        push ax
        push bx
        push dx
        KCALL pit_jiffies
        mov bx, ax                      ; BX = when the wait started (the low word is enough for a short wait)
.check: cli                             ; the flag and the HLT with no interrupt in between ...
        cmp byte [fdc_irq_seen], 0
        jne .seen
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, FDC_IRQ_TICKS
        jae .late
        sti                             ; ... STI lets interrupts in only after the next instruction: HLT
        hlt
        jmp .check
.seen:  mov byte [fdc_irq_seen], 0
        sti
        clc
        jmp .done
.late:  sti
        stc
.done:  pop dx
        pop bx
        pop ax
        ret

; fdc_wait_fifo: wait until the FIFO is ready for a byte going one way.
;   in:  AH = the MSR's DIO bit wanted (FDC_MSR_DIO: to the CPU; 0: to the controller)
;   out: CF clear; or CF set when it stays not ready for FDC_IO_TICKS
fdc_wait_fifo:
        push ax
        push bx
        push cx
        push dx
        mov cl, ah
        or cl, FDC_MSR_RQM              ; CL = the RQM and DIO bits wanted
        KCALL pit_jiffies
        mov bx, ax
.poll:  mov dx, FDC_MSR
        in al, dx
        and al, FDC_MSR_RQM | FDC_MSR_DIO
        cmp al, cl
        je .ready
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, FDC_IO_TICKS
        jb .poll
        stc
        jmp .done
.ready: clc
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; fdc_send: give the controller one byte of a command.
;   in:  AL = the byte
;   out: CF clear; or CF set when the controller does not take it
fdc_send:
        push ax
        push dx
        mov dl, al
        xor ah, ah
        call fdc_wait_fifo
        jc .done
        mov al, dl
        mov dx, FDC_FIFO
        out dx, al
.done:  pop dx
        pop ax
        ret

; fdc_receive: take one result byte from the controller.
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set when none comes
fdc_receive:
        push dx
        mov dl, ah
        mov ah, FDC_MSR_DIO
        call fdc_wait_fifo
        mov ah, dl
        jc .done
        mov dx, FDC_FIFO
        in al, dx
.done:  pop dx
        ret

; fdc_sense_int: SENSE INTERRUPT STATUS: why the controller interrupted.
;   in:  nothing
;   out: CF clear, AL = ST0 and AH = the cylinder the heads are on; or CF set when the controller does not answer
fdc_sense_int:
        mov al, FDC_CMD_SENSE_INT
        call fdc_send
        jc .done
        call fdc_receive
        jc .done
        cmp al, FDC_ST0_INVALID         ; nothing was waiting: ST0 is the only byte
        je .done
        mov ah, al
        call fdc_receive
        xchg al, ah
.done:  ret

; fdc_send_bytes: give the controller a whole command.
;   in:  SI = the bytes, CX = how many
;   out: CF clear; or CF set when the controller does not take one
fdc_send_bytes:
        push ax
        push cx
        push si
.next:  lodsb
        call fdc_send
        jc .done
        loop .next
.done:  pop si
        pop cx
        pop ax
        ret

; fdc_drive_byte: the byte that names drive and head in a command: head * 4 + drive.
;   in:  nothing (fdc_drive, fdc_head)
;   out: AL = the byte
fdc_drive_byte:
        mov al, [fdc_head]
        shl al, 1
        shl al, 1
        or al, [fdc_drive]
        ret

; fdc_read_run: read a run of sectors from a floppy drive into the track buffer (KTAB_SEG:disk_track): from an
; LBA to the end of its cylinder at most, in one READ DATA (disk_read_run sends floppies here). A run that fails is
; tried once more as the first two sectors alone (or the one, when one was asked for).
;   in:  SI = the blockdev_t, DX:AX = the LBA, CX = the most sectors wanted (1 to DISK_TRACK_SECTORS)
;   out: CF clear and CX = the sectors read (from 1 to the CX given); or CF set and AX = EIO
fdc_read_run:
        push bx
        push dx
        push di
        push ax                         ; (kept, unless an error comes back in it)
        call fdc_run_setup
        jc .eio
        call fdc_motor_on
        mov ax, [si + blockdev_t.spt]
        call fdc_media_find             ; BX = the kind of disk its geometry says
        jc .probe
        call fdc_tries
        jnc .read
        cmp byte [fdc_count], 2         ; a run that failed: the block asked for alone
        jbe .read                       ; (CF still set)
        mov byte [fdc_count], 2
        call fdc_tries
        jmp .read
.probe: mov bx, fdc_media               ; not known yet: each data rate in turn
.rate:  call fdc_tries
        jnc .read
        add bx, fdc_media_t_size
        cmp bx, fdc_media_end
        jb .rate
        stc
.read:  call fdc_motor_idle             ; (keeps CF)
        jc .eio
        mov ax, bx                      ; the kind of disk that read, kept for the drive
        mov bl, [fdc_drive]
        xor bh, bh
        shl bx, 1
        mov [fdc_drive_media + bx], ax
        mov cl, [fdc_count]
        xor ch, ch
        pop ax
        clc
        jmp .done
.eio:   add sp, 2                       ; the caller's AX: the error comes back instead
        mov ax, EIO
        stc
.done:  pop di
        pop dx
        pop bx
        ret

; fdc_run_setup: the run under way, from an LBA: its drive, cylinder, head and first sector, and how many sectors it
; takes: to the end of its cylinder at most, and at most the number asked for.
;   in:  SI = the blockdev_t, DX:AX = the LBA, CX = the most sectors wanted (1 to DISK_TRACK_SECTORS)
;   out: CF clear (fdc_drive, fdc_track, fdc_head, fdc_sector and fdc_count set); or CF set when the sector is not on
;        a floppy drive's disk
fdc_run_setup:
        push ax
        push bx
        push cx
        push dx
        push di
        mov di, cx                      ; DI = the most sectors wanted
        call disk_chs                   ; CX = the cylinder, DH = the head, DL = the sector
        mov bl, [si + blockdev_t.drive]
        cmp bl, FDC_DRIVES
        jae .bad
        cmp cx, FDC_MAX_CYLINDER
        ja .bad
        cmp dh, FDC_HEADS
        jae .bad
        mov [fdc_drive], bl
        mov [fdc_track], cl
        mov [fdc_head], dh
        mov [fdc_sector], dl
        mov al, dh                      ; the sectors from it to the cylinder's end: spt * heads - (head * spt +
        mul byte [si + blockdev_t.spt]  ; sector - 1) (AX = head * spt)
        xor dh, dh
        add ax, dx
        dec ax                          ; AX = the sectors before it in its cylinder
        mov cx, ax
        mov al, [si + blockdev_t.spt]
        mul byte [si + blockdev_t.heads]
        sub ax, cx                      ; AX = the sectors from it on
        cmp ax, di
        jbe .count
        mov ax, di
.count: mov [fdc_count], al
        clc
        jmp .done
.bad:   stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; fdc_media_find: the kind of disk with a number of sectors per track.
;   in:  AX = the sectors per track
;   out: CF clear and BX = its fdc_media row; or CF set when no kind has that many
fdc_media_find:
        mov bx, fdc_media
.next:  cmp ah, 0
        jne .none
        cmp al, [cs:bx + fdc_media_t.spt]
        je .found
        add bx, fdc_media_t_size
        cmp bx, fdc_media_end
        jb .next
.none:  stc
        ret
.found: clc
        ret

; fdc_drive_spt: the sectors per track of the kind of disk a drive last read (as its data rate was found), for a
; disk that does not carry its geometry (a pfs floppy: kernel/storage/disk.inc, disk_probe).
;   in:  AL = the drive
;   out: CF clear and AX = the sectors per track; or CF set when the drive has not been read by this driver
fdc_drive_spt:
        push bx
        cmp al, FDC_DRIVES
        jae .none
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov bx, [fdc_drive_media + bx]
        test bx, bx
        jz .none
        mov al, [cs:bx + fdc_media_t.spt]
        xor ah, ah
        clc
        jmp .done
.none:  stc
.done:  pop bx
        ret

; fdc_media_name: what kind of disk a drive last read, and at what rate, as text ("720 KB, 250 kbit/s").
;   in:  AL = the drive
;   out: CF clear and SI = the text; or CF set when the drive has not been read by this driver
fdc_media_name:
        push bx
        cmp al, FDC_DRIVES
        jae .none
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov bx, [fdc_drive_media + bx]
        test bx, bx
        jz .none
        mov si, [cs:bx + fdc_media_t.name]  ; (the name is in the kernel's .rodata)
        clc
        jmp .done
.none:  stc
.done:  pop bx
        ret

; fdc_motor_on: select the drive of the read under way and run its motor, waiting for it to spin up if it was not
; running. Stops the idle count, so the timer does not switch the motor off during the read.
;   in:  nothing (fdc_drive)
;   out: nothing
fdc_motor_on:
        push ax
        push cx
        push dx
        pushf
        cli
        mov word [fdc_motor_ticks], 0
        mov cl, [fdc_drive]
        mov ah, FDC_DOR_MOTOR0
        shl ah, cl                      ; AH = the drive's motor bit
        mov al, [fdc_dor_value]
        mov dl, al                      ; DL = the DOR as it was
        and al, ~FDC_DOR_SELECT & 0xFF
        or al, cl
        or al, ah
        call fdc_write_dor
        popf
        test dl, ah
        jnz .done                       ; it was running already
        mov ax, FDC_SPINUP_TICKS
        xor dx, dx
        KCALL pit_wait
.done:  pop dx
        pop cx
        pop ax
        ret

; fdc_motor_idle: start the count after which the timer switches the motors off.
;   in:  nothing
;   out: nothing; every flag kept
fdc_motor_idle:
        pushf
        cli
        mov word [fdc_motor_ticks], FDC_MOTOR_IDLE_TICKS
        popf
        ret

; fdc_tries: read (or, with fdc_writing set, write) the run under way, trying again after a reset when it fails.
;   in:  BX = the fdc_media row (the data rate and the track's last sector)
;   out: CF clear; or CF set when every try failed
fdc_tries:
        push cx
        mov cx, FDC_TRIES
.try:   call fdc_seek
        jc .failed
        call fdc_transfer
        jnc .done
.failed:
        dec cx
        jz .give_up
        call fdc_reset                  ; forgets where the heads are: the next seek recalibrates first
        jmp .try
.give_up:
        stc
.done:  pop cx
        ret

; fdc_recalibrate: move the heads of the read's drive to cylinder 0, where the drive's track-0 sensor tells the
; controller it is; from then on fdc_cylinder knows where they are.
;   in:  nothing (fdc_drive)
;   out: CF clear; or CF set when it fails
fdc_recalibrate:
        push ax
        push bx
        push cx
        mov bl, [fdc_drive]
        xor bh, bh
        mov cx, FDC_RECAL_TRIES
.try:   mov byte [fdc_irq_seen], 0
        mov al, FDC_CMD_RECALIBRATE
        call fdc_send
        jc .done
        mov al, bl
        call fdc_send
        jc .done
        call fdc_wait_irq
        jc .done
        call fdc_sense_int
        jc .done
        test al, FDC_ST0_CODE           ; a 765 gives up after 77 steps: an 80-track drive may need another
        jnz .again
        test ah, ah
        jnz .again
        mov [fdc_cylinder + bx], ah
        clc
        jmp .done
.again: loop .try
        stc
.done:  pop cx
        pop bx
        pop ax
        ret

; fdc_seek: move the heads of the read's drive to its cylinder, unless they are there; recalibrate first when
; where they are is not known.
;   in:  nothing (fdc_drive, fdc_track, fdc_head)
;   out: CF clear; or CF set when it fails
fdc_seek:
        push ax
        push bx
        push dx
        mov bl, [fdc_drive]
        xor bh, bh
        cmp byte [fdc_cylinder + bx], FDC_NO_CYLINDER
        jne .known
        call fdc_recalibrate
        jc .done
.known: mov al, [fdc_track]
        cmp al, [fdc_cylinder + bx]
        je .done                        ; (CF clear: equal)
        mov byte [fdc_irq_seen], 0
        mov al, FDC_CMD_SEEK
        call fdc_send
        jc .done
        call fdc_drive_byte
        call fdc_send
        jc .done
        mov al, [fdc_track]
        call fdc_send
        jc .done
        call fdc_wait_irq
        jc .done
        call fdc_sense_int
        jc .done
        test al, FDC_ST0_CODE
        jnz .failed
        cmp ah, [fdc_track]
        jne .failed
        mov [fdc_cylinder + bx], ah
        mov ax, FDC_SETTLE_TICKS
        xor dx, dx
        KCALL pit_wait
        clc
        jmp .done
.failed:
        stc
.done:  pop dx
        pop bx
        pop ax
        ret

; fdc_transfer: one READ DATA of the run under way (fdc_count sectors into the track buffer, at fdc_offset), or one
; WRITE DATA when fdc_writing is set (out of it), the heads being on its cylinder: the data rate, the DMA channel, the
; command (multi-track when the run goes on to head 1), the interrupt at its end and the seven result bytes, which
; must say all went well.
;   in:  BX = the fdc_media row
;   out: CF clear; or CF set when the read failed
fdc_transfer:
        push ax
        push cx
        push dx
        push si
        mov al, [cs:bx + fdc_media_t.rate]
        mov dx, FDC_CCR
        out dx, al
        mov cl, [fdc_count]             ; the DMA count: the run's bytes, which end the command
        xor ch, ch
        shl cx, 9
        mov ax, disk_track              ; the track buffer's physical address (in the kernel's tables)
        add ax, [fdc_offset]
        add ax, KTAB_BASE & 0xFFFF
        mov dl, KTAB_BASE >> 16
        adc dl, 0
        cmp byte [fdc_writing], 0
        jne .to_disk
        call dma_setup_read
        mov al, FDC_CMD_READ_MFM
        jmp .chosen
.to_disk:
        call dma_setup_write
        mov al, FDC_CMD_WRITE_MFM
.chosen:
        cmp byte [fdc_head], 0          ; past head 0's last sector: on to head 1 (multi-track)
        jne .command
        mov ah, [cs:bx + fdc_media_t.spt]
        sub ah, [fdc_sector]
        inc ah                          ; AH = the sectors left on head 0's track
        cmp ah, [fdc_count]
        jae .command
        or al, FDC_CMD_MULTI_TRACK
.command:
        mov [fdc_command], al
        call fdc_drive_byte
        mov [fdc_command + 1], al
        mov al, [fdc_track]
        mov [fdc_command + 2], al
        mov al, [fdc_head]
        mov [fdc_command + 3], al
        mov al, [fdc_sector]
        mov [fdc_command + 4], al
        mov byte [fdc_command + 5], FDC_SIZE_512
        mov al, [cs:bx + fdc_media_t.spt]   ; the track's last sector (the DMA's count may end the read before it)
        mov [fdc_command + 6], al
        mov byte [fdc_command + 7], FDC_GAP
        mov byte [fdc_command + 8], FDC_DATA_LENGTH
        mov byte [fdc_irq_seen], 0
        mov si, fdc_command
        mov cx, FDC_READ_BYTES
        call fdc_send_bytes
        jc .done
        call fdc_wait_irq
        jc .done
        mov si, fdc_result
        mov cx, FDC_RESULT_BYTES
.result:
        call fdc_receive
        jc .done
        mov [si], al
        inc si
        loop .result
        test byte [fdc_result], FDC_ST0_CODE    ; ST0: a normal end
        jnz .failed
        mov al, [fdc_result + 1]        ; ST1 and ST2: no error bit
        or al, [fdc_result + 2]
        jnz .failed
        clc
        jmp .done
.failed:
        stc
.done:  pop si
        pop dx
        pop cx
        pop ax
        ret
