; kernel/storage/pfs_dir.inc: pfs directories: names found, added and removed.
;
; Job: the directory work of the writing pfs (docs/PFS.md, "Directories"). A directory is a file of variable-length
; ENTRIES in blocks of 1 KB: an inode number (0: an empty entry), the record's length (to the next entry; even), the
; name's length, a type byte and the name; an entry never crosses a block, and the last one's record runs to the
; block's end. The routines here work on the name in pfs_name and pfs_name_len (pfs_name_set), so that the name, in
; the kernel's data, is compared with an entry in the block cache by REPE CMPSB (DS:SI with ES:DI):
;   pfs_dir_find    a name's entry: its inode, where it is (pfs_entry_pos) and the entry before it in its block
;                   (pfs_entry_prev), for pfs_dir_remove
;   pfs_dir_add     a new entry: the first entry with room after its own name (or an empty one) is split; else a new
;                   block is added at the directory's end
;   pfs_dir_remove  an entry taken away: its record joins the one before it; the first of a block becomes empty
;                   (inode 0) instead. Nothing is ever moved, so a position stays good while a directory is read
;   pfs_dir_set     an entry made to name another inode (a rename onto an existing name)
;   pfs_dir_empty   has a directory any name but "." and ".."?
;   pfs_dotdot      a directory's ".." entry (the second of its first block)
; ORDER OF WRITES. A new block of a directory is written at once, before the inode that counts it can be (an entry in
; a block of old bytes would name anything); pfs_dir_remove writes its block at once (rule 5: the entry goes first).
; pfs_dir_add and pfs_dir_set leave the block dirty, as the block last read: their callers write it now with
; pfs_block_sync when the order asks for it (rename: the new name before the old one goes).

PFS_NO_ENTRY        equ 0xFFFF          ; pfs_entry_prev: the entry found is its block's first
PFS_DOT_RECORD      equ 12              ; the record of "." in a new directory: 6 + 1, rounded up to 4

        section .bss
        alignb 2
