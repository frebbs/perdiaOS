; kernel/storage/bcache_list.inc: the block cache's lists: the hash chains, the use order, and writing back.
;
; Job: the bookkeeping of kernel/storage/bcache.inc, which has the cache's design. Every routine here works on the
; headers segment, reached through ES = SEL_BCACHE (its caller loads it), and names a buffer by its header's offset
; there (BCACHE_NONE, 0, for none):
;   the HASH CHAINS: BCACHE_HASH heads at the segment's start, each the first header of a singly linked chain
;     (bcache_t.hnext) of the valid buffers whose drive and LBA hash there (bcache_hash, bcache_find,
;     bcache_rehash, bcache_unhash)
;   the USE LIST: every header, doubly linked (bcache_t.older, .newer), from bcache_oldest to bcache_newest
;     (bcache_touch, bcache_unlink, bcache_link_newest, bcache_link_oldest); bcache_take_clean takes the oldest buffer
;     that is neither dirty nor busy, bcache_take writes the oldest dirty one back first when there is none
; Writing back is kernel/storage/bcache_write.inc's.

        section .storage

; bcache_hash: the hash chain of a block: the low bits of (LBA / 2) xor its high word xor the drive.
;   in:  CL = the drive, DX:AX = the LBA
;   out: BX = the chain's head (its offset in SEL_BCACHE)
bcache_hash:
        mov bx, ax
        shr bx, 1                       ; blocks start at even sectors: the low bit says nothing
        xor bx, dx
        xor bl, cl
        and bx, BCACHE_HASH_MASK
        shl bx, 1
        ret

; bcache_find: the buffer holding a block, if one does.
;   in:  CL = the drive, DX:AX = the block's first sector; ES = SEL_BCACHE
;   out: CF clear and BX = its header; or CF set when it is not in the cache
bcache_find:
        call bcache_hash
        mov bx, [es:bx]
.next:  test bx, bx
        jz .none
        cmp [es:bx + bcache_t.lba], ax
        jne .other
        cmp [es:bx + bcache_t.lba + 2], dx
        jne .other
        cmp [es:bx + bcache_t.drive], cl
        je .found                       ; (CF clear: equal)
.other: mov bx, [es:bx + bcache_t.hnext]
        jmp .next
.none:  stc
.found: ret

; bcache_rehash: put a buffer on the hash chain of the block it now holds (at the chain's head).
;   in:  BX = the header (its drive and LBA set); ES = SEL_BCACHE
;   out: nothing
bcache_rehash:
        push ax
        push si
        call bcache_chain               ; SI = its chain's head
        mov ax, [es:si]
        mov [es:bx + bcache_t.hnext], ax
        mov [es:si], bx
        pop si
        pop ax
        ret

; bcache_unhash: take a buffer off its hash chain (it is on it: it is valid).
;   in:  BX = the header; ES = SEL_BCACHE
;   out: nothing
bcache_unhash:
        push ax
        push si
        call bcache_chain               ; SI = the head, then each header before it in turn
        mov ax, [es:bx + bcache_t.hnext]
        cmp [es:si], bx
        je .unlink                      ; the first: the head points past it
        mov si, [es:si]
.walk:  test si, si
        jz .done                        ; not on the chain (never: kept safe all the same)
        cmp [es:si + bcache_t.hnext], bx
        je .found
        mov si, [es:si + bcache_t.hnext]
        jmp .walk
.found: add si, bcache_t.hnext
.unlink:
        mov [es:si], ax
.done:  pop si
        pop ax
        ret

; bcache_chain: the head of the hash chain of the block a buffer holds.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: SI = the chain's head
bcache_chain:
        push ax
        push bx
        push cx
        push dx
        mov ax, [es:bx + bcache_t.lba]
        mov dx, [es:bx + bcache_t.lba + 2]
        mov cl, [es:bx + bcache_t.drive]
        call bcache_hash
        mov si, bx
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; bcache_touch: a buffer has been used: it moves to the newest end of the use list.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: nothing
bcache_touch:
        cmp bx, [bcache_newest]
        je .done
        call bcache_unlink
        call bcache_link_newest
.done:  ret

; bcache_unlink: take a buffer off the use list.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: nothing
bcache_unlink:
        push si
        push di
        mov si, [es:bx + bcache_t.older]
        mov di, [es:bx + bcache_t.newer]
        test si, si
        jz .first
        mov [es:si + bcache_t.newer], di
        jmp .after
.first: mov [bcache_oldest], di
.after: test di, di
        jz .last
        mov [es:di + bcache_t.older], si
        jmp .done
.last:  mov [bcache_newest], si
.done:  pop di
        pop si
        ret

; bcache_link_newest: put a buffer (off the list) at the use list's newest end.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: nothing
bcache_link_newest:
        push si
        mov si, [bcache_newest]
        mov [es:bx + bcache_t.older], si
        mov word [es:bx + bcache_t.newer], BCACHE_NONE
        test si, si
        jz .empty
        mov [es:si + bcache_t.newer], bx
        jmp .done
.empty: mov [bcache_oldest], bx
.done:  mov [bcache_newest], bx
        pop si
        ret

; bcache_link_oldest: put a buffer (off the list) at the use list's oldest end, to be taken first.
;   in:  BX = the header; ES = SEL_BCACHE
;   out: nothing
bcache_link_oldest:
        push si
        mov si, [bcache_oldest]
        mov [es:bx + bcache_t.newer], si
        mov word [es:bx + bcache_t.older], BCACHE_NONE
        test si, si
        jz .empty
        mov [es:si + bcache_t.older], bx
        jmp .done
.empty: mov [bcache_newest], bx
.done:  mov [bcache_oldest], bx
        pop si
        ret

; bcache_take_clean: an empty buffer for a block, if one can be had without writing: the least recently used one
; that is neither dirty nor busy, taken off its hash chain.
;   in:  ES = SEL_BCACHE
;   out: CF clear and BX = its header (flags 0, still on the use list); or CF set when none is clean
bcache_take_clean:
        mov bx, [bcache_oldest]
.look:  test bx, bx
        jz .none
        test byte [es:bx + bcache_t.flags], BCACHE_DIRTY | BCACHE_BUSY
        jz .take
        mov bx, [es:bx + bcache_t.newer]
        jmp .look
.none:  stc
        ret
.take:  test byte [es:bx + bcache_t.flags], BCACHE_VALID
        jz .empty
        call bcache_unhash
.empty: mov byte [es:bx + bcache_t.flags], 0
        clc
        ret

; bcache_take: an empty buffer for a block: a clean one (bcache_take_clean), or, when every buffer is dirty, the
; oldest, written back first (with the dirty blocks beside it on the disk: bcache_write_back).
;   in:  ES = SEL_BCACHE
;   out: CF clear and BX = its header (flags 0, still on the use list); or CF set and AX = the write's error
bcache_take:
        call bcache_take_clean
        jnc .done
        mov bx, [bcache_oldest]
        call bcache_write_back
        jc .done
        call bcache_take_clean          ; (it is clean now)
.done:  ret
