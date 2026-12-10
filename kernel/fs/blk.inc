; kernel/fs/blk.inc: the block devices: the floppy drives /dev/fd0 and /dev/fd1, the hard disk /dev/hda and its
; partitions /dev/hda1-/dev/hda4: read, written, sized; the hard disk's geometry (ioctl HDIO_GETGEO); and the hard
; disk's line in the banner.
;
; Job: give a disk to programs as one file of bytes, as UNIX's block devices do: read(2) gives the bytes from the
; file's position, write(2) puts bytes there, lseek(2) moves the position, and SEEK_END finds the device's size. Each
; device is an EXTENT of sectors: a start on its disk and a length.
;   fd0, fd1     a whole floppy: from sector 0, FD_CYLINDERS cylinders of two sides, at the sectors per track learnt
;                at the drive's first read (disk_probe) and kept (a floppy is not changed while perdiaOS runs:
;                TD-018; a 360 KB disk's end past its 40 cylinders reads as EIO). Read only (written in step 11c), and
;                no size: SEEK_END gives EINVAL (TECH_DEBT.md TD-300).
;   hda          the whole hard disk (drive 80h): every sector the controller reported (kernel/storage/hd.inc)
;   hda1-hda4    the MBR's four partitions: each its entry's start and length, read from sector 0 at every read,
;                write or size (hd_partition), so a table just written is the one used; an empty entry, or no MBR,
;                is ENXIO, as is /dev/hda on a machine with no hard disk
; Decided 2026-12-10 (step 11b): /dev/hda is the whole disk and /dev/hdaN its partitions, Linux's names and numbers
; (block major 3, minors 0-4) for the first disk of the AT's first channel, which the PS/2's one XTA disk stands for
; too; /dev/hda is one node of the kind NODE_HD, its unit (FILE_BLK_UNIT) the partition.
;
; Bytes go through the block cache a sector at a time (kernel/storage/disk.inc, disk_read_sector), by way of
; vfs_buffer. A WRITE is WRITE-THROUGH: each sector goes to the disk at once (disk_write_sector), and the cache's
; copies of it get the same bytes, so a raw device and a file system on it never see two versions of a sector; a
; sector written in part is read first and changed (read, modify, write). At a device's end a read gives 0 (the end of
; the file) and a write ENOSPC, as Linux's block devices do. Positions are 32 bits: a device of 4 GB or more has no
; size lseek can give (EFBIG); the PS/2's disk is 112 MB.

NODE_HD             equ 27              ; the kind of node of /dev/hda and its partitions (kernel/fs/vfs.inc)
FILE_BLK_UNIT       equ FILE_TTY_UNIT   ; a hard disk node's partition: 0 the whole disk, 1-4 (dev_t.unit)
HD_RDEV             equ 0x0300          ; /dev/hda: block major 3, minor 0; /dev/hdaN minor N
BLK_NAME_MAX        equ 10              ; "/dev/hda1 ", the longest a mount's source is in /dev/mounts
BLK_SECTOR_SHIFT    equ 9               ; a position >> 9 is its sector
BLK_SIZE_LIMIT      equ 0x80            ; a size of 2^23 sectors (this high word) or more is 4 GB: no 32-bit position

        section .rodata
blk_name_fd         db "/dev/fd", 0
blk_name_hd         db "/dev/hda", 0
blk_msg_hda         db "hda: ", 0
blk_msg_xta         db "XTA, IBM type ", 0
blk_msg_cmos        db " (CMOS ", 0
blk_msg_close       db ")", 0
blk_msg_ata_lba     db "ATA, LBA", 0
blk_msg_ata_chs     db "ATA, CHS", 0
blk_msg_comma       db ", ", 0
blk_msg_by          db " x ", 0
blk_msg_mb          db " MB", 0

        section .bss
dev_blk             resb blockdev_t_size    ; a floppy drive read as a block device, and its geometry
        alignb 2
dev_blk_spt         resw 2              ; each floppy drive's sectors per track, once learnt (0: not yet)
dev_blk_left        resw 1              ; the bytes a read or write has still to move
dev_blk_dev         resw 1              ; the blockdev_t of the device being read or written (dev_blk, hd_dev)
dev_blk_part        resb blkpart_t_size ; its extent: its first sector on the disk, its sectors

        section .text

