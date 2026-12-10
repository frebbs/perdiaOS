; kernel/storage/hd.inc: the hard disk: which controller drives it, its geometry, runs of sectors, its partitions.
;
; Job: stand between the block devices (kernel/storage/disk.inc, for drive 80h) and the two hard disk drivers, so the
; block cache, /dev/hda and pfs need not know which controller the machine has. A PC of the 286's day has one of
; several; perdiaOS drives two (decided 2026-12-10, PLAN.md, step 11's plan):
;   XTA  the IBM PS/2 Model 30-286's own controller on its board, ports 320h-324h, IRQ 14, DMA channel 3
;        (kernel/storage/xta.inc): the machine perdiaOS is made for, which 86Box emulates; QEMU has none
;   ATA  an AT's (IDE) controller, ports 1F0h-1F7h and 3F6h, read and written by the CPU a word at a time
;        (kernel/storage/ata.inc): what QEMU gives a -hda disk, so the whole of step 11 is tested in QEMU
; At start (hd_init, from disk_init) the ATA ports are tried first, then the XTA ones: on the PS/2 nothing answers at
; 1F7h (the bus reads FFh) and on QEMU nothing at 322h, so each machine finds its own and the probe of the other costs
; one IN. The one disk found is DRIVE 80h, as the BIOS numbers the first hard disk, and /dev/hda (kernel/fs/blk.inc);
; a second disk is not looked for.
;
; GEOMETRY. A disk is cylinders x heads x sectors per track (the PS/2's: 900 x 15 x 17 = 229 500 sectors of 512
; bytes, 112 MB, IBM drive type 9). The XTA controller reports the drive's IBM TYPE, a number into a table every
; IBM BIOS carries (xta_types); the ATA drive describes itself (IDENTIFY). hd_dev is the disk's lasting blockdev_t
; (drive 80h, its sectors per track and heads), which the block cache's buffers name (bcache_t.dev); hd_sectors is
; its size. A sector is named by its LBA, its number from 0, and the CHS address a command may want is worked out
; from it (disk_chs).
;
; RUNS. The block cache reads a RUN at a miss (kernel/storage/bcache.inc): from the sector asked for to the end of its
; TRACK, the sectors that pass under the head without a seek or a head switch, rounded up to an even count, so the
; cache keeps every sector of it in whole blocks of two (17 sectors a track is odd: the run then takes the next
; track's first sector too); at most what the cache asks (36: the track buffer) and at most to the disk's end. Both
; controllers read a run in ONE command (they step from head to head and cylinder to cylinder themselves). Decided
; 2026-12-10: the rest of the track, as the floppy reads the rest of its cylinder; whether reading on into the next
; track pays is left to the PS/2's measures (TECH_DEBT.md TD-450).
;
; ERRORS. A transfer that fails is tried HD_TRIES times in all, the controller reset before each new try; a read tried
; again is shortened to its first two sectors (the block asked for), so a bad sector further on costs the read-ahead,
; not the read.
;
; PARTITIONS. Sector 0 is the MBR (docs/PFS.md, "The partition table"): four 16-byte entries at offset 446, each with
; its type, its first LBA and its length, and 55h AAh at 510. hd_partition reads it through the block cache each time
; it is asked (a miss only the first time, and after a write to sector 0: kernel/fs/blk.inc writes through the
; cache), so a table that fdisk has just written is the one used.

HD_DRIVE            equ DISK_FIRST_HARD ; the one hard disk: BIOS drive 80h, /dev/hda
HD_NONE             equ 0               ; hd_kind: no hard disk found
HD_XTA              equ 1               ;   the PS/2's XTA controller (kernel/storage/xta.inc)
HD_ATA              equ 2               ;   an ATA (IDE) controller (kernel/storage/ata.inc)
HD_READ             equ 0               ; a transfer's direction: from the disk into the track buffer ...
HD_WRITE            equ 1               ; ... or from the track buffer to the disk
HD_TRIES            equ 3
HD_RETRY_SECTORS    equ 2               ; a read tried again: the block asked for only
HD_IRQ              equ 14              ; the hard disk's interrupt on an AT and on the PS/2 (kernel/storage/gate.inc)
HD_PARTITIONS       equ 4
MBR_TABLE           equ 446             ; the partition table's offset in sector 0
MBR_ENTRY_SHIFT     equ 4               ; 16 bytes an entry
MBR_TYPE            equ 4               ; an entry's type byte (0: the entry is empty)
MBR_START           equ 8               ; its first LBA (32 bits)
MBR_SECTORS         equ 12              ; its length in sectors (32 bits)
MBR_SIGNATURE       equ 510
MBR_MAGIC           equ 0xAA55          ; 55h AAh, read as a word

; Where a partition is (hd_partition's answer).
struc blkpart_t
    .start      resd 1                  ; its first LBA on the disk
    .sectors    resd 1                  ; its length
endstruc

        section .bss
hd_kind             resb 1              ; HD_NONE, HD_XTA or HD_ATA
hd_type             resb 1              ; XTA: the drive's IBM type the controller reports; ATA: 0
hd_cmos_type        resb 1              ; XTA: the type the CMOS holds (PS/2: byte 11h), for the banner's check
hd_lba              resb 1              ; ATA: 1 when the drive takes LBA addresses
        alignb 2
hd_cylinders        resw 1
hd_sectors          resd 1              ; the disk's sectors
hd_dev              resb blockdev_t_size    ; drive 80h and its geometry: the lasting blockdev_t of the hard disk

        section .storage

; hd_init: find the hard disk: the ATA ports first, then the XTA controller's (this file's header); its geometry
; fills hd_dev, hd_cylinders and hd_sectors.
;   in:  nothing (the timer runs; IRQ 14 reaches hd_irq)
;   out: nothing (hd_kind: HD_NONE when there is no disk)
hd_init:
        push ax
        mov byte [hd_dev + blockdev_t.drive], HD_DRIVE
        mov byte [hd_kind], HD_NONE
        call ata_probe
        mov al, HD_ATA
        jnc .found
        call xta_probe
        mov al, HD_XTA
        jc .done
.found: mov [hd_kind], al
.done:  pop ax
        ret

; hd_probe: disk_probe's part for the hard disk: its geometry, which the controller gave at start, into a
; blockdev_t; and its first sector read, as disk_probe promises. The disk is not taken out, so the cache keeps its
; blocks (a floppy's probe lets them go).
;   in:  SI = the blockdev_t (drive 80h)
;   out: CF clear, the blockdev_t's spt and heads set and the first sector at KTAB_SEG:disk_track; or CF set and
;        AX = EIO (no hard disk)
hd_probe:
        push ax
        push dx
        cmp byte [hd_kind], HD_NONE
        je .eio
        mov ax, [hd_dev + blockdev_t.spt]
        mov [si + blockdev_t.spt], ax
        mov ax, [hd_dev + blockdev_t.heads]
        mov [si + blockdev_t.heads], ax
        xor ax, ax
        xor dx, dx
        call disk_read_direct
        jc .error
        pop dx
        pop ax
        clc
        ret
.eio:   mov ax, EIO
.error: pop dx
        add sp, 2                       ; AX holds the error
        stc
        ret

; hd_read_run: read a run of the hard disk into the track buffer: from the LBA to the end of its track, rounded up
; to an even count, at most CX and at most to the disk's end (this file's header, "Runs").
;   in:  DX:AX = the LBA, CX = the most sectors wanted (1 to DISK_TRACK_SECTORS)
;   out: CF clear and CX = the sectors read (at KTAB_SEG:disk_track); or CF set and AX = EIO
hd_read_run:
        push bx
        call hd_run_length              ; CX = the run
        jc .done
        mov bl, HD_READ
        call hd_try
.done:  pop bx
        ret

; hd_write_run: write sectors from the track buffer to the hard disk.
;   in:  DX:AX = the first sector's LBA, CX = the sectors (1 to DISK_TRACK_SECTORS, at KTAB_SEG:disk_track)
;   out: CF clear; or CF set and AX = EIO (past the disk's end, or the disk failed)
hd_write_run:
        push bx
        push cx
        push di
        mov di, cx                      ; the last sector must be on the disk: LBA + count <= its sectors
        call hd_room                    ; CX = the count, or what is left if that is less
        jc .done
        cmp cx, di
        jb .past
        mov bl, HD_WRITE
        call hd_try
        jmp .done
.past:  mov ax, EIO
        stc
.done:  pop di
        pop cx
        pop bx
        ret

; hd_run_length: how long a read's run from an LBA is: the rest of its track, rounded up to even, at most CX, at
; most to the disk's end.
;   in:  DX:AX = the LBA, CX = the most sectors
;   out: CF clear and CX = the run (at least 1); or CF set and AX = EIO (no disk, or the LBA is past its end)
hd_run_length:
        call hd_room                    ; CX = the most, cut to the disk's end
        jc .done
        push ax
        push bx
        push dx
        push cx
        mov bx, [hd_dev + blockdev_t.spt]
        KCALL math_div32                ; CX = the LBA's sector in its track (from 0)
        mov ax, bx
        sub ax, cx                      ; AX = the sectors to the track's end
        inc ax
        and ax, ~1                      ; rounded up to even: whole blocks
        pop cx
        cmp ax, cx
        jae .run
        mov cx, ax
.run:   pop dx
        pop bx
        pop ax
        clc
.done:  ret

; hd_room: a count of sectors from an LBA, cut to the disk's end.
;   in:  DX:AX = the LBA, CX = the count
;   out: CF clear and CX = the count, or the sectors left to the end if fewer (at least 1); or CF set and AX = EIO
;        (no disk, or the LBA is at or past its end)
hd_room:
        push bx
        push di
        cmp byte [hd_kind], HD_NONE
        je .eio
        mov di, cx                      ; DI = the count
        mov bx, [hd_sectors]            ; CX:BX = the sectors left: hd_sectors - LBA
        mov cx, [hd_sectors + 2]
        sub bx, ax
        sbb cx, dx
        jb .eio                         ; (the LBA is past the end)
        mov cx, di
        jnz .done                       ; 64K sectors or more left (CF clear)
        test bx, bx
        jz .eio                         ; the LBA is the end
        cmp cx, bx
        jbe .ok
        mov cx, bx
.ok:    clc
        jmp .done
.eio:   mov ax, EIO
        stc
.done:  pop di
        pop bx
        ret

; hd_try: a transfer by the disk's driver, tried again after a reset of the controller, HD_TRIES times in all; a read
; tried again is cut to its first HD_RETRY_SECTORS sectors (this file's header, "Errors").
;   in:  BL = HD_READ or HD_WRITE, DX:AX = the LBA, CX = the sectors
;   out: CF clear and CX = the sectors moved; or CF set and AX = EIO
hd_try:
        push bp
        mov bp, HD_TRIES
.try:   push ax
        call hd_transfer
        pop ax
        jnc .done                       ; (CF clear)
        dec bp
        jz .failed
        call hd_reset
        cmp bl, HD_READ
        jne .try
        cmp cx, HD_RETRY_SECTORS
        jbe .try
        mov cx, HD_RETRY_SECTORS
        jmp .try
.failed:
        mov ax, EIO
        stc
.done:  pop bp
        ret

; hd_transfer: one command of the disk's driver.
;   in:  BL = HD_READ or HD_WRITE, DX:AX = the LBA, CX = the sectors (at KTAB_SEG:disk_track)
;   out: CF clear; or CF set (AX changed)
hd_transfer:
        cmp byte [hd_kind], HD_ATA
        je ata_transfer
        cmp byte [hd_kind], HD_XTA
        je xta_transfer
        stc
        ret

; hd_reset: reset the disk's controller, after a transfer that failed.
;   in:  nothing
;   out: nothing
hd_reset:
        cmp byte [hd_kind], HD_ATA
        je ata_reset
        cmp byte [hd_kind], HD_XTA
        je xta_reset
        ret

; hd_partition: where a partition of the hard disk is: the whole disk, or an entry of the MBR's table, read through
; the block cache (this file's header, "Partitions"). An entry that runs past the disk's end is cut at it.
;   in:  AL = the partition: 0 the whole disk, 1-4 the MBR's entries; DI = a blkpart_t to fill (the kernel's data)
;   out: CF clear and the blkpart_t filled; or CF set and AX = ENXIO (no hard disk; no such partition: an MBR
;        without its signature, an empty entry, one starting past the disk's end) or EIO
hd_partition:
        push bx
        push cx
        push dx
        push si
        push es
        push ax                         ; (kept, unless an error comes back in it)
        cmp byte [hd_kind], HD_NONE
        je .nxio
        test al, al
        jnz .table
        xor ax, ax                      ; the whole disk
        mov [di + blkpart_t.start], ax
        mov [di + blkpart_t.start + 2], ax
        mov ax, [hd_sectors]
        mov dx, [hd_sectors + 2]
        jmp .length
.table: cmp al, HD_PARTITIONS
        ja .nxio
        mov cl, al
        mov si, hd_dev
        xor ax, ax
        xor dx, dx
        call bcache_read                ; AX:BX = block 0: the MBR, and sector 1
        jc .error
        mov es, ax
        cmp word [es:bx + MBR_SIGNATURE], MBR_MAGIC
        jne .nxio
        xor ch, ch                      ; BX = the entry: MBR_TABLE + 16 * (partition - 1)
        dec cx
        shl cx, MBR_ENTRY_SHIFT
        add bx, cx
        add bx, MBR_TABLE
        cmp byte [es:bx + MBR_TYPE], 0
        je .nxio
        mov ax, [es:bx + MBR_START]
        mov dx, [es:bx + MBR_START + 2]
        mov [di + blkpart_t.start], ax
        mov [di + blkpart_t.start + 2], dx
        cmp dx, [hd_sectors + 2]        ; it must start on the disk
        jb .starts
        ja .nxio
        cmp ax, [hd_sectors]
        jae .nxio
.starts:
        mov cx, [hd_sectors]            ; DX:CX = the sectors from its start to the disk's end
        sub cx, ax
        mov ax, [hd_sectors + 2]
        sbb ax, dx
        mov dx, ax
        mov ax, [es:bx + MBR_SECTORS]   ; its length, cut to that
        mov bx, [es:bx + MBR_SECTORS + 2]
        cmp bx, dx
        jb .fits
        ja .cut
        cmp ax, cx
        jbe .fits
.cut:   mov ax, cx
        mov bx, dx
.fits:  mov dx, bx
        mov bx, ax
        or bx, dx
        jz .nxio                        ; an entry of no sectors
.length:
        mov [di + blkpart_t.sectors], ax
        mov [di + blkpart_t.sectors + 2], dx
        pop ax
        clc
        jmp .done
.nxio:  mov ax, ENXIO
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop es
        pop si
        pop dx
        pop cx
        pop bx
        ret
