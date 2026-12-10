; kernel/storage/bcache_write.inc: the block cache's writing: blocks changed in memory, and written back to the drives.
;
; Job: let pfs write through the block cache (kernel/storage/bcache.inc has its design; docs/STORAGE.md, "Writing").
; A file system changes a block in its buffer and says so; the buffer is then DIRTY: newer than the disk.
;   bcache_new        a block about to be written whole: a buffer for it without reading the drive, zeroed
;   bcache_dirty      the block last handed out has been changed: written back later (WRITE-BACK)
;   bcache_sync       ... and written to the drive at once (the ORDERED writes of docs/PFS.md, "Order of writes")
;   bcache_write_back a dirty buffer written, with the dirty blocks beside it on the disk
;   bcache_flush      every dirty buffer of a drive (or of all): sync, umount, reboot and halt, the timer
; THE LAST BLOCK. bcache_read and bcache_new keep the header of the block they hand out in bcache_last; the caller
; changes the bytes and then calls bcache_dirty or bcache_sync before it asks for another block (no caller keeps two
; blocks at once, docs/STORAGE.md). The buffer remembers the blockdev_t it is to be written through (bcache_t.dev):
; the volume's, which lasts while the volume is mounted.
; WRITING A RUN. A write of one block to a floppy waits for the sector to come round under the head (up to a turn of
; the disk, 200 ms), and a cylinder costs about the same as one block. So bcache_write_back writes a dirty block
; together with the dirty blocks next to it on the disk (before it and after it, up to BCACHE_RUN_BLOCKS: the track
; buffer's 18 KB), copied side by side into the track buffer and written by disk_write_run in one command a
; cylinder. A file written in one go lies in consecutive blocks (pfs allocates next-fit), so a sync writes it in a
; few commands. Blocks written early that way are only ever ones that may be written at any time: every write that
; must come before another is made at once (bcache_sync) at the moment its order requires.
; storage_unsynced is set by every change; pfs_sync clears it once everything is on the disk, and the timer's
; write-back (kernel/storage/gate.inc, storage_tick) looks at it.

BCACHE_RUN_BLOCKS   equ DISK_TRACK_SECTORS * SECTOR_SIZE / BCACHE_BLOCK     ; 18: a run written in one go, at most

        section .bss
storage_unsynced    resb 1              ; 1: something changed in memory is not on the disk yet
        alignb 2
bcache_run_lba      resd 1              ; bcache_write_back: the first sector of the run it writes

        section .storage

; bcache_new: a block that is about to be written whole (a block just allocated): found in the cache, or given a
; buffer without reading the drive; its bytes are zeroed, it is valid and dirty and the most recently used.
;   in:  SI = the blockdev_t, DX:AX = the LBA of its first sector
;   out: CF clear and AX:BX = its 1 KB (AX a selector, as bcache_read's); or CF set and AX = the error of the write
;        that made room
bcache_new:
        push cx
        push di
        push es
        push SEL_BCACHE
        pop es
        mov cl, [si + blockdev_t.drive]
        call bcache_find
        jnc .have
        call bcache_take                ; (a dirty buffer may be written back first)
        jc .done
        mov [es:bx + bcache_t.lba], ax
        mov [es:bx + bcache_t.lba + 2], dx
        mov [es:bx + bcache_t.drive], cl
        mov byte [es:bx + bcache_t.flags], BCACHE_VALID
        call bcache_rehash
.have:  call bcache_touch
        mov [bcache_last], bx
        call bcache_dirty               ; (through SI's blockdev_t)
        call bcache_data                ; AX:DI = its bytes
        mov bx, di
        mov es, ax
        push ax
        xor ax, ax
        mov cx, BCACHE_BLOCK_WORDS
        rep stosw
        pop ax
        clc
.done:  pop es
        pop di
        pop cx
        ret

; bcache_dirty: the block last handed out (bcache_last) has been changed in memory: it is DIRTY, to be written
; through the blockdev_t given, and the system has something to write (storage_unsynced).
;   in:  SI = the blockdev_t
;   out: nothing
bcache_dirty:
        push bx
        push es
        push SEL_BCACHE
        pop es
        mov bx, [bcache_last]
        or byte [es:bx + bcache_t.flags], BCACHE_DIRTY
        mov [es:bx + bcache_t.dev], si
        mov byte [storage_unsynced], 1
        pop es
        pop bx
        ret

; bcache_sync: bcache_dirty, and the block written to its drive now (with any dirty neighbours).
;   in:  SI = the blockdev_t
;   out: CF clear; or CF set and AX = the error (EIO, EROFS)
bcache_sync:
        call bcache_dirty
        push bx
        push es
        push SEL_BCACHE
        pop es
        mov bx, [bcache_last]
        call bcache_write_back
        pop es
        pop bx
        ret

; bcache_write_back: write a dirty buffer to its drive and mark it clean, together with the dirty buffers of the
; blocks beside it on the disk (this file's header, "Writing a run"); a clean one is left alone.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: CF clear; or CF set and AX = the error (nothing of the run is marked clean then)
bcache_write_back:
        test byte [es:bx + bcache_t.flags], BCACHE_DIRTY
        jnz .dirty
        clc
        ret
.dirty: push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ax                         ; (kept, unless an error comes back in it)
        mov ax, [es:bx + bcache_t.lba]
        mov dx, [es:bx + bcache_t.lba + 2]
        mov cl, [es:bx + bcache_t.drive]
        mov si, [es:bx + bcache_t.dev]
        mov bp, BCACHE_RUN_BLOCKS - 1   ; BP = how many blocks before it may join the run
.back:  test bp, bp
        jz .start
        push bx
        sub ax, BCACHE_BLOCK / SECTOR_SIZE
        sbb dx, 0
        jc .first                       ; (before sector 0)
        call bcache_run_member
        jc .first
        add sp, 2                       ; it joins: BX = it
        dec bp
        jmp .back
.first: pop bx                          ; the run starts at the last one that joined
        mov ax, [es:bx + bcache_t.lba]
        mov dx, [es:bx + bcache_t.lba + 2]
.start: mov [bcache_run_lba], ax
        mov [bcache_run_lba + 2], dx
        xor di, di                      ; DI = where the next block goes in the track buffer
        xor bp, bp                      ; BP = the blocks in the run
.copy:  call bcache_copy_out
        add di, BCACHE_BLOCK
        inc bp
        cmp bp, BCACHE_RUN_BLOCKS
        jae .write
        add ax, BCACHE_BLOCK / SECTOR_SIZE
        adc dx, 0
        call bcache_run_member          ; BX = the next block's buffer, if it joins
        jnc .copy
.write: mov ax, [bcache_run_lba]
        mov dx, [bcache_run_lba + 2]
        mov cx, bp
        shl cx, 1                       ; (two sectors a block)
        push es
        push ds                         ; ES: the kernel's, as for every routine
        pop es
        call disk_write_run
        pop es
        jc .failed
        mov cl, [si + blockdev_t.drive]
.clean: call bcache_find                ; each block of the run is clean now
        and byte [es:bx + bcache_t.flags], ~BCACHE_DIRTY & 0xFF
        add ax, BCACHE_BLOCK / SECTOR_SIZE
        adc dx, 0
        dec bp
        jnz .clean
        pop ax
        clc
        jmp .done
.failed:
        add sp, 2                       ; AX holds the error
        stc
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; bcache_run_member: is a block in the cache, dirty, and written through the same blockdev_t as a run's? (Then it
; may join the run.)
;   in:  CL = the drive, DX:AX = the block's first sector, SI = the run's blockdev_t; ES = SEL_BCACHE
;   out: CF clear and BX = its header; or CF set when it does not join
bcache_run_member:
        call bcache_find
        jc .done
        test byte [es:bx + bcache_t.flags], BCACHE_DIRTY
        jz .no
        cmp [es:bx + bcache_t.dev], si
        je .done                        ; (CF clear: equal)
.no:    stc
.done:  ret

; bcache_copy_out: copy a buffer's block into the track buffer, for a write.
;   in:  BX = the header, DI = where in the track buffer (an offset from disk_track); ES = SEL_BCACHE
;   out: nothing
bcache_copy_out:
        push ax
        push cx
        push si
        push di
        push ds
        push es
        push di
        call bcache_data                ; AX:DI = the block's bytes
        mov si, di
        pop di
        add di, disk_track
        mov cx, BCACHE_BLOCK_WORDS
        mov ds, ax
        push KTAB_SEG
        pop es
        rep movsw
        pop es
        pop ds
        pop di
        pop si
        pop cx
        pop ax
        ret

; bcache_flush: write back every dirty buffer of a drive (or of every drive), oldest first, each with its run: for
; sync, umount, reboot and halt, and the timer's write-back. Each is tried even when one before it failed.
;   in:  AL = the drive, or BCACHE_ALL_DRIVES
;   out: CF clear; or CF set and AX = the first error
bcache_flush:
        push bx
        push cx
        push es
        push SEL_BCACHE
        pop es
        xor cx, cx                      ; CX = the first error (0: none)
        mov bx, [bcache_oldest]
.next:  test bx, bx
        jz .done
        test byte [es:bx + bcache_t.flags], BCACHE_DIRTY
        jz .skip
        cmp al, BCACHE_ALL_DRIVES
        je .write
        cmp [es:bx + bcache_t.drive], al
        jne .skip
.write: push ax
        call bcache_write_back
        jnc .written
        jcxz .first
        jmp .written
.first: mov cx, ax
.written:
        pop ax
.skip:  mov bx, [es:bx + bcache_t.newer]
        jmp .next
.done:  jcxz .ok
        mov ax, cx
        stc
        jmp .out
.ok:    clc
.out:   pop es
        pop cx
        pop bx
        ret
