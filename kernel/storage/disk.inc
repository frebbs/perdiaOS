; kernel/storage/disk.inc: the block devices: runs of sectors read by the drive's driver, and the track buffer.
;
; Job: stand between the block cache (kernel/storage/bcache.inc) and the drivers. A drive is named by its BIOS
; number, the one the boot sector got in DL: 00h and 01h are the floppy drives, 80h and up the hard disks.
;   floppies (00h-01h)   kernel/storage/fdc.inc: the kernel's own floppy controller and DMA driver
;   the hard disk (80h)  kernel/storage/hd.inc: the XTA driver (the PS/2) or the ATA driver (QEMU), whichever
;                        controller the machine has (step 11b)
; disk_read_run is what the cache calls on a miss: the driver reads a RUN of sectors from an LBA (as many as it
; reads in one command, up to what the cache asks: a floppy reads to the end of the cylinder) into the TRACK BUFFER,
; and the cache keeps every block of it. disk_read_sector (one sector, through the cache) is for /dev/fd0 and
; /dev/fd1; disk_read_direct reads a sector past the cache, for a disk whose geometry is not known yet
; (disk_probe, fat_mount's first sector). disk_write_run writes a run from the track buffer, by the floppy driver (one
; WRITE DATA a cylinder, step 11c) or the hard disk's (step 11b), and then puts every sector written into each copy
; the cache holds of it (disk_cache_update). Decided 2026-12-10 (11b and 11c merged): ONE POLICY for every drive:
; pfs writes through the cache (dirty blocks written back in runs, the ordered writes at once: bcache_write.inc), and
; every write, whoever makes it, updates all the cache's copies of the sectors it wrote, since a raw device names
; its blocks from even LBAs and pfs from its partition's start + 2n (LBA 17 on the PS/2's disk): a sector may be in
; two buffers. disk_write_sector writes one sector at once, past the cache: what a write to /dev/hda does
; (kernel/fs/blk.inc).
;
; THE TRACK BUFFER (disk_track): DISK_TRACK_SECTORS sectors (18 KB: a whole cylinder of a 1.44 MB floppy, two
; tracks of 18) in the kernel's tables (KTAB_SEG, kernel/pm/gdt.inc), the one buffer a DMA transfer is made into. The
; tables are inside one 64 KB page of physical memory (90000h-9FFFFh, checked by tests/check_layout.py), so a run
; read there never crosses a 64 KB boundary, the 8237's limit (kernel/storage/dma.inc); a buffer of the cache, in
; extended memory, is reached by the CPU only. The XTA controller uses DMA too (channel 3): the same buffer; the ATA
; driver moves the words itself, into the same buffer.
;
; GEOMETRY. A disk is described by a blockdev_t: its drive and its geometry (from its BPB, or probed), which the
; drivers need to turn an LBA into the cylinder, head and sector the hardware wants (disk_chs):
;   sector   = LBA % sectors_per_track + 1      (sectors count from 1)
;   head     = (LBA / sectors_per_track) % heads
;   cylinder = (LBA / sectors_per_track) / heads
;
; COUNTS. Every read and write that reaches a drive is counted here (blk_counts: reads issued, sectors read), beside the
; cache's hits and misses, for /dev/blkstat (bcache_stat).

SECTOR_SIZE         equ 512
DISK_FIRST_HARD     equ 0x80            ; BIOS drive numbers from here on are hard disks
DISK_TRACK_SECTORS  equ 36              ; the track buffer: a 1.44 MB floppy's cylinder (two tracks of 18)
DISK_SECTOR_WORDS   equ SECTOR_SIZE / 2

; A disk and its geometry.
struc blockdev_t
    .drive      resb 1                  ; the BIOS drive number (00h first floppy, 80h first hard disk)
    .pad        resb 1
    .spt        resw 1                  ; sectors per track
    .heads      resw 1
endstruc

        section .bss
        alignb 2
blk_counts          resb blkstat_t_size
disk_put_ktab       resb 1              ; disk_cache_put: 1 while its bytes are in the track buffer ; the cache's and the drives' counts (kernel/syscall/calls.inc's blkstat_t)

        section .ktab
        alignb 16
disk_track          resb DISK_TRACK_SECTORS * SECTOR_SIZE   ; the track buffer: every DMA read lands here

        section .storage

; disk_init: start the disk drivers and the block cache: the floppy controller, the hard disk's (whichever there
; is), then the cache's memory.
;   in:  nothing (the timer and the interrupt controllers are running; the memory map exists)
;   out: nothing
disk_init:
        call fdc_init
        call hd_init
        call bcache_init
        ret

