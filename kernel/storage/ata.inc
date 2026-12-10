; kernel/storage/ata.inc: an AT's hard disk controller (ATA, also called IDE), driven by the CPU (PIO), with no interrupt.
;
; Job: read and write runs of sectors of an ATA disk for kernel/storage/hd.inc. perdiaOS's own machine has none (its
; disk is XTA: kernel/storage/xta.inc); QEMU has no XTA controller, and gives its -hda disk on an ATA channel, so this
; driver is what the short check runs, and every step of the install is tested with it (decided 2026-12-10, PLAN.md,
; step 11's plan). The drive, as an XTA drive, carries its controller; the AT's first channel has eight registers at
; 1F0h-1F7h and one at 3F6h:
;   1F0h  DATA          the sector's bytes, a word at a time (IN and OUT of 16 bits: 256 for a sector)
;   1F1h  ERROR         (read) why a command failed
;   1F2h  COUNT         the sectors of the command (0 would be 256)
;   1F3h  SECTOR        the sector (from 1); with LBA, the LBA's bits 0-7
;   1F4h, 1F5h  CYLINDER  low and high byte; with LBA, its bits 8-15 and 16-23
;   1F6h  DRIVE/HEAD    bits 5 and 7 always set, bit 6 LBA, bit 4 the drive (0: the master), bits 0-3 the head; with
;                       LBA, the LBA's bits 24-27 (A0h: the master by CHS; E0h: by LBA)
;   1F7h  STATUS (read): bit 7 BSY (busy: no other bit means anything), 6 DRDY (ready), 5 DF (drive fault), 3 DRQ
;                       (a sector's words may move), 0 ERR; COMMAND (written)
;   3F6h  CONTROL (written): bit 1 nIEN (no interrupt), bit 2 SRST (reset the channel); reading it gives the status
;                       without the side effects of 1F7h (the "alternate status"), used here for a short delay
; The commands: IDENTIFY DEVICE (ECh: 256 words that describe the drive: word 1 its cylinders, 3 its heads, 6 its
; sectors per track, 49 bit 9 LBA supported, 60-61 the sectors by LBA), READ SECTORS (20h) and WRITE SECTORS (30h):
; the registers are written, then the command; for each sector the drive sets DRQ when its 512 bytes are ready to
; move (BSY clear), and the CPU reads or writes them with REP INSW or REP OUTSW (the 286 has them, the 8086 had not).
;
; Decided 2026-12-10: POLLED, not by interrupt. nIEN is set, so the drive never raises IRQ 14, and the CPU watches
; STATUS (with a limit: ATA_TICKS). The CPU moves every byte itself in either case (no DMA on this channel), so an
; interrupt would save only the wait for the drive, which QEMU does not make; and the XTA driver, which the PS/2 uses,
; has the interrupt. LBA28 addresses are used when the drive takes them (all of QEMU's), else CHS from its geometry.
; A drive that sets ERR or DF fails the command; hd_try (kernel/storage/hd.inc) resets the channel (SRST) and tries
; again. FLUSH CACHE (E7h) is not sent after a write: QEMU writes its image at once (TECH_DEBT.md TD-451).

ATA_DATA            equ 0x1F0
ATA_COUNT           equ 0x1F2
ATA_SECTOR          equ 0x1F3           ; and LBA bits 0-7; 1F4h, 1F5h follow
ATA_DRIVE_HEAD      equ 0x1F6
ATA_STATUS          equ 0x1F7           ; read
ATA_COMMAND         equ 0x1F7           ; written
ATA_CONTROL         equ 0x3F6           ; written; read: the alternate status
ATA_SELECT_CHS      equ 0xA0            ; the master, by cylinder, head and sector
ATA_SELECT_LBA      equ 0xE0            ; the master, by LBA (bits 24-27 in the low nibble)
ATA_LBA_TOP_MASK    equ 0x0F
ATA_STATUS_BSY      equ 0x80
ATA_STATUS_DF       equ 0x20
ATA_STATUS_DRQ      equ 0x08
ATA_STATUS_ERR      equ 0x01
ATA_STATUS_NONE     equ 0xFF            ; what an empty bus reads: no controller
ATA_CONTROL_NIEN    equ 0x02
ATA_CONTROL_SRST    equ 0x04
ATA_CMD_IDENTIFY    equ 0xEC
ATA_CMD_READ        equ 0x20
ATA_CMD_WRITE       equ 0x30
ATA_PROBE_COUNT     equ 0x55            ; written to COUNT and SECTOR and read back: a controller keeps them
ATA_PROBE_SECTOR    equ 0xAA
ATA_ID_CYLINDERS    equ 1 * 2           ; IDENTIFY's words, as byte offsets
ATA_ID_HEADS        equ 3 * 2
ATA_ID_SPT          equ 6 * 2
ATA_ID_CAPS         equ 49 * 2          ; its bit 9: LBA
ATA_ID_CAPS_LBA     equ 0x02            ; (in the word's high byte)
ATA_ID_LBA_SECTORS  equ 60 * 2
ATA_DEFAULT_HEADS   equ 16              ; a drive that gives no geometry (only an LBA count): the BIOSes' translation
ATA_DEFAULT_SPT     equ 63
ATA_DELAY_READS     equ 4               ; four reads of the alternate status: the 400 ns a drive needs after a command
ATA_TICKS           equ 2 * HZ          ; the longest a drive may stay busy
ATA_RESET_HOLD_TICKS equ 1

        section .storage

; ata_probe: is there an ATA drive on the first channel? Select the master; its registers must keep what is written;
; then IDENTIFY, which a hard disk answers with 256 words (a CD drive refuses it): its geometry and size.
;   in:  nothing
;   out: CF clear, hd_lba, hd_dev's geometry, hd_cylinders and hd_sectors set (hd_type 0); or CF set (none)
ata_probe:
        pusha
        push es
        mov dx, ATA_CONTROL
        mov al, ATA_CONTROL_NIEN
        out dx, al
        mov dx, ATA_DRIVE_HEAD
        mov al, ATA_SELECT_CHS
        out dx, al
        call ata_delay
        mov dx, ATA_STATUS
        in al, dx
        cmp al, ATA_STATUS_NONE
        je .none                        ; nothing answers at 1F7h
        mov dx, ATA_COUNT
        mov al, ATA_PROBE_COUNT
        out dx, al
        inc dx
        mov al, ATA_PROBE_SECTOR
        out dx, al
        in al, dx
        cmp al, ATA_PROBE_SECTOR
        jne .none
        dec dx
        in al, dx
        cmp al, ATA_PROBE_COUNT
        jne .none
        call ata_wait_idle
        jc .none
        mov dx, ATA_COMMAND
        mov al, ATA_CMD_IDENTIFY
        out dx, al
        call ata_delay
        mov dx, ATA_STATUS
        in al, dx
        test al, al
        jz .none                        ; no drive there
        call ata_wait_data
        jc .none
        push KTAB_SEG                   ; its 256 words into the track buffer
        pop es
        mov di, disk_track
        mov cx, DISK_SECTOR_WORDS
        mov dx, ATA_DATA
        rep insw
        mov bx, disk_track
        mov ax, [es:bx + ATA_ID_CYLINDERS]
        mov [hd_cylinders], ax
        mov cx, [es:bx + ATA_ID_HEADS]
        mov ax, [es:bx + ATA_ID_SPT]
        test cx, cx
        jz .default
        test ax, ax
        jnz .geometry
.default:
        mov cx, ATA_DEFAULT_HEADS
        mov ax, ATA_DEFAULT_SPT
.geometry:
        mov [hd_dev + blockdev_t.heads], cx
        mov [hd_dev + blockdev_t.spt], ax
        mov byte [hd_type], 0
        test byte [es:bx + ATA_ID_CAPS + 1], ATA_ID_CAPS_LBA
        jz .chs
        mov byte [hd_lba], 1
        mov ax, [es:bx + ATA_ID_LBA_SECTORS]
        mov dx, [es:bx + ATA_ID_LBA_SECTORS + 2]
        jmp .size
.chs:   mov byte [hd_lba], 0
        mul cx                          ; DX:AX = spt * heads (DX 0)
        mul word [hd_cylinders]         ; DX:AX = the sectors
.size:  mov [hd_sectors], ax
        mov [hd_sectors + 2], dx
        or ax, dx
        jz .none                        ; a drive of no sectors
        pop es
        popa
        clc
        ret
.none:  pop es
        popa
        stc
        ret

; ata_delay: the 400 ns a drive may take to show a command's BSY: four reads of the alternate status.
;   in:  nothing
;   out: nothing
ata_delay:
        push ax
        push cx
        push dx
        mov dx, ATA_CONTROL
        mov cx, ATA_DELAY_READS
.read:  in al, dx
        loop .read
        pop dx
        pop cx
        pop ax
        ret

; ata_wait_idle: wait until the drive is not busy.
;   in:  nothing
;   out: CF clear and AL = its status; or CF set after ATA_TICKS
ata_wait_idle:
        push bx
        push dx
        KCALL pit_jiffies
        mov bx, ax
.poll:  mov dx, ATA_STATUS
        in al, dx
        test al, ATA_STATUS_BSY
        jz .done                        ; (CF clear)
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, ATA_TICKS
        jb .poll
        stc
.done:  pop dx
        pop bx
        ret

; ata_wait_data: wait until a sector's words may move: not busy, no error, DRQ set.
;   in:  nothing
;   out: CF clear; or CF set (an error, a fault, no DRQ, or the drive stayed busy) (AL changed)
ata_wait_data:
        call ata_wait_idle
        jc .done
        test al, ATA_STATUS_ERR | ATA_STATUS_DF
        jnz .failed
        test al, ATA_STATUS_DRQ
        jnz .done                       ; (CF clear)
.failed:
        stc
.done:  ret

; ata_reset: reset the channel (SRST held for a tick), interrupts left off, and wait until the drive is ready again.
;   in:  nothing
;   out: CF clear; or CF set when it stays busy
ata_reset:
        push ax
        push dx
        mov dx, ATA_CONTROL
        mov al, ATA_CONTROL_SRST | ATA_CONTROL_NIEN
        out dx, al
        mov ax, ATA_RESET_HOLD_TICKS
        xor dx, dx
        KCALL pit_wait
        mov dx, ATA_CONTROL
        mov al, ATA_CONTROL_NIEN
        out dx, al
        call ata_delay
        call ata_wait_idle
        pop dx
        pop ax
        ret

; ata_transfer: one command: read or write sectors from an LBA, a sector at a time through DATA, from or into the
; track buffer.
;   in:  BL = HD_READ or HD_WRITE, DX:AX = the LBA, CX = the sectors (1 to DISK_TRACK_SECTORS)
;   out: CF clear; or CF set and AX = EIO
ata_transfer:
        pusha
        push ds
        push es
        mov bp, cx                      ; BP = the sectors
        mov si, ax                      ; DI:SI = the LBA
        mov di, dx
        call ata_wait_idle
        jc .failed
        mov dx, ATA_COUNT
        mov al, cl
        out dx, al
        cmp byte [hd_lba], 0
        je .chs
        mov ax, si                      ; LBA: bits 0-7, 8-15, 16-23 in 1F3h-1F5h, 24-27 in 1F6h
        inc dx
        out dx, al
        mov al, ah
        inc dx
        out dx, al
        mov ax, di
        inc dx
        out dx, al
        mov al, ah
        and al, ATA_LBA_TOP_MASK
        or al, ATA_SELECT_LBA
        inc dx
        out dx, al
        jmp .command
.chs:   mov ax, si
        mov dx, di
        push si
        mov si, hd_dev
        call disk_chs                   ; CX = the cylinder, DH = the head, DL = the sector
        pop si
        mov al, dl
        mov ah, dh
        mov dx, ATA_SECTOR
        out dx, al
        mov al, cl
        inc dx
        out dx, al
        mov al, ch
        inc dx
        out dx, al
        mov al, ah
        or al, ATA_SELECT_CHS
        inc dx
        out dx, al
.command:
        mov al, ATA_CMD_READ
        cmp bl, HD_WRITE
        jne .send
        mov al, ATA_CMD_WRITE
.send:  mov dx, ATA_COMMAND
        out dx, al
        push KTAB_SEG                   ; the track buffer: ES for INSW, DS for OUTSW
        pop es
        mov di, disk_track
.sector:
        call ata_delay
        call ata_wait_data
        jc .failed
        mov cx, DISK_SECTOR_WORDS
        mov dx, ATA_DATA
        cmp bl, HD_WRITE
        je .write
        rep insw                        ; ES:DI: the sector's words in
        jmp .next
.write: push ds
        push es
        pop ds
        mov si, di
        rep outsw                       ; DS:SI: the sector's words out
        mov di, si
        pop ds
.next:  dec bp
        jnz .sector
        cmp bl, HD_WRITE
        jne .ok
        call ata_delay                  ; a write ends when the drive has taken the last sector
        call ata_wait_idle
        jc .failed
        test al, ATA_STATUS_ERR | ATA_STATUS_DF
        jnz .failed
.ok:    pop es
        pop ds
        popa
        clc
        ret
.failed:
        pop es
        pop ds
        popa
        mov ax, EIO
        stc
        ret
