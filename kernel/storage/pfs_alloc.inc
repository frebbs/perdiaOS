; kernel/storage/pfs_alloc.inc: pfs's bitmaps: blocks and inodes taken and given back.
;
; Job: allocation for the writing pfs (docs/PFS.md, "Bitmaps"). Bit n of a bitmap (byte n / 8, bit n % 8, the lowest
; first) is 1 when block n, or inode n + 1, is in use; the blocks before the data area are always marked, and the bits
; past the last block or inode are set, so a search never finds them. The volume describes both bitmaps alike
; (pfs_bitmap_t, kernel/storage/pfs.inc: first block, blocks, bits, where the next search starts, free count), so one
; routine searches either:
;   pfs_bit_take   a clear bit, set: NEXT-FIT, from just after the last one taken and round to the start, so a file
;                  written in one go lies in consecutive blocks and the heads move less; the bitmap is read a block at
;                  a time through the block cache, and a byte that is not FFh found with REPE SCASB (eight bits a
;                  compare)
;   pfs_bit_clear  a bit cleared
;   pfs_balloc, pfs_bfree   a block of the data area; pfs_ialloc, pfs_ifree   an inode (zeroed when taken)
; The bitmaps' blocks and the free counts (kept in the volume, written into the superblock at a sync) are written
; back lazily (docs/PFS.md's rule 7): after a crash they may be wrong either way, which is safe because the volume is
; not clean then and is mounted read-only until fsck has rebuilt them from the inodes.

PFS_BITMAP_SHIFT    equ 13              ; a bitmap block holds 8192 bits: bit n is in block n >> 13
PFS_BYTE_SHIFT      equ 3

        section .bss
        alignb 2
pfs_bm_block        resw 1              ; pfs_bit_take: the bitmap block being searched (from 0),
pfs_bm_offset       resw 1              ;   the byte it starts at,
pfs_bm_tries        resw 1              ;   the blocks still to look at

        section .storage

; pfs_bit_take: find a clear bit in a bitmap, from its next-fit start on (round to its first), and set it.
;   in:  SI = the volume, BX = the bitmap (a pfs_bitmap_t in the volume)
;   out: CF clear and DX:AX = the bit's number; or CF set and AX = ENOSPC (none clear) or EIO
pfs_bit_take:
        push cx
        push di
        push bp
        push es
        mov ax, [bx + pfs_bitmap_t.free]
        or ax, [bx + pfs_bitmap_t.free + 2]
        jz .full
        mov ax, [bx + pfs_bitmap_t.next]
        mov dx, [bx + pfs_bitmap_t.next + 2]
        cmp dx, [bx + pfs_bitmap_t.bits + 2]
        jb .start
        ja .wrap
        cmp ax, [bx + pfs_bitmap_t.bits]
        jb .start
.wrap:  xor ax, ax
        xor dx, dx
.start: mov cx, ax                      ; the byte in its block: (n >> 3) % 1024
        shr cx, PFS_BYTE_SHIFT
        and cx, PFS_BLOCK_SIZE - 1
        mov [pfs_bm_offset], cx
        shr ax, PFS_BITMAP_SHIFT        ; the block: n >> 13
        shl dx, 16 - PFS_BITMAP_SHIFT
        or ax, dx
        mov [pfs_bm_block], ax
        mov ax, [bx + pfs_bitmap_t.blocks]
        inc ax                          ; every block, and the first one's start again
        mov [pfs_bm_tries], ax
.block: mov ax, [pfs_bm_block]
        xor dx, dx
        add ax, [bx + pfs_bitmap_t.first]
        adc dx, [bx + pfs_bitmap_t.first + 2]
        push bx
        call pfs_block_read             ; AX:BX = the bitmap's block
        mov bp, bx                      ; BP = its start
        pop bx
        jc .done
        mov es, ax
        mov di, bp
        add di, [pfs_bm_offset]
        mov cx, PFS_BLOCK_SIZE
        sub cx, [pfs_bm_offset]
        mov al, 0xFF
        repe scasb                      ; the first byte that is not FFh
        jne .found
        mov word [pfs_bm_offset], 0     ; none: the next block, from its start
        inc word [pfs_bm_block]
        mov ax, [pfs_bm_block]
        cmp ax, [bx + pfs_bitmap_t.blocks]
        jb .more
        mov word [pfs_bm_block], 0
.more:  dec word [pfs_bm_tries]
        jnz .block
.full:  mov ax, ENOSPC
        stc
        jmp .done
.found: dec di                          ; ES:DI = the byte with a clear bit
        mov al, [es:di]
        mov ah, 1                       ; AH = the clear bit's mask, CL = its number
        xor cl, cl
.bit:   test al, ah
        jz .bit_found
        shl ah, 1
        inc cl
        jmp .bit
.bit_found:
        or [es:di], ah                  ; taken
        mov ax, di                      ; the bit's number: block * 8192 + byte * 8 + bit
        sub ax, bp
        shl ax, PFS_BYTE_SHIFT
        or al, cl
        mov dx, [pfs_bm_block]
        mov cx, dx
        shl cx, PFS_BITMAP_SHIFT
        shr dx, 16 - PFS_BITMAP_SHIFT
        add ax, cx
        adc dx, 0
        cmp dx, [bx + pfs_bitmap_t.bits + 2]    ; a clear bit past the end: a broken bitmap
        jb .inside
        ja .broken
        cmp ax, [bx + pfs_bitmap_t.bits]
        jae .broken
.inside:
        call pfs_block_dirty
        sub word [bx + pfs_bitmap_t.free], 1
        sbb word [bx + pfs_bitmap_t.free + 2], 0
        mov [bx + pfs_bitmap_t.next], ax
        mov [bx + pfs_bitmap_t.next + 2], dx
        add word [bx + pfs_bitmap_t.next], 1
        adc word [bx + pfs_bitmap_t.next + 2], 0
        clc
        jmp .done
.broken:
        mov ax, EIO
        stc
.done:  pop es
        pop bp
        pop di
        pop cx
        ret

; pfs_bit_clear: clear a bit of a bitmap (a block or an inode given back); one clear already is left so, uncounted.
;   in:  SI = the volume, BX = the bitmap, DX:AX = the bit's number
;   out: CF clear; or CF set and AX = EIO
pfs_bit_clear:
        push cx
        push dx
        push di
        push es
        push ax                         ; (kept, unless an error comes back in it)
        mov cl, al                      ; the bit's mask
        and cl, 7
        mov ch, 1
        shl ch, cl
        mov di, ax                      ; the byte in its block
        shr di, PFS_BYTE_SHIFT
        and di, PFS_BLOCK_SIZE - 1
        shr ax, PFS_BITMAP_SHIFT        ; the block
        shl dx, 16 - PFS_BITMAP_SHIFT
        or ax, dx
        xor dx, dx
        add ax, [bx + pfs_bitmap_t.first]
        adc dx, [bx + pfs_bitmap_t.first + 2]
        push bx
        call pfs_block_read             ; AX:BX
        mov dx, bx
        pop bx
        jc .error
        add di, dx
        mov es, ax
        test [es:di], ch
        jz .was_clear
        not ch
        and [es:di], ch
        call pfs_block_dirty
        add word [bx + pfs_bitmap_t.free], 1
        adc word [bx + pfs_bitmap_t.free + 2], 0
.was_clear:
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop es
        pop di
        pop dx
        pop cx
        ret

; pfs_balloc: a free block of the data area, taken.
;   in:  SI = the volume
;   out: CF clear and DX:AX = the block; or CF set and AX = ENOSPC or EIO
pfs_balloc:
        push bx
        lea bx, [si + pfs_volume_t.bmap_blocks]
        call pfs_bit_take
        jc .done
        push bx
        mov bx, ax
        or bx, dx
        pop bx
        jz .broken                      ; block 0 marked free: a broken bitmap
        call pfs_check_ptr              ; (one before the data area: the same)
.done:  pop bx
        ret
.broken:
        mov ax, EIO
        stc
        pop bx
        ret

; pfs_bfree: give a block of the data area back (one outside it is not touched: a broken pointer).
;   in:  SI = the volume, DX:AX = the block
;   out: CF clear; or CF set and AX = EIO
pfs_bfree:
        push bx
        call pfs_check_ptr
        jc .done
        lea bx, [si + pfs_volume_t.bmap_blocks]
        call pfs_bit_clear
.done:  pop bx
        ret

; pfs_ialloc: a free inode, taken and zeroed in the inode cache (its caller fills it in and writes it).
;   in:  SI = the volume
;   out: CF clear, AX = its number and BX = it (in the inode cache, made dirty); or CF set and AX = ENOSPC or EIO
pfs_ialloc:
        push cx
        push dx
        push di
        lea bx, [si + pfs_volume_t.bmap_inodes]
        call pfs_bit_take               ; DX:AX = the bit: inode bit + 1
        jc .done
        inc ax
        call pfs_inode_get              ; BX = the inode
        jc .done
        mov di, bx
        push ax
        mov cx, PFS_INODE_SIZE / 2
        xor ax, ax
        rep stosw
        pop ax
        mov di, bx
        call pfs_inode_dirty
        clc
.done:  pop di
        pop dx
        pop cx
        ret

; pfs_ifree: give an inode back to the inode bitmap.
;   in:  SI = the volume, AX = the inode's number
;   out: CF clear; or CF set and AX = EIO
pfs_ifree:
        push bx
        push dx
        push ax
        dec ax
        xor dx, dx
        lea bx, [si + pfs_volume_t.bmap_inodes]
        call pfs_bit_clear
        jc .error
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop dx
        pop bx
        ret