; disk_read_run: read a run of sectors into the track buffer (KTAB_SEG:disk_track), as many as the drive's driver
; reads in one go from the LBA on (a floppy: to the end of the cylinder), at most CX; counted in blk_counts.
;   in:  SI = the blockdev_t, DX:AX = the first sector's LBA, CX = the most sectors wanted (1 to DISK_TRACK_SECTORS)
;   out: CF clear and CX = the sectors read (at least 1); or CF set and AX = EIO
disk_read_run:
        cmp byte [si + blockdev_t.drive], DISK_FIRST_HARD
        jae .hard
        call fdc_read_run
        jmp .read
.hard:  call hd_read_run                ; (kernel/storage/hd.inc)
.read:  jc .done
        mov word [storage_idle], 0      ; (the timer's write-back waits for an idle disk: kernel/storage/gate.inc)
        add word [blk_counts + blkstat_t.reads], 1
        adc word [blk_counts + blkstat_t.reads + 2], 0
        add [blk_counts + blkstat_t.sectors], cx
        adc word [blk_counts + blkstat_t.sectors + 2], 0
.done:  ret

; disk_write_run: write a run of sectors from the track buffer (KTAB_SEG:disk_track) to a drive, all of them: a
; floppy's driver writes to the end of a cylinder in one command and the rest follow, each from its place in the
; buffer; the hard disk's driver writes the whole run. Each sector written is then put into every copy the cache
; holds of it (disk_cache_update). Counted in blk_counts (writes, sectors written).
;   in:  SI = the blockdev_t, DX:AX = the first sector's LBA, CX = the sectors (1 to DISK_TRACK_SECTORS)
;   out: CF clear; or CF set and AX = EIO, or EROFS (a write-protected floppy)
disk_write_run:
        push bx
        push cx
        push dx
        push di
        push ax                         ; (kept, unless an error comes back in it)
        mov di, cx                      ; DI = the sectors still to write
        xor bx, bx                      ; BX = where they start in the track buffer
.run:   mov cx, di
        cmp byte [si + blockdev_t.drive], DISK_FIRST_HARD
        jae .hard
        call fdc_write_run              ; CX = the sectors written
        jmp .wrote
.hard:  call hd_write_run               ; (all of them: kernel/storage/hd.inc)
.wrote: jc .error
        mov word [storage_idle], 0
        add word [blk_counts + blkstat_t.writes], 1
        adc word [blk_counts + blkstat_t.writes + 2], 0
        add [blk_counts + blkstat_t.written], cx
        adc word [blk_counts + blkstat_t.written + 2], 0
        call disk_cache_update
        add ax, cx                      ; on past them
        adc dx, 0
        sub di, cx
        jz .written
        shl cx, 9                       ; (512 bytes a sector)
        add bx, cx
        jmp .run
.written:
        pop ax
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret

; disk_cache_update: sectors just written from the track buffer go into every buffer of the cache that holds them:
; for each, the block that starts at it (its first half) and the block that starts at the sector before it (its
; second half). One of the two may be the very buffer written (the same bytes); the other is a copy under the other
; alignment (this file's header). A dirty copy stays dirty: its next write carries these bytes too.
;   in:  SI = the blockdev_t, DX:AX = the first sector's LBA, CX = the sectors, BX = the first one's offset in the
;        track buffer (from disk_track)
;   out: nothing
disk_cache_update:
        push ax
        push bx
        push cx
        push dx
        push bp
        mov byte [disk_put_ktab], 1     ; (the bytes are in the track buffer)
        add bx, disk_track
.sector:
        push cx
        mov cl, [si + blockdev_t.drive]
        xor bp, bp                      ; the block that starts at it
        call disk_cache_put
        push ax
        push dx
        sub ax, 1                       ; the block that starts at the sector before it
        sbb dx, 0
        jc .first                       ; (sector 0 has none before it)
        mov bp, SECTOR_SIZE
        call disk_cache_put
.first: pop dx
        pop ax
        pop cx
        add ax, 1
        adc dx, 0
        add bx, SECTOR_SIZE
        loop .sector
        mov byte [disk_put_ktab], 0
        pop bp
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; disk_write_sector: write one sector to a drive at once, and put its bytes into every buffer of the cache that holds
; it: the block that starts at it (as its first half) and the block that starts at the sector before it (its second
; half). A raw device names its blocks from even LBAs and pfs from its partition's start + 2n, so either may hold it.
; Counted in blk_counts (writes, sectors written) by disk_write_run, which puts the bytes into the cache's copies.
;   in:  SI = the blockdev_t, DX:AX = the LBA, BX = the 512 bytes (in the kernel's data)
;   out: CF clear; or CF set and AX = EROFS (a write-protected floppy) or EIO
disk_write_sector:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push es
        push ax                         ; (kept, unless an error comes back in it)
        push si
        mov si, bx                      ; the bytes into the track buffer
        push KTAB_SEG
        pop es
        mov di, disk_track
        mov cx, DISK_SECTOR_WORDS
        rep movsw
        pop si
        push ds
        pop es                          ; (ES: the kernel's again)
        mov cx, 1
        call disk_write_run             ; (it counts, and updates the cache's copies)
        jc .error
        pop ax
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop es
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; disk_cache_put: if the cache holds a block, put a sector's bytes into it (a sector just written).
; A dirty buffer stays dirty: its next write carries these bytes too.
;   in:  CL = the drive, DX:AX = the block's first sector, BP = the sector's offset in it (0 or SECTOR_SIZE), BX = the
;        512 bytes (in the kernel's data; in the track buffer, KTAB_SEG, while disk_put_ktab is set)
;   out: nothing
disk_cache_put:
        push ax
        push bx
        push cx
        push si
        push di
        push es
        push SEL_BCACHE
        pop es
        mov si, bx                      ; SI = the bytes
        call bcache_find                ; BX = the block's header
        jc .done
        call bcache_data                ; AX:DI = its bytes
        add di, bp
        mov es, ax
        mov cx, DISK_SECTOR_WORDS
        cmp byte [disk_put_ktab], 0
        je .copy
        push ds
        push KTAB_SEG
        pop ds
        rep movsw
        pop ds
        jmp .done
.copy:  rep movsw
.done:  pop es
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; disk_read_sector: read one sector through the block cache: its 1 KB block (the even sector before it, and it) is
; found or read there, and the sector's half copied out.
;   in:  SI = the blockdev_t, DX:AX = the LBA, ES:DI = the buffer (512 bytes; ES the kernel's data, or KTAB_SEG)
;   out: CF clear; or CF set and AX = EIO
disk_read_sector:
        push bx
        push cx
        push si
        push di
        push ax                         ; (kept, unless an error comes back in it)
        mov cx, ax
        and ax, ~1                      ; the block holding it starts at the even sector
        call bcache_read                ; AX:BX = the block
        jc .error
        test cl, 1
        jz .copy
        add bx, SECTOR_SIZE             ; the odd sector: the block's second half
.copy:  mov si, bx
        mov cx, DISK_SECTOR_WORDS
        push ds
        mov ds, ax
        rep movsw
        pop ds
        pop ax
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; disk_read_direct: read one sector into the track buffer, past the cache (for a disk whose geometry is not known
; yet: the cache would read a run with it).
;   in:  SI = the blockdev_t, DX:AX = the LBA
;   out: CF clear and the sector at KTAB_SEG:disk_track; or CF set and AX = EIO
disk_read_direct:
        push cx
        mov cx, 1
        call disk_read_run
        pop cx
        ret

; disk_probe: learn the geometry of a disk that does not say it itself (a floppy with no BPB: a pfs floppy). Its
; first sector is read with a geometry of one sector a track (cylinder 0, head 0, sector 1 whatever the disk), which
; the floppy driver reads by trying each data rate; the kind of disk that read gives the sectors per track, and a
; floppy has two heads. A probe means the floppy may be another one: the cache forgets the drive's blocks first. The
; hard disk's geometry is what its controller gave at start (hd_probe), and its blocks are kept.
;   in:  SI = the blockdev_t (its drive set)
;   out: CF clear, the blockdev_t's spt and heads set and the first sector at KTAB_SEG:disk_track; or CF set and
;        AX = EIO
disk_probe:
        cmp byte [si + blockdev_t.drive], DISK_FIRST_HARD
        jae hd_probe                    ; (kernel/storage/hd.inc)
        push dx
        mov word [si + blockdev_t.spt], 1
        mov word [si + blockdev_t.heads], 1
        mov al, [si + blockdev_t.drive]
        call bcache_drop
        xor ax, ax
        xor dx, dx
        call disk_read_direct
        jc .done
        mov al, [si + blockdev_t.drive]
        call fdc_drive_spt              ; AX = the sectors per track of the kind of disk that read
        jc .eio
        mov [si + blockdev_t.spt], ax
        mov word [si + blockdev_t.heads], FDC_HEADS
        clc
        jmp .done
.eio:   mov ax, EIO
        stc
.done:  pop dx
        ret

; disk_chs: where a sector is, as cylinder, head and sector, from its LBA and the disk's geometry.
;   in:  SI = the blockdev_t, DX:AX = the LBA
;   out: CX = the cylinder (its low 16 bits: every disk here has fewer than 1024), DH = the head,
;        DL = the sector (from 1)
disk_chs:
        push ax
        push bx
        mov bx, [si + blockdev_t.spt]
        KCALL math_div32                ; DX:AX = LBA / spt, CX = LBA % spt
        inc cx
        push cx                         ; the sector
        mov bx, [si + blockdev_t.heads]
        KCALL math_div32                ; AX = the cylinder, CX = the head
        mov dh, cl
        pop cx
        mov dl, cl
        mov cx, ax
        pop bx
        pop ax
        ret