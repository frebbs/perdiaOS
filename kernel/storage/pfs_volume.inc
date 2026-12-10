; kernel/storage/pfs_volume.inc: a pfs volume's state on the disk: the mount rules, sync and unmount.
;
; Job: docs/PFS.md's mount rules ("What is to come with the hard disk"; decided 2026-12-07, done 2026-12-10 in step
; 11c) and the writing of everything that waits in the caches:
;   pfs_mount_mode  at mount: READ-WRITE only when the volume was unmounted cleanly (its state's clean bit set and no
;                   errors bit) and read-only was not asked for; the clean bit is then cleared, mount_count goes up and
;                   mount_time is now, and the superblock is written AT ONCE: from here on a crash leaves the volume
;                   marked unclean, and the next mount is read-only until fsck has checked it. A disk that refuses the
;                   write (write-protected) is mounted read-only. Any other volume is mounted READ-ONLY and nothing is
;                   written to it
;   pfs_sync        the dirty inodes stored, the free counts and write_time put in the superblock, every dirty block of
;                   the volume's drive written (the sync system call, fsync, the timer's write-back every few seconds,
;                   kernel/storage/gate.inc); with PFS_SYNC_CLEAN (reboot, halt) the volume is then marked clean as
;                   umount marks it, since nothing writes after them
;   pfs_unmount     everything written, then the clean bit set and the superblock written LAST, then its copy (the
;                   volume's last block, docs/PFS.md "The superblock's copy"), then the volume forgotten
; The free counts are kept in the volume while it is mounted (its two pfs_bitmap_t) and written into the superblock
; at each sync. write_time is set only when something changed since the superblock was last written
; (PFS_VOL_CHANGED), so a sync with nothing to do writes nothing.

        section .storage

; pfs_mount_mode: read-write or read-only, by the mount rules (this file's header). Called by pfs_mount once the
; superblock and the root have been checked.
;   in:  SI = the volume, pfs_mount_flags = mount's flags
;   out: DX = PFS_MOUNTED_RW, PFS_MOUNTED_RO, PFS_MOUNTED_UNCLEAN or PFS_MOUNTED_LOCKED
pfs_mount_mode:
        push ax
        push bx
        push es
        mov dx, PFS_MOUNTED_RO
        test word [pfs_mount_flags], MS_RDONLY
        jnz .done
        mov ax, PFS_SUPERBLOCK
        xor dx, dx
        call pfs_block_read             ; AX:BX = the superblock (in the cache: just read)
        mov dx, PFS_MOUNTED_UNCLEAN
        jc .done
        mov es, ax
        test word [es:bx + pfs_super_t.state], PFS_STATE_CLEAN
        jz .done
        test word [es:bx + pfs_super_t.state], PFS_STATE_ERRORS
        jnz .done
        and word [es:bx + pfs_super_t.state], ~PFS_STATE_CLEAN & 0xFFFF
        inc word [es:bx + pfs_super_t.mount_count]
        KCALL clock_read                ; DX:AX = now
        mov [es:bx + pfs_super_t.mount_time], ax
        mov [es:bx + pfs_super_t.mount_time + 2], dx
        call pfs_block_sync             ; at once: unclean on the disk before anything else is written
        jc .locked
        or byte [si + pfs_volume_t.flags], PFS_VOL_RW
        mov dx, PFS_MOUNTED_RW
        jmp .done
.locked:
        mov al, [si + pfs_volume_t.disk + blockdev_t.drive]
        call bcache_drop                ; the superblock changed in memory goes (read again from the disk)
        mov dx, PFS_MOUNTED_LOCKED
.done:  pop es
        pop bx
        pop ax
        ret

; pfs_sync: write what is changed on the volumes mounted read-write (this file's header).
;   in:  AL = the mount table's slot, or PFS_SYNC_ALL; AH = 0, or PFS_SYNC_CLEAN to mark each volume clean after
;   out: CF clear; or CF set and AX = the first error (each volume is tried all the same)
pfs_sync:
        push bx
        push cx
        push si
        xor cx, cx                      ; CX = the first error (0: none)
        mov bx, ax                      ; BL = the slot wanted, BH = the flag
        xor al, al
.slot:  cmp bl, PFS_SYNC_ALL
        je .this
        cmp al, bl
        jne .next
.this:  call pfs_volume_of              ; SI = the volume
        test byte [si + pfs_volume_t.flags], PFS_VOL_RW
        jz .next
        push ax
        mov ah, bh
        call pfs_volume_sync
        jnc .synced
        jcxz .first
        jmp .synced
.first: mov cx, ax
.synced:
        pop ax
.next:  inc al
        cmp al, PFS_VOLUMES
        jb .slot
        mov ax, bx
        jcxz .ok
        mov ax, cx
        stc
        jmp .done
.ok:    cmp bl, PFS_SYNC_ALL
        jne .done                       ; (CF clear)
        mov byte [storage_unsynced], 0  ; everything is on the disk
        clc
.done:  pop si
        pop cx
        pop bx
        ret

; pfs_volume_sync: write what is changed on one volume: its dirty inodes, its free counts in the superblock, every
; dirty block of its drive; with PFS_SYNC_CLEAN, then the superblock with the clean bit set, last, and its copy.
;   in:  SI = the volume (mounted read-write), AH = 0 or PFS_SYNC_CLEAN
;   out: CF clear; or CF set and AX = the first error
pfs_volume_sync:
        push bx
        push ax
        call pfs_icache_flush
        jc .error
        test ah, PFS_SYNC_CLEAN
        jnz .flush
        xor al, al
        call pfs_super_put              ; the counts, left dirty: written with the rest
        jc .error
.flush: mov al, [si + pfs_volume_t.disk + blockdev_t.drive]
        call bcache_flush
        jc .error
        pop ax
        push ax
        test ah, PFS_SYNC_CLEAN
        jz .ok
        mov al, 1
        call pfs_super_put              ; the clean bit, and the superblock written last ...
        jc .error
        call pfs_block_sync
        jc .error
        call pfs_super_backup           ; ... then its copy
        jc .error
.ok:    pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop bx
        ret

; pfs_super_put: put the volume's free counts into its superblock (in the cache, made dirty), and write_time when the
; volume changed since it was last put there; with AL = 1, set its clean bit too. The superblock is the block last
; read on return (for pfs_block_sync).
;   in:  SI = the volume, AL = 1 to mark it clean, 0 not to
;   out: CF clear; or CF set and AX = EIO
pfs_super_put:
        push bx
        push cx
        push dx
        push es
        mov cl, al
        mov ax, PFS_SUPERBLOCK
        xor dx, dx
        call pfs_block_read             ; AX:BX
        jc .done
        mov es, ax
        mov ax, [si + pfs_volume_t.bmap_blocks + pfs_bitmap_t.free]
        mov [es:bx + pfs_super_t.free_blocks], ax
        mov ax, [si + pfs_volume_t.bmap_blocks + pfs_bitmap_t.free + 2]
        mov [es:bx + pfs_super_t.free_blocks + 2], ax
        mov ax, [si + pfs_volume_t.bmap_inodes + pfs_bitmap_t.free]
        mov [es:bx + pfs_super_t.free_inodes], ax
        mov ax, [si + pfs_volume_t.bmap_inodes + pfs_bitmap_t.free + 2]
        mov [es:bx + pfs_super_t.free_inodes + 2], ax
        test byte [si + pfs_volume_t.flags], PFS_VOL_CHANGED
        jz .state
        KCALL clock_read
        mov [es:bx + pfs_super_t.write_time], ax
        mov [es:bx + pfs_super_t.write_time + 2], dx
.state: test cl, cl
        jz .put
        or word [es:bx + pfs_super_t.state], PFS_STATE_CLEAN
.put:   call pfs_block_dirty
        and byte [si + pfs_volume_t.flags], ~PFS_VOL_CHANGED & 0xFF
        clc
.done:  pop es
        pop dx
        pop cx
        pop bx
        ret

; pfs_super_backup: write the superblock's copy into the volume's last block (when it has one), at once.
;   in:  SI = the volume (its superblock up to date)
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_super_backup:
        push bx
        push cx
        push dx
        push si
        push di
        push es
        mov ax, [si + pfs_volume_t.backup]
        mov dx, [si + pfs_volume_t.backup + 2]
        mov bx, ax
        or bx, dx
        jz .done                        ; none (CF clear)
        call pfs_block_new              ; AX:BX = the copy's block (zeroed, dirty)
        jc .done
        push word [bcache_last]         ; its header,
        push ax                         ; its selector
        push bx                         ; and offset
        mov ax, PFS_SUPERBLOCK
        xor dx, dx
        call pfs_block_read             ; AX:BX = the superblock (in the cache: just written)
        pop di                          ; ES:DI = the copy
        pop es
        pop dx                          ; DX = the copy's header
        jc .done
        mov [bcache_last], dx           ; (the copy is the block to write)
        push si
        push ds
        mov si, bx
        mov cx, PFS_BLOCK_SIZE / 2
        mov ds, ax
        rep movsw
        pop ds
        pop si
        call pfs_block_sync
.done:  pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_unmount: unmount a slot's volume: one mounted read-write is written whole and marked clean (pfs_volume_sync with
; PFS_SYNC_CLEAN); then the volume, its inodes and its drive's blocks are forgotten.
;   in:  AL = the slot
;   out: CF clear; or CF set and AX = the error of a write (the volume stays mounted then)
pfs_unmount:
        push si
        call pfs_volume_of
        test byte [si + pfs_volume_t.flags], PFS_VOL_RW
        jz .forget
        push ax
        mov ah, PFS_SYNC_CLEAN
        call pfs_volume_sync
        jc .failed
        pop ax
.forget:
        mov word [si + pfs_volume_t.blocks], 0
        mov word [si + pfs_volume_t.blocks + 2], 0
        mov byte [si + pfs_volume_t.flags], 0
        call pfs_cache_drop
        clc
        jmp .done
.failed:
        add sp, 2                       ; AX holds the error
        stc
.done:  pop si
        ret