; blk_extent: the drive and the extent of an open block device (this file's header).
;   in:  BX = the open file (NODE_FD0, NODE_FD1 or NODE_HD)
;   out: CF clear, dev_blk_dev and dev_blk_part set; or CF set and AX = EIO or ENXIO
blk_extent:
        push cx
        push dx
        push si
        push di
        cmp byte [bx + file_t.kind], NODE_HD
        jne .floppy
        mov word [dev_blk_dev], hd_dev  ; the hard disk's lasting blockdev_t (kernel/storage/hd.inc)
        mov al, [bx + FILE_BLK_UNIT]
        mov di, dev_blk_part
        STORAGE hd_partition
        jmp .done
.floppy:
        mov word [dev_blk_dev], dev_blk
        mov al, [bx + file_t.kind]
        sub al, NODE_FD0
        mov [dev_blk + blockdev_t.drive], al
        cbw
        mov si, ax
        shl si, 1                       ; SI = the drive's place in dev_blk_spt
        mov ax, [dev_blk_spt + si]
        test ax, ax
        jnz .known
        push si
        mov si, dev_blk
        STORAGE disk_probe              ; the geometry
        pop si
        jc .done
        mov ax, [dev_blk + blockdev_t.spt]
        mov [dev_blk_spt + si], ax
.known: mov [dev_blk + blockdev_t.spt], ax
        mov word [dev_blk + blockdev_t.heads], FDC_HEADS
        mov cx, FDC_HEADS * FD_CYLINDERS
        mul cx                          ; DX:AX = the disk's sectors (at most 36 * 2 * 80)
        mov [dev_blk_part + blkpart_t.sectors], ax
        mov [dev_blk_part + blkpart_t.sectors + 2], dx
        xor ax, ax
        mov [dev_blk_part + blkpart_t.start], ax
        mov [dev_blk_part + blkpart_t.start + 2], ax
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        ret

; blk_ioctl: ioctl on /dev/hda or a partition (kernel/syscall/sys_ioctl.inc): HDIO_GETGEO writes an hd_geometry_t
; (kernel/syscall/calls.inc) at the argument: the controller's heads, sectors per track and cylinders (hd_dev,
; hd_cylinders: kernel/storage/hd.inc), and the device's first sector on the disk.
;   in:  BX = the open file, CX = the request, DX = the argument (in the caller's segment)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (another request), ENXIO or EIO
blk_ioctl:
        mov ax, EINVAL
        cmp cx, HDIO_GETGEO
        jne .error
        call blk_extent                 ; dev_blk_part: the device's first sector
        jc .error
        push si
        push di
        mov si, vfs_stat                ; (a scratch buffer here)
        mov al, [hd_dev + blockdev_t.heads]
        mov ah, [hd_dev + blockdev_t.spt]
        mov [si + hd_geometry_t.heads], ax      ; heads, then sectors
        mov ax, [hd_cylinders]
        mov [si + hd_geometry_t.cylinders], ax
        mov ax, [dev_blk_part + blkpart_t.start]
        mov [si + hd_geometry_t.start], ax
        mov ax, [dev_blk_part + blkpart_t.start + 2]
        mov [si + hd_geometry_t.start + 2], ax
        mov di, dx
        mov cx, hd_geometry_t_size
        call copy_to_user
        pop di
        pop si
        xor ax, ax
        ret
.error: stc
        ret

; blk_lba: the sector of an open block device's position, as an LBA on its disk.
;   in:  BX = the open file (blk_extent done)
;   out: CF clear, DX:AX = the LBA and CX = the position's offset in the sector; or CF set at or past the device's
;        end
blk_lba:
        mov ax, [bx + file_t.pos]       ; DX:AX = the position >> 9: the sector in the device
        mov dx, [bx + file_t.pos + 2]
        shr ax, BLK_SECTOR_SHIFT
        mov cx, dx
        shl cx, 16 - BLK_SECTOR_SHIFT
        or ax, cx
        shr dx, BLK_SECTOR_SHIFT
        cmp dx, [dev_blk_part + blkpart_t.sectors + 2]
        ja .end
        jb .inside
        cmp ax, [dev_blk_part + blkpart_t.sectors]
        jae .end
.inside:
        add ax, [dev_blk_part + blkpart_t.start]
        adc dx, [dev_blk_part + blkpart_t.start + 2]
        mov cx, [bx + file_t.pos]
        and cx, SECTOR_SIZE - 1
        clc
        ret
.end:   stc
        ret

; dev_blk_read: read(fd, buffer, count) on a block device: the disk's bytes from the file's position, a sector at a
; time through vfs_buffer and the block cache.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the device's end); or CF set and AX = EIO or ENXIO (nothing read)
dev_blk_read:
        mov [dev_blk_left], dx
        mov di, cx                      ; DI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes read
        call blk_extent
        jc .error
.sector:
        cmp word [dev_blk_left], 0
        je .ok
        call blk_lba                    ; DX:AX = the sector, CX = where in it
        jc .ok                          ; the device's end
        push cx
        push di
        mov si, [dev_blk_dev]
        mov di, vfs_buffer
        STORAGE disk_read_sector
        pop di
        pop si                          ; SI = where in the sector
        jc .error
        mov cx, SECTOR_SIZE
        sub cx, si                      ; to the sector's end,
        cmp cx, [dev_blk_left]
        jbe .copy
        mov cx, [dev_blk_left]          ; at most what is left to read
.copy:  add si, vfs_buffer
        call copy_to_user
        add di, cx
        add bp, cx
        sub [dev_blk_left], cx
        add [bx + file_t.pos], cx
        adc word [bx + file_t.pos + 2], 0
        jmp .sector
.error: test bp, bp
        jnz .ok
        stc                             ; (AX = the error)
        ret
.ok:    mov ax, bp
        clc
        ret

; dev_blk_write: write(fd, buffer, count) on /dev/hda or a partition: the bytes go to the disk from the file's
; position, a sector at a time through vfs_buffer, each sector written at once (this file's header).
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written; or CF set and AX = ENOSPC (the device's end, nothing written), EROFS, EIO,
;        ENXIO or EFAULT (a bad buffer, nothing written)
dev_blk_write:
        mov [dev_blk_left], dx
        mov si, cx                      ; SI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes written
        test dx, dx
        jz .ok
        call blk_extent
        jc .error
.sector:
        cmp word [dev_blk_left], 0
        je .ok
        call blk_lba                    ; DX:AX = the sector, CX = where in it
        jc .full
        mov di, cx                      ; DI = where in the sector
        mov cx, SECTOR_SIZE
        sub cx, di                      ; CX = the bytes going into it: to its end,
        cmp cx, [dev_blk_left]
        jbe .part
        mov cx, [dev_blk_left]          ; at most what is left to write
.part:  cmp cx, SECTOR_SIZE
        je .fill                        ; the whole sector: nothing of it is kept
        push si                         ; a part: the rest of the sector is read first
        push di
        mov si, [dev_blk_dev]
        mov di, vfs_buffer
        STORAGE disk_read_sector
        pop di
        pop si
        jc .error
.fill:  add di, vfs_buffer
        call copy_from_user             ; (ES:DI: the kernel's)
        jc .fault                       ; a bad pointer: nothing more goes to the disk
        push bx
        push si
        mov bx, vfs_buffer
        mov si, [dev_blk_dev]
        STORAGE disk_write_sector
        pop si
        pop bx
        jc .error
        add si, cx
        add bp, cx
        sub [dev_blk_left], cx
        add [bx + file_t.pos], cx
        adc word [bx + file_t.pos + 2], 0
        jmp .sector
.fault: mov ax, bp
        jmp user_fault_after            ; the bytes written before it, or EFAULT
.full:  mov ax, ENOSPC
.error: test bp, bp
        jnz .ok
        stc                             ; (AX = the error)
        ret
.ok:    mov ax, bp
        clc
        ret

; blk_size: the size of /dev/hda or a partition in bytes, for lseek's SEEK_END (kernel/fs/files.inc).
;   in:  BX = the open file (NODE_HD)
;   out: CF clear and DI:AX = the size; or CF set and AX = ENXIO, EIO or EFBIG (4 GB or more)
blk_size:
        push cx
        push dx
        call blk_extent
        jc .done
        mov ax, [dev_blk_part + blkpart_t.sectors]
        mov dx, [dev_blk_part + blkpart_t.sectors + 2]
        cmp dx, BLK_SIZE_LIMIT
        jae .big
        mov di, dx                      ; DI:AX = the sectors << 9
        shl di, BLK_SECTOR_SHIFT
        mov cx, ax
        shr cx, 16 - BLK_SECTOR_SHIFT
        or di, cx
        shl ax, BLK_SECTOR_SHIFT
        clc
        jmp .done
.big:   mov ax, EFBIG
        stc
.done:  pop dx
        pop cx
        ret

; blk_mount_source: the drive, partition and device number of mount's source, which must be a block device.
;   in:  nothing (vfs_node: the source's node)
;   out: CF clear, AL = the drive, AH = the partition (0: the whole device) and CX = the device's number; or CF set
;        and AX = ENOTBLK
blk_mount_source:
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_HD
        je .hd
        sub al, NODE_FD0
        cmp al, NODE_FD1 - NODE_FD0
        ja .not_block
        xor ah, ah
        mov cx, FD0_RDEV
        add cx, ax
        clc
        ret
.hd:    mov ah, [vfs_node + FILE_BLK_UNIT]
        mov al, HD_DRIVE
        mov cl, ah
        xor ch, ch
        add cx, HD_RDEV
        clc
        ret
.not_block:
        mov ax, ENOTBLK
        stc
        ret

; blk_volume_name: a pfs volume's device as /dev/mounts names it, and a space: "/dev/fd1 ", "/dev/hda1 ".
;   in:  SI = the volume (kernel/storage/pfs.inc), DI = where the name goes
;   out: DI = past it
blk_volume_name:
        push ax
        push si
        mov al, [si + pfs_volume_t.part]
        mov ah, [si + pfs_volume_t.disk + blockdev_t.drive]
        mov si, blk_name_hd
        cmp ah, DISK_FIRST_HARD
        jae .name
        mov si, blk_name_fd
        mov al, ah                      ; a floppy: its drive's digit
        add al, '0'
        call dev_append
        jmp .digit
.name:  call dev_append
        test al, al
        jz .space                       ; the whole disk: no digit
        add al, '0'
.digit: stosb
.space: mov al, ' '
        stosb
        pop si
        pop ax
        ret

; blk_banner: the hard disk's line of the banner, as the controller described it at start (kernel/storage/hd.inc):
; "hda: XTA, IBM type 9 (CMOS 9), 900 x 15 x 17, 112 MB" on the PS/2, "hda: ATA, LBA, 900 x 15 x 17, 112 MB" in
; QEMU; nothing when there is no hard disk. It is the XTA driver's self-check, read on the PS/2's screen.
;   in:  nothing
;   out: nothing
blk_banner:
        pusha
        cmp byte [hd_kind], HD_NONE
        je .done
        mov si, blk_msg_hda
        call console_puts
        cmp byte [hd_kind], HD_XTA
        jne .ata
        mov si, blk_msg_xta
        call console_puts
        mov al, [hd_type]
        xor ah, ah
        call console_put_dec
        mov si, blk_msg_cmos
        call console_puts
        mov al, [hd_cmos_type]
        xor ah, ah
        call console_put_dec
        mov si, blk_msg_close
        jmp .geometry
.ata:   mov si, blk_msg_ata_chs
        cmp byte [hd_lba], 0
        je .geometry
        mov si, blk_msg_ata_lba
.geometry:
        call console_puts
        mov si, blk_msg_comma
        call console_puts
        mov ax, [hd_cylinders]
        call console_put_dec
        mov si, blk_msg_by
        call console_puts
        mov ax, [hd_dev + blockdev_t.heads]
        call console_put_dec
        mov si, blk_msg_by
        call console_puts
        mov ax, [hd_dev + blockdev_t.spt]
        call console_put_dec
        mov si, blk_msg_comma
        call console_puts
        mov ax, [hd_sectors]            ; the size in MB: the sectors >> 11
        mov dx, [hd_sectors + 2]
        shr ax, 11
        shl dx, 16 - 11
        or ax, dx
        call console_put_dec
        mov si, blk_msg_mb
        call console_puts
        call console_newline
.done:  popa
        ret