pfs_name            resw 1              ; the name the directory routines look for or add (in the kernel's data)
pfs_name_len        resw 1
pfs_entry_pos       resw 1              ; pfs_dir_find: the entry found, as a position in the directory,
pfs_entry_prev      resw 1              ;   and the one before it in its block (PFS_NO_ENTRY: none)
pfs_add_ino         resw 1              ; pfs_dir_add: the new entry's inode and type
pfs_add_type        resb 1

        section .storage

; pfs_name_set: the name the next directory routine works on.
;   in:  DX = the name (zero-terminated, in the kernel's data)
;   out: nothing (pfs_name, pfs_name_len)
pfs_name_set:
        push cx
        push si
        mov [pfs_name], dx
        mov si, dx
        KCALL str_len                   ; CX = its length
        mov [pfs_name_len], cx
        pop si
        pop cx
        ret

; pfs_name_dots: is the name "." or ".."? (Neither can be made, removed or renamed.)
;   in:  nothing (pfs_name)
;   out: CF set when it is; CF clear when not
pfs_name_dots:
        push bx
        push cx
        mov bx, [pfs_name]
        mov cx, [pfs_name_len]
        cmp cx, 2
        ja .no
        jcxz .no
        cmp byte [bx], '.'
        jne .no
        cmp cx, 1
        je .yes
        cmp byte [bx + 1], '.'
        jne .no
.yes:   stc
        jmp .done
.no:    clc
.done:  pop cx
        pop bx
        ret

; pfs_dir_find: find the name in a directory: its inode, and where its entry is (pfs_entry_pos, pfs_entry_prev).
;   in:  BX = the directory's node
;   out: CF clear and AX = the inode; or CF set and AX = ENOENT (or EIO)
pfs_dir_find:
        push cx
        push dx
        push si
        push di
        push es
        mov word [pfs_entry_prev], PFS_NO_ENTRY
        xor ax, ax
.next:  mov dx, ax                      ; DX = this entry's position
        test ax, PFS_BLOCK_SIZE - 1
        jnz .entry
        mov word [pfs_entry_prev], PFS_NO_ENTRY     ; a new block: no entry before it
.entry: call pfs_dir_entry              ; AX:DI = the entry, CX = the next one's position
        jc .end
        mov es, ax
        cmp word [es:di + pfs_dirent_t.inode], 0
        je .skip
        mov al, [es:di + pfs_dirent_t.namelen]
        xor ah, ah
        cmp ax, [pfs_name_len]
        jne .skip
        push cx
        push di
        mov si, [pfs_name]
        add di, pfs_dirent_t.name
        mov cx, ax
        repe cmpsb                      ; DS:SI (the name, the kernel's) with ES:DI (the entry, in the cache)
        pop di
        pop cx
        jne .skip
        mov [pfs_entry_pos], dx
        mov ax, [es:di + pfs_dirent_t.inode]
        clc
        jmp .done
.skip:  mov [pfs_entry_prev], dx
        mov ax, cx
        jmp .next
.end:   test ax, ax
        jnz .error                      ; EIO
        mov ax, ENOENT
.error: stc
.done:  pop es
        pop di
        pop si
        pop dx
        pop cx
        ret

; pfs_dir_add: add an entry for the name to a directory (this file's header). The block is left dirty (a new block
; is written at once, and the directory's inode grows by it).
;   in:  SI = the volume, BX = the directory's node, AX = the inode it names, CL = its type (pfs_mode_type)
;   out: CF clear; or CF set and AX = ENOSPC, EFBIG or EIO
pfs_dir_add:
        push bx
        push cx
        push dx
        push di
        push bp
        push es
        push ax                         ; (kept, unless an error comes back in it)
        mov [pfs_add_ino], ax
        mov [pfs_add_type], cl
        mov dx, [pfs_name_len]          ; DX = the record the new entry needs: 6 + the name, even
        add dx, pfs_dirent_t_size + 1
        and dx, ~1
        xor ax, ax
.next:  call pfs_dir_entry              ; AX:DI = an entry, CX = the next one's position
        jc .end
        mov es, ax
        mov bp, [es:di + pfs_dirent_t.reclen]   ; BP = its record
        xor ax, ax                      ; AX = what it uses of it (0: it is empty)
        cmp word [es:di + pfs_dirent_t.inode], 0
        je .room
        mov al, [es:di + pfs_dirent_t.namelen]
        add ax, pfs_dirent_t_size + 1
        and ax, ~1
.room:  push bp
        sub bp, ax                      ; the room after it
        cmp bp, dx
        pop bp
        jae .place
        mov ax, cx
        jmp .next
.place: test ax, ax                     ; split it (an empty one is taken whole)
        jz .put
        mov [es:di + pfs_dirent_t.reclen], ax
        add di, ax
        sub bp, ax
.put:   call pfs_put_entry
        call pfs_block_dirty
        jmp .ok
.end:   test ax, ax
        jnz .error                      ; EIO
        call pfs_node_inode             ; DI = the directory's inode: a block at its end
        jc .error
        mov ax, [di + pfs_inode_t.size]
        mov dx, [di + pfs_inode_t.size + 2]
        call pfs_index_of
        mov byte [pfs_bmap_alloc], 1
        call pfs_bmap                   ; DX:AX = the new block
        mov byte [pfs_bmap_alloc], 0
        jc .error
        push di
        call pfs_block_new              ; AX:BX
        jc .error_di
        mov es, ax
        mov di, bx
        mov bp, PFS_BLOCK_SIZE          ; the one entry, its record the whole block
        call pfs_put_entry
        call pfs_block_sync             ; on the disk before the inode counts it
        jc .error_di
        pop di
        add word [di + pfs_inode_t.size], PFS_BLOCK_SIZE
        adc word [di + pfs_inode_t.size + 2], 0
        call pfs_inode_dirty
.ok:    pop ax
        clc
        jmp .done
.error_di:
        pop di
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop es
        pop bp
        pop di
        pop dx
        pop cx
        pop bx
        ret

; pfs_put_entry: write the new entry (pfs_add_ino, pfs_add_type, the name) at a place in a directory block.
;   in:  ES:DI = the place, BP = its record's length
;   out: nothing
pfs_put_entry:
        push ax
        push cx
        push si
        push di
        mov ax, [pfs_add_ino]
        stosw
        mov ax, bp
        stosw
        mov al, [pfs_name_len]
        stosb
        mov al, [pfs_add_type]
        stosb
        mov si, [pfs_name]
        mov cx, [pfs_name_len]
        rep movsb
        pop di
        pop si
        pop cx
        pop ax
        ret

; pfs_dir_remove: take the name's entry out of a directory (this file's header), and write its block at once.
;   in:  SI = the volume, BX = the directory's node
;   out: CF clear and AX = the inode it named; or CF set and AX = ENOENT, EIO or EROFS
pfs_dir_remove:
        push cx
        push dx
        push di
        push es
        call pfs_dir_find               ; AX = the inode
        jc .done
        push ax
        mov ax, [pfs_entry_pos]
        call pfs_dir_entry              ; AX:DI = it
        jc .error
        mov es, ax
        mov dx, [es:di + pfs_dirent_t.reclen]
        mov ax, [pfs_entry_prev]
        cmp ax, PFS_NO_ENTRY
        jne .join
        mov word [es:di + pfs_dirent_t.inode], 0    ; a block's first: empty
        jmp .write
.join:  call pfs_dir_entry              ; AX:DI = the one before it, whose record takes it in
        jc .error
        mov es, ax
        add [es:di + pfs_dirent_t.reclen], dx
.write: call pfs_block_sync
        jc .error
        pop ax
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop es
        pop di
        pop dx
        pop cx
        ret

; pfs_dir_set: make the name's entry name another inode (left dirty: its caller writes it).
;   in:  SI = the volume, BX = the directory's node, AX = the inode, CL = its type
;   out: CF clear; or CF set and AX = ENOENT or EIO
pfs_dir_set:
        push dx
        push di
        push es
        push ax
        call pfs_dir_find
        jc .error
        mov ax, [pfs_entry_pos]
        call pfs_dir_entry              ; AX:DI = the entry
        jc .error
        mov es, ax
        pop ax
        mov [es:di + pfs_dirent_t.inode], ax
        mov [es:di + pfs_dirent_t.type], cl
        call pfs_block_dirty
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop es
        pop di
        pop dx
        ret

; pfs_dir_empty: does a directory hold no name but "." and ".."?
;   in:  BX = the directory's node
;   out: CF clear when it is empty; or CF set and AX = ENOTEMPTY (or EIO)
pfs_dir_empty:
        push cx
        push di
        push es
        xor ax, ax
.next:  call pfs_dir_entry              ; AX:DI, CX = the next position
        jc .end
        mov es, ax
        mov ax, cx
        cmp word [es:di + pfs_dirent_t.inode], 0
        je .next
        cmp byte [es:di + pfs_dirent_t.name], '.'
        jne .full
        cmp byte [es:di + pfs_dirent_t.namelen], 1
        je .next
        cmp byte [es:di + pfs_dirent_t.namelen], 2
        jne .full
        cmp byte [es:di + pfs_dirent_t.name + 1], '.'
        je .next
.full:  mov ax, ENOTEMPTY
        stc
        jmp .done
.end:   test ax, ax
        jnz .error
        clc
        jmp .done
.error: stc
.done:  pop es
        pop di
        pop cx
        ret

; pfs_dotdot: a directory's ".." entry: the second entry of its first block, which must be "..".
;   in:  BX = the directory's node
;   out: CF clear and AX:DI = the entry (in the block cache; its block the last read); or CF set and AX = EIO
pfs_dotdot:
        push cx
        push es
        xor ax, ax
        call pfs_dir_entry              ; ".": CX = the next position
        jc .done
        mov ax, cx
        call pfs_dir_entry              ; AX:DI
        jc .done
        mov es, ax
        cmp byte [es:di + pfs_dirent_t.namelen], 2
        jne .bad
        cmp word [es:di + pfs_dirent_t.name], '..'
        je .done                        ; (CF clear: equal)
.bad:   mov ax, EIO
        stc
.done:  pop es
        pop cx
        ret
