; kernel/storage/pfs_cache.inc: the pfs driver's blocks, through the block cache, and its inode cache.
;
; Job: give kernel/storage/pfs.inc and the files that write pfs the blocks and inodes they read and change, without
; the disk each time.
;   BLOCKS: pfs_block_read turns a volume's block number into the LBA of its first sector (start + 2 * block) and
;     asks the block cache (kernel/storage/bcache.inc), which keeps whole tracks of the disk in extended memory;
;     pfs_block_new gives a block that is to be written whole without reading it (a block just allocated). A block
;     changed is marked with pfs_block_dirty (written back later) or pfs_block_sync (written now: an ordered write of
;     docs/PFS.md); both apply to the block last read or made, and note that the volume changed (PFS_VOL_CHANGED,
;     for the superblock's write_time).
;     Decided 2026-12-10: pfs's own 4 buffers in the kernel's tables are gone; every block a walk passes through (a
;     directory block, an inode table block, blocks of pointers, the data block) stays in the shared cache.
;   THE INODE CACHE: PFS_INODE_CACHE inodes (the 64 bytes of each, with its volume and number), found or read by
;     pfs_inode_get. An inode handed out stays where it is until PFS_INODE_CACHE - 1 other inodes have been asked
;     for: a routine that changes an inode asks for it again after it has asked for others. Its entries stay in the
;     kernel's .bss (576 bytes), so an inode is read and changed through DS, as the VFS does too.
;     Since step 11c an entry may be DIRTY: changed in the cache (pfs_inode_dirty) and not yet in its block of the
;     inode table. pfs_inode_store puts it there (the block is then dirty, written back with the others): when the
;     entry is taken for another inode, and for every dirty inode of a volume at a sync (pfs_icache_flush).
;     pfs_inode_write puts it there and writes the block at once (an ordered write: a new inode before the entry
;     naming it, a link count up before a new link, a freed inode before its blocks can be given to another file).
; "Longest ago" is told by a counter, pfs_clock, which counts every look-up; after 65 536 of them it wraps round, and
; for a while an inode used just before the wrap seems newer than it is: a worse choice, never a wrong inode.

PFS_INODE_CACHE     equ 8

; An inode cache entry.
struc pfs_icache_t
    .used       resw 1                  ; pfs_clock when it was last used
    .valid      resb 1                  ; 0: it holds nothing
    .dirty      resb 1                  ; 1: changed since it was read or stored
    .volume     resw 1                  ; the pfs_volume_t it belongs to
    .number     resw 1
    .inode      resb pfs_inode_t_size
endstruc

        section .bss
pfs_clock           resw 1
pfs_icache          resb PFS_INODE_CACHE * pfs_icache_t_size
pfs_icache_end:

        section .storage

; pfs_cache_drop: forget a volume's inodes, and the block cache's blocks of its drive when it is a floppy (a disk was
; mounted or unmounted: it may be another). What was dirty is lost: pfs_unmount writes it all first.
;   in:  SI = the volume (its drive set)
;   out: nothing
pfs_cache_drop:
        push ax
        push bx
        mov bx, pfs_icache
.inode: cmp [bx + pfs_icache_t.volume], si
        jne .other
        mov byte [bx + pfs_icache_t.valid], 0
        mov byte [bx + pfs_icache_t.dirty], 0
.other: add bx, pfs_icache_t_size
        cmp bx, pfs_icache_end
        jb .inode
        mov al, [si + pfs_volume_t.disk + blockdev_t.drive]
        cmp al, DISK_FIRST_HARD
        jae .kept                       ; a hard disk's blocks stay: it cannot change, and another partition's
        call bcache_drop                ; volume may have dirty blocks there
.kept:  pop bx
        pop ax
        ret

; pfs_lru: keep in DI the inode cache entry to reuse, as a search goes through it: an empty one if there is one, else
; the one used longest ago.
;   in:  BX = an entry, DI = the one chosen so far (0: none yet)
;   out: DI = the one chosen now
pfs_lru:
        push ax
        test di, di
        jz .take
        cmp byte [di + pfs_icache_t.valid], 0
        je .keep                        ; an empty one is not bettered
        cmp byte [bx + pfs_icache_t.valid], 0
        je .take
        mov ax, [bx + pfs_icache_t.used]
        cmp ax, [di + pfs_icache_t.used]
        jae .keep
.take:  mov di, bx
.keep:  pop ax
        ret

; pfs_block_lba: a volume's block as the LBA of its first sector (start + 2 * block); the number must be inside the
; volume.
;   in:  SI = the volume, DX:AX = the block's number
;   out: CF clear and DX:AX = the LBA; or CF set and AX = EIO
pfs_block_lba:
        cmp dx, [si + pfs_volume_t.blocks + 2]
        ja .eio
        jb .inside
        cmp ax, [si + pfs_volume_t.blocks]
        jae .eio
.inside:
        shl ax, 1
        rcl dx, 1
        add ax, [si + pfs_volume_t.start]
        adc dx, [si + pfs_volume_t.start + 2]
        clc
        ret
.eio:   mov ax, EIO
        stc
        ret

; pfs_block_read: a block of a volume, through the block cache. Its number must be inside the volume.
;   in:  SI = the volume (a pfs_volume_t: its blockdev_t first), DX:AX = the block's number
;   out: CF clear and AX:BX = the block (1 KB in the cache; AX a selector, the caller loads it and puts its own
;        segment register back; valid until the next block read); or CF set and AX = EIO
pfs_block_read:
        push dx
        call pfs_block_lba
        jc .done
        call bcache_read                ; AX:BX
.done:  pop dx
        ret

; pfs_block_new: a block of a volume that is to be written whole (one just allocated): zeroed in the cache, not read
; from the disk, and dirty.
;   in:  SI = the volume, DX:AX = the block's number
;   out: CF clear and AX:BX = the block (as pfs_block_read's); or CF set and AX = EIO
pfs_block_new:
        push dx
        call pfs_block_lba
        jc .done
        call bcache_new                 ; AX:BX
        jc .done
        or byte [si + pfs_volume_t.flags], PFS_VOL_CHANGED
.done:  pop dx
        ret

; pfs_block_dirty: the block last read or made (pfs_block_read, pfs_block_new) has been changed: written back later.
;   in:  SI = the volume
;   out: nothing
pfs_block_dirty:
        or byte [si + pfs_volume_t.flags], PFS_VOL_CHANGED
        jmp bcache_dirty                ; (SI: the volume's blockdev_t, at its start)

; pfs_block_sync: the block last read or made has been changed, and is written to the disk now (an ordered write).
;   in:  SI = the volume
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_block_sync:
        or byte [si + pfs_volume_t.flags], PFS_VOL_CHANGED
        jmp bcache_sync

; pfs_inode_place: where an inode is: inode n is entry (n - 1) % 16 of block inode_table + (n - 1) / 16.
;   in:  SI = the volume, AX = the inode's number (1 or more)
;   out: DX:AX = its block, CX = its offset in the block
pfs_inode_place:
        dec ax
        mov cx, ax
        and cx, PFS_INODES_MASK
        shl cx, PFS_INODE_SHIFT
        shr ax, PFS_INODES_SHIFT
        xor dx, dx
        add ax, [si + pfs_volume_t.inode_table]
        adc dx, [si + pfs_volume_t.inode_table + 2]
        ret

; pfs_inode_get: an inode of a volume, from the inode cache or from the inode table. An entry taken for it that holds
; a dirty inode is stored first (so a block may be read: no block is held across this call).
;   in:  SI = the volume, AX = the inode's number
;   out: CF clear and BX = the inode (64 bytes, in the cache); or CF set and AX = EIO (a number outside the table,
;        or a block that cannot be read)
pfs_inode_get:
        push cx
        push dx
        push di
        push ax                         ; (kept, unless an error comes back in it)
        test ax, ax
        jz .eio
        cmp ax, [si + pfs_volume_t.inodes]
        ja .eio
        inc word [pfs_clock]
        mov bx, pfs_icache
        xor di, di
.find:  cmp byte [bx + pfs_icache_t.valid], 0
        je .other
        cmp [bx + pfs_icache_t.volume], si
        jne .other
        cmp [bx + pfs_icache_t.number], ax
        je .hit
.other: call pfs_lru
        add bx, pfs_icache_t_size
        cmp bx, pfs_icache_end
        jb .find
        cmp byte [di + pfs_icache_t.dirty], 0   ; not there: into the entry chosen, stored first if dirty
        je .free
        call pfs_inode_store
        jc .error
.free:  mov byte [di + pfs_icache_t.valid], 0
        mov [di + pfs_icache_t.volume], si
        mov [di + pfs_icache_t.number], ax
        call pfs_inode_place            ; DX:AX = the block, CX = the offset
        call pfs_block_read             ; AX:BX = the block
        jc .error
        push si
        push di
        push ds
        mov si, bx
        add si, cx
        add di, pfs_icache_t.inode
        mov cx, PFS_INODE_SIZE / 2
        mov ds, ax                      ; from the block, in the cache, to the inode cache (ES: the kernel's)
        rep movsw
        pop ds
        pop di
        pop si
        mov byte [di + pfs_icache_t.valid], 1
        mov bx, di
        pop ax
        push ax
.hit:   mov cx, [pfs_clock]
        mov [bx + pfs_icache_t.used], cx
        add bx, pfs_icache_t.inode
        pop ax
        clc
        jmp .done
.eio:   mov ax, EIO
.error: add sp, 2
        stc
.done:  pop di
        pop dx
        pop cx
        ret

; pfs_inode_store: copy an inode of the cache into its block of the inode table, which becomes dirty (written back
; with the others); the entry is clean again.
;   in:  DI = the cache entry (valid)
;   out: CF clear; or CF set and AX = EIO
pfs_inode_store:
        push bx
        push cx
        push dx
        push si
        push es
        push ax                         ; (kept, unless an error comes back in it)
        mov si, [di + pfs_icache_t.volume]
        mov ax, [di + pfs_icache_t.number]
        call pfs_inode_place            ; DX:AX = the block, CX = the offset
        call pfs_block_read             ; AX:BX
        jc .error
        push si
        push di
        mov es, ax                      ; to the block, in the cache
        lea si, [di + pfs_icache_t.inode]
        mov di, bx
        add di, cx
        mov cx, PFS_INODE_SIZE / 2
        rep movsw
        pop di
        pop si
        call pfs_block_dirty
        mov byte [di + pfs_icache_t.dirty], 0
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop es
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_inode_dirty: an inode in the cache has been changed: it is stored at the next sync, or when its entry is taken.
;   in:  DI = the inode (pfs_inode_get's BX, pfs_node_inode's DI)
;   out: nothing
pfs_inode_dirty:
        push bx
        mov byte [di - pfs_icache_t.inode + pfs_icache_t.dirty], 1
        mov bx, [di - pfs_icache_t.inode + pfs_icache_t.volume]
        or byte [bx + pfs_volume_t.flags], PFS_VOL_CHANGED
        mov byte [storage_unsynced], 1
        pop bx
        ret

; pfs_inode_write: an inode in the cache, stored in its block and the block written to the disk now (an ordered
; write, docs/PFS.md).
;   in:  DI = the inode
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_inode_write:
        push si
        push di
        sub di, pfs_icache_t.inode
        call pfs_inode_store
        jc .done
        mov si, [di + pfs_icache_t.volume]
        call pfs_block_sync             ; (the inode's block: the last one read)
.done:  pop di
        pop si
        ret

; pfs_icache_flush: store every dirty inode of a volume (for a sync).
;   in:  SI = the volume
;   out: CF clear; or CF set and AX = EIO (the others are stored all the same)
pfs_icache_flush:
        push cx
        push di
        xor cx, cx                      ; CX = the first error (0: none)
        mov di, pfs_icache
.next:  cmp byte [di + pfs_icache_t.valid], 0
        je .skip
        cmp byte [di + pfs_icache_t.dirty], 0
        je .skip
        cmp [di + pfs_icache_t.volume], si
        jne .skip
        push ax
        call pfs_inode_store
        jnc .stored
        jcxz .first
        jmp .stored
.first: mov cx, ax
.stored:
        pop ax
.skip:  add di, pfs_icache_t_size
        cmp di, pfs_icache_end
        jb .next
        jcxz .ok
        mov ax, cx
        stc
        jmp .done
.ok:    clc
.done:  pop di
        pop cx
        ret
