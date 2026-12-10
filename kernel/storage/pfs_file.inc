; kernel/storage/pfs_file.inc: a pfs file's blocks: found, added as the file grows, freed as it shrinks; writing.
;
; Job: map a file's block index to a block of the disk through its inode's pointers (docs/PFS.md, "Inodes";
; kernel/storage/pfs.inc's header has the arithmetic) and, for writing, add the blocks a write reaches and take away
; the ones a truncation drops. Code of the storage segment, used by pfs.inc (reading), by the VFS (pfs_write_chunk,
; pfs_write_end, pfs_truncate: kernel/fs/vfs_pfs.inc) and by pfs_ops.inc and pfs_dir.inc.
;   pfs_bmap         the block of an index; with pfs_bmap_alloc set, a hole on the way is filled with a new block
;   pfs_write_chunk  where the bytes of a write at a position go: their block (read, or new and zeroed), made dirty
;   pfs_write_end    a write ended at a position: the size grows to it, the times are now
;   pfs_truncate     a file's size set: the blocks past it freed, the rest of its last block zeroed
;   pfs_free_from    the blocks of a file from an index on, freed
; ORDER OF WRITES (docs/PFS.md, "Order of writes"). A new BLOCK OF POINTERS (an indirect or double indirect block) is
; zeroed and written to the disk at once, before the pointer to it can be (rule 3), so a crash never leaves a
; pointer to a block of old pointers. A new DATA block is only zeroed in the cache and written back with the rest
; (rule 8: after a crash a file may end in a block that still holds older bytes). A TRUNCATION writes each block of
; pointers it keeps but changes, and then the inode, at once, before any block it freed can be given to another file:
; so the disk never shows two files holding one block.

PFS_DATA            equ 0               ; what a new block is for (pfs_new_block): data,
PFS_TABLE           equ 1               ;   or pointers (zeroed and written at once)
PFS_LAST_INDEX_HIGH equ 1               ; the largest file's last block index, 65 798 = 1:0106h
PFS_LAST_INDEX_LOW  equ 0x0106
PFS_DOUBLE_FIRST    equ PFS_DIRECT + PFS_PTRS_PER_BLOCK     ; 263: the first index the double indirect block maps

        section .bss
pfs_bmap_alloc      resb 1              ; 1: pfs_bmap fills the holes it meets with new blocks
pfs_bmap_new        resb 1              ; pfs_bmap: 1 when the data block it gives was allocated by it (zero it)
        alignb 2
pfs_new_ptr         resd 1              ; pfs_table_entry: a new block's number, while the table is read again
pfs_free_start      resw 1              ; pfs_free_from: the first index in the double indirect block's range

        section .storage

; pfs_bmap: the block of the disk that holds a block of a file. With pfs_bmap_alloc set, a hole on the way (the data
; block's pointer, or a block of pointers before it) gets a new block, counted in the inode's blocks (the inode is
; made dirty); pfs_bmap_new then says whether the data block is new.
;   in:  SI = the volume, DI = the inode (in the inode cache), DX:AX = the block's index in the file
;   out: CF clear and DX:AX = the block (0: a hole); or CF set and AX = EIO, ENOSPC (no block left) or EFBIG (past
;        the largest file)
pfs_bmap:
        push bx
        push cx
        mov byte [pfs_bmap_new], 0
        test dx, dx
        jnz .not_direct
        cmp ax, PFS_DIRECT
        jae .not_direct
        mov bx, ax                      ; a direct pointer: in the inode
        shl bx, PFS_PTR_SHIFT
        add bx, pfs_inode_t.direct
        mov cl, PFS_DATA
        call pfs_inode_ptr
        jmp .done
.not_direct:
        sub ax, PFS_DIRECT
        sbb dx, 0
        jnz .double
        cmp ax, PFS_PTRS_PER_BLOCK
        jae .double
        push ax                         ; the entry in the indirect block
        mov bx, pfs_inode_t.indirect
        mov cl, PFS_TABLE
        call pfs_inode_ptr              ; DX:AX = the indirect block
        pop bx
        jc .done
        jmp .table
.double:
        sub ax, PFS_PTRS_PER_BLOCK
        sbb dx, 0
        jnz .big                        ; past the largest file
        push ax                         ; AH = the entry in the double indirect block, AL = in the indirect one
        mov bx, pfs_inode_t.double
        mov cl, PFS_TABLE
        call pfs_inode_ptr              ; DX:AX = the double indirect block
        pop bx
        jc .done
        push bx
        mov bl, bh
        xor bh, bh
        call pfs_table_entry            ; DX:AX = the indirect block (CL: a table)
        pop bx
        jc .done
        xor bh, bh
.table: mov cl, PFS_DATA
        call pfs_table_entry
        jmp .done
.big:   mov ax, EFBIG
        stc
.done:  pop cx
        pop bx
        ret

; pfs_inode_ptr: one of an inode's pointers (a direct one, the indirect or the double indirect); with pfs_bmap_alloc
; set, a new block when it is 0.
;   in:  SI = the volume, DI = the inode, BX = the pointer's offset in the inode, CL = PFS_DATA or PFS_TABLE
;   out: CF clear and DX:AX = the pointer (0 or inside the data area); or CF set and AX = EIO or ENOSPC
pfs_inode_ptr:
        mov ax, [di + bx]
        mov dx, [di + bx + 2]
        call pfs_check_ptr
        jc .done
        call pfs_want_new               ; is it a hole that is to be filled?
        jc .keep                        ; no: as it is
        call pfs_new_block              ; DX:AX = a new block
        jc .done
        mov [di + bx], ax
        mov [di + bx + 2], dx
.keep:  clc
.done:  ret

; pfs_want_new: is a pointer a hole that pfs_bmap is to fill (pfs_bmap_alloc set)?
;   in:  DX:AX = the pointer
;   out: CF clear when a new block is wanted; CF set when not (the pointer is kept as it is)
pfs_want_new:
        push bx
        mov bx, ax
        or bx, dx
        jnz .no
        cmp byte [pfs_bmap_alloc], 0
        je .no
        pop bx
        clc
        ret
.no:    pop bx
        stc
        ret

; pfs_new_block: a new block for a file: taken from the block bitmap and counted in the inode's blocks (the inode is
; made dirty). A block of pointers is zeroed and written at once (rule 3); a data block is left to its caller, who
; zeroes it with pfs_block_new (pfs_bmap_new is set).
;   in:  SI = the volume, DI = the inode, CL = PFS_DATA or PFS_TABLE
;   out: CF clear and DX:AX = the block; or CF set and AX = ENOSPC or EIO
pfs_new_block:
        push bx
        call pfs_balloc                 ; DX:AX
        jc .done
        add word [di + pfs_inode_t.blocks], 1
        adc word [di + pfs_inode_t.blocks + 2], 0
        call pfs_inode_dirty
        cmp cl, PFS_TABLE
        je .table
        mov byte [pfs_bmap_new], 1
        clc
        jmp .done
.table: push dx
        push ax
        call pfs_block_new              ; AX:BX: zeroed
        jc .failed
        call pfs_block_sync
        jc .failed
        pop ax
        pop dx
        jmp .done                       ; (CF clear)
.failed:
        pop bx                          ; (POP keeps CF)
        pop bx
.done:  pop bx
        ret

; pfs_table_entry: one pointer of a block of pointers (an indirect or double indirect block); with pfs_bmap_alloc set,
; a new block when it is 0, its number written into the table (which is made dirty).
;   in:  SI = the volume, DI = the inode, DX:AX = the block of pointers (0: a hole, whose pointers are all 0),
;        BX = the entry (0-255), CL = what a new block is for (PFS_DATA or PFS_TABLE)
;   out: CF clear and DX:AX = the pointer (0 or inside the data area); or CF set and AX = EIO or ENOSPC
pfs_table_entry:
        push bx
        push bp
        mov bp, bx
        shl bp, PFS_PTR_SHIFT           ; BP = the entry's offset in the table
        mov bx, ax
        or bx, dx
        jz .done                        ; a hole: its pointers are all 0 (DX:AX = 0, and OR cleared CF)
        call pfs_check_ptr
        jc .done
        push dx
        push ax                         ; the table's number
        call pfs_block_read             ; AX:BX = the table
        jc .drop
        push es
        mov es, ax                      ; (in the block cache)
        add bx, bp
        mov ax, [es:bx]
        mov dx, [es:bx + 2]
        pop es
        call pfs_check_ptr
        jc .drop
        call pfs_want_new
        jnc .new
        pop bx                          ; the pointer is kept as it is
        pop bx
        clc
        jmp .done
.new:   call pfs_new_block              ; DX:AX = the new block
        jc .drop
        mov [pfs_new_ptr], ax
        mov [pfs_new_ptr + 2], dx
        pop ax
        pop dx
        call pfs_block_read             ; AX:BX = the table again (the bitmap's blocks were read meanwhile)
        jc .done
        push es
        mov es, ax
        add bx, bp
        mov ax, [pfs_new_ptr]
        mov dx, [pfs_new_ptr + 2]
        mov [es:bx], ax
        mov [es:bx + 2], dx
        pop es
        call pfs_block_dirty
        clc
        jmp .done
.drop:  pop bx                          ; (POP keeps CF)
        pop bx
.done:  pop bp
        pop bx
        ret

; pfs_check_ptr: may a block pointer be followed? 0 (a hole) may; any other must lie in the data area.
;   in:  SI = the volume, DX:AX = the pointer
;   out: CF clear; or CF set and AX = EIO
pfs_check_ptr:
        push bx
        mov bx, ax
        or bx, dx
        jz .ok
        cmp dx, [si + pfs_volume_t.first_data + 2]
        jb .bad
        ja .from
        cmp ax, [si + pfs_volume_t.first_data]
        jb .bad
.from:  cmp dx, [si + pfs_volume_t.blocks + 2]
        ja .bad
        jb .ok
        cmp ax, [si + pfs_volume_t.blocks]
        jae .bad
.ok:    clc
        pop bx
        ret
.bad:   mov ax, EIO
        stc
        pop bx
        ret

; pfs_writable: is a volume mounted read-write?
;   in:  SI = the volume
;   out: CF clear; or CF set and AX = EROFS
pfs_writable:
        test byte [si + pfs_volume_t.flags], PFS_VOL_RW
        jnz .yes                        ; (TEST cleared CF)
        mov ax, EROFS
        stc
.yes:   ret

; pfs_index_of: the block index of a position in a file: the position shifted right by 10, in two words.
;   in:  DX:AX = the position
;   out: DX:AX = the index
pfs_index_of:
        push cx
        mov cx, dx
        shl cx, 16 - PFS_BLOCK_SHIFT
        shr ax, PFS_BLOCK_SHIFT
        or ax, cx
        shr dx, PFS_BLOCK_SHIFT
        pop cx
        ret

; pfs_write_chunk: where the bytes written at a position of a file go: in its block, found or allocated (a new one is
; zeroed in the cache), and made dirty for the caller to copy into before it asks for another block.
;   in:  BX = the node (an open pfs file), DX:AX = the position
;   out: CF clear, AX:DI = the place (AX a selector of the block cache) and CX = the bytes from there to the block's
;        end; or CF set and AX = EROFS, EFBIG, ENOSPC or EIO
pfs_write_chunk:
        push bx
        push dx
        push si
        push bp
        mov bp, ax
        and bp, PFS_BLOCK_SIZE - 1      ; BP = the offset in the block
        call pfs_node_inode             ; SI = the volume, DI = the inode (AX kept)
        jc .done
        call pfs_writable
        jc .done
        call pfs_index_of
        mov byte [pfs_bmap_alloc], 1
        call pfs_bmap                   ; DX:AX = the block, allocated if it was a hole
        mov byte [pfs_bmap_alloc], 0    ; (MOV keeps CF)
        jc .done
        cmp byte [pfs_bmap_new], 0
        jne .new
        call pfs_block_read             ; AX:BX
        jmp .got
.new:   call pfs_block_new
.got:   jc .done
        call pfs_block_dirty
        mov di, bx
        add di, bp
        mov cx, PFS_BLOCK_SIZE
        sub cx, bp
        clc
.done:  pop bp
        pop si
        pop dx
        pop bx
        ret

; pfs_write_end: a write into a file ended at a position: the size grows to it when it was smaller, and the contents
; and the inode changed now (mtime, ctime); the inode is made dirty.
;   in:  BX = the node, DX:AX = the position after the last byte written
;   out: CF clear and DX:AX = the file's size; or CF set and AX = EIO
pfs_write_end:
        push cx
        push si
        push di
        call pfs_node_inode             ; SI = the volume, DI = the inode
        jc .done
        cmp dx, [di + pfs_inode_t.size + 2]
        jb .stamp
        ja .grow
        cmp ax, [di + pfs_inode_t.size]
        jbe .stamp
.grow:  mov [di + pfs_inode_t.size], ax
        mov [di + pfs_inode_t.size + 2], dx
.stamp: mov cl, PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        mov ax, [di + pfs_inode_t.size]
        mov dx, [di + pfs_inode_t.size + 2]
        clc
.done:  pop di
        pop si
        pop cx
        ret

; pfs_truncate: set a file's size. A file made smaller loses its blocks past the new size (pfs_free_from) and the
; rest of its last block is zeroed, so that the bytes past the size read as zeros if it grows again; the inode is
; then written at once (this file's header). A file made larger keeps its blocks: the new part is a hole. mtime and
; ctime are now.
;   in:  BX = the node (a pfs file), DX:AX = the size
;   out: CF clear; or CF set and AX = EROFS or EIO
pfs_truncate:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ax                         ; (kept, unless an error comes back in it)
        call pfs_node_inode             ; SI = the volume, DI = the inode
        jc .error
        call pfs_writable
        jc .error
        mov cl, PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        cmp dx, [di + pfs_inode_t.size + 2]
        jb .shrink
        ja .grow
        cmp ax, [di + pfs_inode_t.size]
        jae .grow
.shrink:
        mov [di + pfs_inode_t.size], ax
        mov [di + pfs_inode_t.size + 2], dx
        mov bp, ax
        and bp, PFS_BLOCK_SIZE - 1      ; BP = the bytes kept in the last block (0: it ends on a block)
        jz .free
        call pfs_index_of
        call pfs_bmap                   ; DX:AX = the last block (pfs_bmap_alloc is 0: no new one)
        jc .error
        mov bx, ax
        or bx, dx
        jz .free                        ; a hole: zeros already
        call pfs_block_read             ; AX:BX
        jc .error
        push di
        push es
        mov es, ax
        mov di, bx
        add di, bp
        mov cx, PFS_BLOCK_SIZE
        sub cx, bp
        xor al, al
        rep stosb
        pop es
        pop di
        call pfs_block_dirty
.free:  mov ax, [di + pfs_inode_t.size] ; the first index past the size: (size + 1023) / 1024
        mov dx, [di + pfs_inode_t.size + 2]
        add ax, PFS_BLOCK_SIZE - 1
        adc dx, 0
        call pfs_index_of
        call pfs_free_from
        jc .error
        call pfs_inode_write
        jc .error
        jmp .ok
.grow:  mov [di + pfs_inode_t.size], ax
        mov [di + pfs_inode_t.size + 2], dx
.ok:    pop ax
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_free_from: free a file's blocks from an index on: its data blocks, and its blocks of pointers that are left with
; none; the inode's pointers and blocks count follow (it is made dirty, and written by the caller). A block of
; pointers that keeps some is written at once (this file's header).
;   in:  SI = the volume, DI = the inode, DX:AX = the first index to free
;   out: CF clear; or CF set and AX = EIO
pfs_free_from:
        push ax
        push bx
        push cx
        push dx
        cmp dx, PFS_LAST_INDEX_HIGH     ; past the largest file: nothing to free
        ja .ok
        jb .direct
        cmp ax, PFS_LAST_INDEX_LOW
        ja .ok
.direct:
        mov bx, ax                      ; the direct pointers from the index on
        test dx, dx
        jz .clamp
        mov bx, PFS_DIRECT
.clamp: cmp bx, PFS_DIRECT
        jbe .first
        mov bx, PFS_DIRECT
.first: shl bx, PFS_PTR_SHIFT
        add bx, pfs_inode_t.direct
.ptr:   cmp bx, pfs_inode_t.indirect
        jae .indirect
        call pfs_free_ptr
        jc .error
        add bx, 4
        jmp .ptr
.indirect:                              ; the indirect block's entries from index - 7 (all of them below 7)
        test dx, dx
        jnz .double
        cmp ax, PFS_DOUBLE_FIRST
        jae .double
        mov bx, ax
        sub bx, PFS_DIRECT
        jae .entries
        xor bx, bx
.entries:
        push ax
        push dx
        mov ax, [di + pfs_inode_t.indirect]
        mov dx, [di + pfs_inode_t.indirect + 2]
        mov cx, PFS_PTRS_PER_BLOCK
        call pfs_free_table             ; entries BX to 255
        jc .error_pop
        test bx, bx
        jnz .keep_indirect
        mov bx, pfs_inode_t.indirect    ; none left: the indirect block itself
        call pfs_free_ptr
        jmp .indirect_done
.keep_indirect:
        call pfs_table_sync
.indirect_done:
        pop dx
        pop ax
        jc .error
.double:                                ; the double indirect block's range from index - 263 (all below 263)
        sub ax, PFS_DOUBLE_FIRST
        sbb dx, 0
        jnc .start
        xor ax, ax
.start: mov [pfs_free_start], ax       ; (below 65 536: the largest file's last index is 65 798)
        mov bx, [di + pfs_inode_t.double]
        or bx, [di + pfs_inode_t.double + 2]
        jz .ok                          ; no double indirect block
        mov bl, ah                      ; BX = the first entry of the double indirect block to look at
        xor bh, bh
.sub:   cmp bx, PFS_PTRS_PER_BLOCK
        jae .subs_done
        push bx
        mov ax, [di + pfs_inode_t.double]
        mov dx, [di + pfs_inode_t.double + 2]
        call pfs_table_entry            ; DX:AX = the indirect block of entry BX (pfs_bmap_alloc is 0)
        jc .error_bx
        mov cx, ax
        or cx, dx
        jz .next_sub
        pop cx                          ; CX = the entry
        push cx
        xor bx, bx                      ; its first entry to free: the start's low byte, in the first one only
        cmp cl, [pfs_free_start + 1]
        jne .whole
        mov bl, [pfs_free_start]
.whole: mov cx, PFS_PTRS_PER_BLOCK
        call pfs_free_table
        jc .error_bx
        test bx, bx
        jz .drop_sub
        call pfs_table_sync             ; it keeps some: written now
        jc .error_bx
        jmp .next_sub
.drop_sub:
        pop bx                          ; none left: free it, and its entry in the double indirect block
        push bx
        mov cx, bx
        inc cx
        mov ax, [di + pfs_inode_t.double]
        mov dx, [di + pfs_inode_t.double + 2]
        call pfs_free_table             ; entry BX only
        jc .error_bx
.next_sub:
        pop bx
        inc bx
        jmp .sub
.subs_done:
        cmp word [pfs_free_start], 0
        jne .keep_double
        mov bx, pfs_inode_t.double      ; the whole range: the double indirect block itself
        call pfs_free_ptr
        jc .error
        jmp .ok
.keep_double:
        mov ax, [di + pfs_inode_t.double]
        mov dx, [di + pfs_inode_t.double + 2]
        mov bx, ax
        or bx, dx
        jz .ok
        call pfs_table_sync
        jc .error
.ok:    pop dx
        pop cx
        pop bx
        pop ax
        clc
        ret
.error_bx:
        pop bx
        jmp .error
.error_pop:
        pop dx
        pop dx
.error: pop dx
        pop cx
        pop bx
        add sp, 2                       ; AX holds the error
        stc
        ret

; pfs_free_ptr: free the block one of an inode's own pointers holds (if any), and clear the pointer.
;   in:  SI = the volume, DI = the inode, BX = the pointer's offset in the inode
;   out: CF clear; or CF set and AX = EIO
pfs_free_ptr:
        push ax
        push dx
        mov ax, [di + bx]
        mov dx, [di + bx + 2]
        push cx
        mov cx, ax
        or cx, dx
        pop cx
        jz .ok
        mov word [di + bx], 0
        mov word [di + bx + 2], 0
        call pfs_free_counted
        jc .error
.ok:    pop dx
        pop ax
        clc
        ret
.error: pop dx
        add sp, 2
        stc
        ret

; pfs_free_counted: give a file's block back to the block bitmap and take it off the inode's count.
;   in:  SI = the volume, DI = the inode, DX:AX = the block
;   out: CF clear; or CF set and AX = EIO
pfs_free_counted:
        call pfs_bfree
        jc .done
        sub word [di + pfs_inode_t.blocks], 1
        sbb word [di + pfs_inode_t.blocks + 2], 0
        jnc .count
        mov word [di + pfs_inode_t.blocks], 0   ; (a count that was wrong: fsck's to correct)
        mov word [di + pfs_inode_t.blocks + 2], 0
.count: call pfs_inode_dirty
        clc
.done:  ret

; pfs_free_table: free the blocks some entries of a block of pointers point to, and clear those entries (the table
; is made dirty; its caller writes it, or frees it).
;   in:  SI = the volume, DI = the inode, DX:AX = the table (0: none: nothing to do), BX = the first entry, CX = the
;        entry after the last
;   out: CF clear; or CF set and AX = EIO
pfs_free_table:
        push bx
        push bp
        push ax
        mov bp, ax
        or bp, dx
        jz .ok
        call pfs_check_ptr
        jc .error
        mov bp, bx
.entry: cmp bp, cx
        jae .ok
        pop ax
        push ax
        push bx
        push dx
        call pfs_block_read             ; AX:BX = the table (read again after each block freed)
        jc .error_read
        push es
        push bp
        shl bp, PFS_PTR_SHIFT
        add bx, bp                      ; (BX: the entry; the table's start is read again next time)
        mov es, ax
        mov ax, [es:bx]
        mov dx, [es:bx + 2]
        mov word [es:bx], 0
        mov word [es:bx + 2], 0
        pop bp
        pop es
        push bx
        mov bx, ax
        or bx, dx
        pop bx
        jz .clear
        call pfs_block_dirty
        call pfs_free_counted           ; (the bitmap's block is read: the table is let go)
        jc .error_read
.clear: pop dx
        pop bx
        inc bp
        jmp .entry
.ok:    pop ax
        clc
        jmp .done
.error_read:
        pop dx
        pop bx
.error: add sp, 2
        stc
.done:  pop bp
        pop bx
        ret

; pfs_table_sync: write a block of pointers to the disk now (one that keeps some of its pointers after a truncation).
;   in:  SI = the volume, DX:AX = the block
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_table_sync:
        push ax
        push bx
        mov bx, ax
        or bx, dx
        jz .none                        ; no table (CF clear)
        call pfs_block_read
        jc .error
        call pfs_block_sync
        jc .error
.none:  pop bx
        pop ax
        clc
        ret
.error: pop bx
        add sp, 2
        stc
        ret
