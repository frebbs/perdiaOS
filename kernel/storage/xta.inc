; kernel/storage/xta.inc: the IBM PS/2 Model 30-286's own hard disk controller (XTA), driven by DMA and its interrupt.
;
; Job: read and write runs of sectors of the PS/2's hard disk for kernel/storage/hd.inc. XTA ("XT attachment") is the
; first IDE: the drive carries its own controller, and the machine's board has only a small adapter that passes
; bytes between the bus and the drive. IBM's version on the PS/1 and the PS/2 Models 25, 30 and 30-286 has four
; registers at 320h-324h and a protocol of BLOCKS of bytes; IBM's technical references describe it, and 86Box
; emulates it (src/disk/hdc_xta_ps1.c, the "internal" hard disk controller of the ibmps2_m30_286 machine, whose
; registers, blocks and status bits this driver follows):
;   320h  DATA      (read and write) the bytes of a block, one at a time
;   322h  ASR       (read) attachment status: bit 0 transfer enabled, 1 INTERRUPT REQUEST, 2 BUSY, 3 direction (to
;                   the CPU), 4 DATA REQUEST (a byte may go through DATA)
;         ACR       (written) attachment control: bit 0 DMA enabled, 1 interrupt enabled, 7 RESET
;   324h  ISR       (read) interrupt status, cleared by the read: bit 0 equipment check, 1 error recovery used (a
;                   sector corrected: not an error), 5 command rejected, 6 invalid command, 7 TERMINATION (the
;                   command ended with an error)
;         ATTENTION (written): bit 4 DATA (the command's data may move), 5 SSB (send the sense summary block), 7
;                   CCB (a command control block follows)
; A COMMAND is a 6-byte COMMAND CONTROL BLOCK (CCB), written byte by byte through DATA after ATTENTION's CCB bit,
; each byte when ASR shows DATA REQUEST:
;   byte 0  the command in bits 4-7 (1 READ, 9 WRITE), bit 2 AUTO-SEEK (move the heads to the cylinder first),
;           bit 0 ECC (the sectors carry a 48-bit error-correcting code: 86Box's images are checked with it, and a
;           read without the bit fails on every sector)
;   byte 1  the head in bits 4-7, the cylinder's bits 8-9 in bits 0-1
;   byte 2  the cylinder's bits 0-7;  byte 3  the sector (from 1);  byte 4  02h;  byte 5  the count of sectors
; Then ATTENTION's DATA bit lets the data move: by DMA, channel 3 of the 8237 (kernel/storage/dma.inc), a sector of
; 512 bytes at a time into or out of the track buffer, the controller stepping from sector to sector, head to head
; and cylinder to cylinder by itself, as many as the count. At the end BUSY drops and INTERRUPT REQUEST rises, with
; IRQ 14 when the ACR enabled it; ISR then says how it went.
; The SENSE SUMMARY BLOCK (SSB, 14 bytes, read through DATA after ATTENTION's SSB bit) holds the drive's state; its
; byte 12 is the drive's IBM TYPE (9 for the PS/2 Model 30-286's 112 MB drive: 900 cylinders, 15 heads, 17 sectors
; a track), which xta_types turns into the geometry; after a reset the controller makes it afresh.
;
; WAITING. A command's end is read from the ASR (BUSY clear and INTERRUPT REQUEST set); between two looks the CPU
; rests with HLT, which IRQ 14 ends as soon as the controller is done (hd_irq, kernel/storage/gate.inc, only answers
; the interrupt) and the timer's tick at the latest: so a lost interrupt costs 10 ms, not the command. Each wait has
; a limit (XTA_IO_TICKS for a byte of a block, XTA_COMMAND_TICKS for a command), after which the command failed and
; hd_try (kernel/storage/hd.inc) resets the controller and tries again.
;
; NOT TESTED in QEMU, which has no XTA controller: the short check runs the ATA driver. This one runs on the PS/2 in
; 86Box only (tools/ps2_check.py's hda row, and the banner's "hda:" line, which prints what the controller reported).

XTA_DATA            equ 0x320
XTA_ASR             equ 0x322           ; read
XTA_ACR             equ 0x322           ; written
XTA_ISR             equ 0x324           ; read
XTA_ATTENTION       equ 0x324           ; written
XTA_ASR_INT_REQ     equ 0x02
XTA_ASR_BUSY        equ 0x04
XTA_ASR_DATA_REQ    equ 0x10
XTA_ASR_NONE        equ 0xFF            ; what an empty bus reads: no controller
XTA_ACR_DMA         equ 0x01
XTA_ACR_INT         equ 0x02
XTA_ACR_RESET       equ 0x80
XTA_ISR_ERRORS      equ 0xE1            ; termination, invalid command, command rejected, equipment check
XTA_ATTN_DATA       equ 0x10
XTA_ATTN_SSB        equ 0x20
XTA_ATTN_CCB        equ 0x80
XTA_CMD_READ        equ 0x15            ; READ (1) << 4, AUTO-SEEK (04h), ECC (01h)
XTA_CMD_WRITE       equ 0x95            ; WRITE (9) << 4, AUTO-SEEK, ECC
XTA_CCB_SIZE        equ 6
XTA_CCB_FIXED       equ 0x02            ; the CCB's byte 4
XTA_SSB_SIZE        equ 14
XTA_SSB_TYPE        equ 12              ; the SSB's byte holding the drive's IBM type
XTA_HEAD_SHIFT      equ 4               ; the CCB's byte 1: the head in bits 4-7
XTA_SECTOR_SHIFT    equ 9               ; 512 bytes a sector
XTA_RESET_HOLD_TICKS equ 1              ; the ACR's reset bit is held this long
XTA_IO_TICKS        equ HZ / 2          ; the longest a byte of a block may wait for DATA REQUEST
XTA_COMMAND_TICKS   equ 2 * HZ          ; the longest a command may take (a seek across the disk and two tracks)
CMOS_PS2_HD_TYPE    equ 0x11            ; the PS/2's CMOS keeps the hard disk's type in byte 11h (docs/HARDWARE.md)

; IBM's drive types 1-44, as every IBM AT and PS/2 BIOS carries them: cylinders (a word), heads, sectors per track.
; Type 0 and 15 are none.
struc xta_type_t
    .cylinders  resw 1
    .heads      resb 1
    .spt        resb 1
endstruc

        section .storage
xta_types:
        dw 0
        db 0, 0
        dw 306
        db 4, 17
        dw 615
        db 4, 17
        dw 615
        db 6, 17
        dw 940
        db 8, 17
        dw 940
        db 6, 17
        dw 615
        db 4, 17
        dw 462
        db 8, 17
        dw 733
        db 5, 17
        dw 900                          ; 9: the PS/2 Model 30-286's 112 MB drive
        db 15, 17
        dw 820
        db 3, 17
        dw 855
        db 5, 17
        dw 855
        db 7, 17
        dw 306
        db 8, 17
        dw 733
        db 7, 17
        dw 0                            ; 15: reserved
        db 0, 0
        dw 612
        db 4, 17
        dw 977
        db 5, 17
        dw 977
        db 7, 17
        dw 1024
        db 7, 17
        dw 733
        db 5, 17
        dw 733
        db 7, 17
        dw 733
        db 5, 17
        dw 306
        db 4, 17
        dw 612
        db 4, 17
        dw 306
        db 4, 17
        dw 612
        db 4, 17
        dw 698
        db 7, 17
        dw 976
        db 5, 17
        dw 306
        db 4, 17
        dw 611
        db 4, 17
        dw 732
        db 7, 17
        dw 1023
        db 5, 17
        dw 614
        db 4, 25
        dw 775
        db 2, 27
        dw 921
        db 2, 33
        dw 402
        db 4, 26
        dw 580
        db 6, 26
        dw 845
        db 2, 36
        dw 769
        db 3, 36
        dw 531
        db 4, 39
        dw 577
        db 2, 36
        dw 654
        db 2, 32
        dw 923
        db 5, 36
        dw 531
        db 8, 39
XTA_TYPES           equ ($ - xta_types) / xta_type_t_size

        section .bss
xta_ccb             resb XTA_CCB_SIZE   ; the command being sent

        section .storage

; xta_probe: is there an XTA controller with a drive? Reset it, read the drive's type from the sense summary block,
; and the geometry from the type (or, for a type the table does not know, from the CMOS's).
;   in:  nothing
;   out: CF clear, hd_type, hd_cmos_type, hd_dev's geometry, hd_cylinders and hd_sectors set; or CF set (none)
xta_probe:
        pusha
        mov dx, XTA_ASR
        in al, dx
        cmp al, XTA_ASR_NONE
        je .none                        ; nothing answers at 322h
        call xta_reset
        jc .none
        call xta_sense                  ; AL = the drive's type
        jc .none
        mov [hd_type], al
        mov al, CMOS_PS2_HD_TYPE
        KCALL cmos_read
        mov [hd_cmos_type], al
        mov al, [hd_type]
        call xta_geometry
        jnc .found
        mov al, [hd_cmos_type]          ; a type the table has not: the one the BIOS was set up with
        call xta_geometry
        jc .none
.found: popa
        clc
        ret
.none:  popa
        stc
        ret

; xta_geometry: the geometry of an IBM drive type, into hd_dev, hd_cylinders and hd_sectors.
;   in:  AL = the type
;   out: CF clear; or CF set when the table has no such type
xta_geometry:
        pusha
        cmp al, XTA_TYPES
        jae .none
        mov bl, al
        xor bh, bh
        shl bx, 2                       ; 4 bytes a type
        mov cx, [cs:xta_types + bx + xta_type_t.cylinders]
        jcxz .none                      ; (types 0 and 15)
        mov [hd_cylinders], cx
        mov al, [cs:xta_types + bx + xta_type_t.heads]
        xor ah, ah
        mov [hd_dev + blockdev_t.heads], ax
        mov dl, [cs:xta_types + bx + xta_type_t.spt]
        xor dh, dh
        mov [hd_dev + blockdev_t.spt], dx
        mul dl                          ; AX = heads * spt (at most 15 * 63)
        mul cx                          ; DX:AX = the sectors
        mov [hd_sectors], ax
        mov [hd_sectors + 2], dx
        popa
        clc
        ret
.none:  popa
        stc
        ret

; xta_reset: reset the controller: the ACR's reset bit set, held, cleared; then wait until it is no longer busy, and
; read the ISR (which clears it). The drive's sense summary block is made afresh.
;   in:  nothing
;   out: CF clear; or CF set when it stays busy
xta_reset:
        push ax
        push bx
        push dx
        mov dx, XTA_ACR
        mov al, XTA_ACR_RESET
        out dx, al
        mov ax, XTA_RESET_HOLD_TICKS
        xor dx, dx
        KCALL pit_wait
        mov dx, XTA_ACR                 ; (no interrupt enable here: writing it would clear the request the reset's
        xor al, al                      ; end raises; the commands set it)
        out dx, al
        KCALL pit_jiffies
        mov bx, ax
.wait:  mov dx, XTA_ASR
        in al, dx
        test al, XTA_ASR_BUSY
        jz .ready
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, XTA_COMMAND_TICKS
        jb .wait
        stc
        jmp .done
.ready: mov dx, XTA_ISR
        in al, dx
        clc
.done:  pop dx
        pop bx
        pop ax
        ret

; xta_sense: read the sense summary block, by the CPU, and keep its drive type.
;   in:  nothing
;   out: CF clear and AL = the drive's IBM type; or CF set (AL changed)
xta_sense:
        push bx
        push cx
        push dx
        mov dx, XTA_ATTENTION
        mov al, XTA_ATTN_SSB
        out dx, al
        xor bx, bx                      ; BL = the byte's number, BH = the type, once read
        mov cx, XTA_SSB_SIZE
.byte:  call xta_wait_data
        jc .done
        mov dx, XTA_DATA
        in al, dx
        cmp bl, XTA_SSB_TYPE
        jne .next
        mov bh, al
.next:  inc bl
        loop .byte
        mov dx, XTA_ISR                 ; (the block's end raised the request: cleared)
        in al, dx
        mov al, bh
        clc
.done:  pop dx
        pop cx
        pop bx
        ret

; xta_wait_data: wait until the ASR shows DATA REQUEST: a byte of a block may go through DATA.
;   in:  nothing
;   out: CF clear; or CF set after XTA_IO_TICKS
xta_wait_data:
        push ax
        push bx
        push dx
        KCALL pit_jiffies
        mov bx, ax
.poll:  mov dx, XTA_ASR
        in al, dx
        test al, XTA_ASR_DATA_REQ
        jnz .ready                      ; (CF clear)
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, XTA_IO_TICKS
        jb .poll
        stc
.ready: pop dx
        pop bx
        pop ax
        ret

; xta_wait_done: wait for a command's end (BUSY clear, INTERRUPT REQUEST set), resting with HLT between looks at the
; ASR: IRQ 14 or the timer's tick ends each rest (this file's header, "Waiting").
;   in:  nothing
;   out: CF clear; or CF set after XTA_COMMAND_TICKS
xta_wait_done:
        push ax
        push bx
        push dx
        KCALL pit_jiffies
        mov bx, ax
.check: cli                             ; the look and the HLT with no interrupt between them ...
        mov dx, XTA_ASR
        in al, dx
        and al, XTA_ASR_BUSY | XTA_ASR_INT_REQ
        cmp al, XTA_ASR_INT_REQ
        je .done                        ; (CF clear)
        KCALL pit_jiffies
        sub ax, bx
        cmp ax, XTA_COMMAND_TICKS
        jae .late
        sti                             ; ... STI lets interrupts in only after the next instruction: HLT
        hlt
        jmp .check
.late:  stc
.done:  sti
        pop dx
        pop bx
        pop ax
        ret

; xta_transfer: one command: read or write sectors from an LBA, by DMA through the track buffer.
;   in:  BL = HD_READ or HD_WRITE, DX:AX = the LBA, CX = the sectors (1 to DISK_TRACK_SECTORS)
;   out: CF clear; or CF set and AX = EIO
xta_transfer:
        pusha
        push cx
        mov si, hd_dev
        call disk_chs                   ; CX = the cylinder, DH = the head, DL = the sector
        mov al, XTA_CMD_READ
        cmp bl, HD_WRITE
        jne .command
        mov al, XTA_CMD_WRITE
.command:
        mov [xta_ccb], al
        mov al, dh
        shl al, XTA_HEAD_SHIFT
        or al, ch                       ; the cylinder's bits 8-9
        mov [xta_ccb + 1], al
        mov [xta_ccb + 2], cl
        mov [xta_ccb + 3], dl
        mov byte [xta_ccb + 4], XTA_CCB_FIXED
        pop cx
        mov [xta_ccb + 5], cl
        shl cx, XTA_SECTOR_SHIFT        ; the bytes, for channel 3 (at most 36 sectors: 18 KB)
        mov ax, disk_track              ; the track buffer's physical address (in the kernel's tables)
        add ax, KTAB_BASE & 0xFFFF
        mov dl, KTAB_BASE >> 16
        cmp bl, HD_WRITE
        mov bl, DMA_MODE_SINGLE_WRITE | DMA_CHANNEL_XTA     ; (the 8237's "write": into memory)
        jne .dma
        mov bl, DMA_MODE_SINGLE_READ | DMA_CHANNEL_XTA
.dma:   call dma_setup
        mov dx, XTA_ACR
        mov al, XTA_ACR_DMA | XTA_ACR_INT
        out dx, al
        mov dx, XTA_ATTENTION           ; the command control block
        mov al, XTA_ATTN_CCB
        out dx, al
        mov si, xta_ccb
        mov cx, XTA_CCB_SIZE
.byte:  call xta_wait_data
        jc .failed
        lodsb
        mov dx, XTA_DATA
        out dx, al
        loop .byte
        mov dx, XTA_ATTENTION           ; then the data, by DMA
        mov al, XTA_ATTN_DATA
        out dx, al
        call xta_wait_done
        jc .failed
        mov dx, XTA_ISR
        in al, dx
        test al, XTA_ISR_ERRORS
        jnz .failed
        popa
        clc
        ret
.failed:
        popa
        mov ax, EIO
        stc
        ret
