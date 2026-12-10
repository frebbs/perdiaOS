; kernel/storage/pfs_ops.inc: the writing calls of pfs: make, remove, link, rename, attributes; sync and mounts.
;
; Job: what the VFS asks of a pfs volume mounted read-write (kernel/fs/vfs_pfs.inc calls each through the storage
; segment's entry table), done in the ORDER OF WRITES of docs/PFS.md ("Order of writes: surviving a crash"), with the
; writes that order puts first written at once and the rest left dirty in the caches:
;   pfs_make     a new file, directory or symbolic link: its inode (and a directory's first block, "." and "..", or a
;                long link's block) written before the entry naming it (rules 1 and 2)
;   pfs_remove   unlink and rmdir: the entry first, at once; then the link count drops; at 0, and no open file
;                holding it, the inode is freed (rule 5)
;   pfs_link     a hard link: the link count up, written at once, before the new entry (rule 4)
;   pfs_set_mode, pfs_set_times     chmod and utime
;   pfs_release  the last close of a file unlinked while open: it is freed now
; Renaming is kernel/storage/pfs_rename.inc's; syncing, unmounting and the mount rules kernel/storage/pfs_volume.inc's.
; A FREED INODE is zeroed and written at once, after its blocks are given back in the bitmap (in memory) and before
; any of them can be allocated again: a crash never leaves two inodes holding one block.
; Every routine checks that the volume is mounted read-write (EROFS) and that a directory is one (ENOTDIR). Names
; are given as offsets in the kernel's data; "." and ".." cannot be made, removed or renamed (EEXIST, EINVAL).
; INODE POINTERS: a pointer into the inode cache (pfs_inode_get's BX, pfs_node_inode's DI) is good until
; PFS_INODE_CACHE - 1 other inodes have been asked for (kernel/storage/pfs_cache.inc); each routine asks again for an
; inode before it changes it, after asking for others.

PFS_STAMP_A         equ 1               ; pfs_stamp: atime,
PFS_STAMP_M         equ 2               ;   mtime,
PFS_STAMP_C         equ 4               ;   ctime
PFS_LINKS_MAX       equ 0xFFFF          ; an inode's link count is 16 bits
PFS_TYPE_DIR        equ 2               ; a directory's entry type
PFS_MOUNTED_RW      equ 0               ; pfs_mount: how a volume was mounted
PFS_MOUNTED_RO      equ 1               ;   read-only, as asked
PFS_MOUNTED_UNCLEAN equ 2               ;   read-only: not cleanly unmounted, or errors left (fsck must run)
PFS_MOUNTED_LOCKED  equ 3               ;   read-only: the disk refused a write (write-protected)
PFS_SYNC_ALL        equ 0xFF            ; pfs_sync: every volume
PFS_SYNC_CLEAN      equ 1               ;   AH: and mark them clean (reboot, halt)

        section .bss
        alignb 2
pfs_mount_flags     resw 1              ; pfs_mount: mount's flags, for pfs_mount_mode
pfs_op_dir          resw 1              ; the directory node a call works in (pfs_make, pfs_remove, pfs_link)
pfs_op_ino          resw 1              ; the inode it makes, removes or links
pfs_op_mode         resw 1              ; pfs_make: the new inode's mode,
pfs_op_target       resw 1              ;   a symbolic link's target,
pfs_op_len          resw 1              ;   its length
pfs_op_node         resw 1              ; pfs_make: the node to fill; pfs_link: the node linked to
pfs_op_kind         resb 1              ; pfs_remove: 1 for rmdir; pfs_rename: 1 when a directory moves
pfs_op_type         resb 1              ; the entry type of the inode
pfs_ren_old_dir     resw 1              ; pfs_rename: the directories and names
pfs_ren_old_name    resw 1
pfs_ren_new_dir     resw 1
pfs_ren_new_name    resw 1
pfs_ren_ino2        resw 1              ;   the inode the new name named (0: none)
; (pfs_tmp_node, a node made for an inode no caller gave (pfs_tmp_of), is in kernel/fs/vfs_pfs.inc's .bss: a file_t's
; size is known only once kernel/fs/vfs.inc is assembled, after this segment.)

        section .storage
; The entry type of each kind of inode (docs/PFS.md, "Directories"), by st_mode's S_IFMT bits >> 12.
pfs_mode_types      db 0, 5, 3, 0, 2, 0, 4, 0, 1, 0, 7, 0, 6, 0, 0, 0

; pfs_mode_type: the entry type for an inode's mode.
;   in:  AX = the mode
;   out: CL = the type
pfs_mode_type:
        push bx
        mov bx, ax
        shr bx, 12
        and bx, 0x0F
        mov cl, [cs:pfs_mode_types + bx]
        pop bx
        ret

; pfs_stamp: set some of an inode's times to now (the clock: clock_read); the inode is made dirty.
;   in:  DI = the inode, CL = which: PFS_STAMP_A, PFS_STAMP_M, PFS_STAMP_C, or'ed together
;   out: nothing
pfs_stamp:
        push ax
        push dx
        KCALL clock_read                ; DX:AX = the time now
        test cl, PFS_STAMP_A
        jz .m
        mov [di + pfs_inode_t.atime], ax
        mov [di + pfs_inode_t.atime + 2], dx
.m:     test cl, PFS_STAMP_M
        jz .c
        mov [di + pfs_inode_t.mtime], ax
        mov [di + pfs_inode_t.mtime + 2], dx
.c:     test cl, PFS_STAMP_C
        jz .done
        mov [di + pfs_inode_t.ctime], ax
        mov [di + pfs_inode_t.ctime + 2], dx
.done:  call pfs_inode_dirty
        pop dx
        pop ax
        ret

; pfs_tmp_of: a node for an inode of a volume (pfs_tmp_node), for the directory routines, which take a node.
;   in:  SI = the volume, AX = the inode's number
;   out: BX = the node
pfs_tmp_of:
        push ax
        mov bx, pfs_tmp_node
        mov [bx + file_t.cluster], ax
        mov al, [si + pfs_volume_t.slot]
        mov [bx + file_t.mount], al
        mov byte [bx + file_t.kind], NODE_PFS_DIR
        pop ax
        ret

; pfs_dir_open: the directory a call changes, and the name it is about: its volume must be mounted read-write, and it
; must be a directory.
;   in:  BX = the directory's node, DX = the name (pfs_name_set)
;   out: CF clear, SI = the volume and DI = the directory's inode; or CF set and AX = EROFS, ENOTDIR or EIO
pfs_dir_open:
        call pfs_name_set
        call pfs_node_inode             ; SI, DI
        jc .done
        call pfs_writable
        jc .done
        push ax
        mov ax, [di + pfs_inode_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        pop ax
        je .done                        ; (CF clear: equal)
        mov ax, ENOTDIR
        stc
.done:  ret

; pfs_make: make a file, a directory or a symbolic link of a name in a directory, and fill a node for it (this file's
; header: the inode, and a directory's first block or a long link's, are written before the entry).
;   in:  BX = the directory's node, DX = the name, CX = the mode (its kind, S_IFREG, S_IFDIR or S_IFLNK, and its
;        permissions), AX = a symbolic link's target (zero-terminated, at most PFS_LINK_MAX bytes), DI = the node to
;        fill (a file_t)
;   out: CF clear (the node filled); or CF set and AX = EEXIST, EROFS, ENOTDIR, ENOSPC, EMLINK, ENAMETOOLONG or EIO
pfs_make:
        push bx
        push cx
        push dx
        push si
        push di
        push ax                         ; (kept, unless an error comes back in it)
        mov [pfs_op_dir], bx
        mov [pfs_op_mode], cx
        mov [pfs_op_target], ax
        mov [pfs_op_node], di
        call pfs_dir_open               ; SI = the volume, DI = the directory's inode
        jc .error
        call pfs_dir_find
        jnc .exists
        cmp ax, ENOENT
        jne .error
        mov ax, [pfs_op_mode]
        call pfs_mode_type
        mov [pfs_op_type], cl
        and ax, S_IFMT
        cmp ax, S_IFDIR
        jne .link
        cmp word [di + pfs_inode_t.links], PFS_LINKS_MAX
        je .mlink                       ; its ".." would be one link too many for the parent
.link:  cmp ax, S_IFLNK
        jne .take
        push si
        mov si, [pfs_op_target]
        KCALL str_len                   ; CX = the target's length
        pop si
        mov [pfs_op_len], cx
        cmp cx, PFS_LINK_MAX
        mov ax, ENAMETOOLONG
        ja .bad_link
        mov ax, ENOENT                  ; (an empty target)
        jcxz .bad_link
        jmp .take
.bad_link:
        jmp .error
.take:  call pfs_ialloc                 ; AX = the inode, BX = it (zeroed)
        jc .error
        mov [pfs_op_ino], ax
        mov di, bx
        mov ax, [pfs_op_mode]
        mov [di + pfs_inode_t.mode], ax
        mov word [di + pfs_inode_t.links], 1
        mov cl, PFS_STAMP_A | PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        and ax, S_IFMT
        cmp ax, S_IFDIR
        je .dir
        cmp ax, S_IFLNK
        je .symlink
        jmp .write
.dir:   mov word [di + pfs_inode_t.links], 2    ; its entry in the parent, and its own "."
        call pfs_first_block            ; AX:BX = its block 0, new (counted in the inode)
        jc .error
        push es
        mov es, ax
        mov ax, [pfs_op_ino]            ; "." names itself ...
        mov [es:bx + pfs_dirent_t.inode], ax
        mov word [es:bx + pfs_dirent_t.reclen], PFS_DOT_RECORD
        mov word [es:bx + pfs_dirent_t.namelen], 1 | 2 << 8     ; (a name of 1, type 2: a directory)
        mov byte [es:bx + pfs_dirent_t.name], '.'
        add bx, PFS_DOT_RECORD
        mov si, [pfs_op_dir]            ; ... and ".." the parent
        mov ax, [si + file_t.cluster]
        mov [es:bx + pfs_dirent_t.inode], ax
        mov word [es:bx + pfs_dirent_t.reclen], PFS_BLOCK_SIZE - PFS_DOT_RECORD
        mov word [es:bx + pfs_dirent_t.namelen], 2 | 2 << 8
        mov word [es:bx + pfs_dirent_t.name], '..'
        pop es
        call pfs_node_inode_si          ; SI = the volume again
        call pfs_block_sync             ; the first block before the inode (rule 2)
        jc .error
        mov word [di + pfs_inode_t.size], PFS_BLOCK_SIZE
        jmp .write
.symlink:
        mov cx, [pfs_op_len]
        mov [di + pfs_inode_t.size], cx
        push si
        push di
        mov si, [pfs_op_target]
        cmp cx, PFS_FAST_LINK_MAX
        ja .slow
        add di, pfs_inode_t.direct      ; a fast link: the target in the pointers (ES: the kernel's)
        rep movsb
        pop di
        pop si
        jmp .write
.slow:  pop di
        pop si
        call pfs_first_block            ; AX:BX = its one block
        jc .error
        push si
        push di
        push es
        mov es, ax
        mov di, bx
        mov si, [pfs_op_target]
        rep movsb
        pop es
        pop di
        pop si
        call pfs_block_sync             ; the target before the inode
        jc .error
.write: call pfs_inode_write            ; the inode before the entry (rule 1)
        jc .error
        mov bx, [pfs_op_dir]
        mov ax, [pfs_op_ino]
        mov cl, [pfs_op_type]
        call pfs_dir_add                ; (left dirty: written back later)
        jc .error
        call pfs_node_inode             ; DI = the directory's inode, again
        jc .error
        cmp byte [pfs_op_type], PFS_TYPE_DIR
        jne .times
        inc word [di + pfs_inode_t.links]       ; the new directory's ".."
.times: mov cl, PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        mov ax, [pfs_op_ino]
        mov di, [pfs_op_node]
        call pfs_node
        jc .error
        pop ax
        clc
        jmp .done
.exists:
        mov ax, EEXIST
        jmp .error
.mlink: mov ax, EMLINK
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_node_inode_si: SI = the volume of the call under way (pfs_op_dir's), after SI was used for something else.
;   in:  nothing
;   out: SI = the volume
pfs_node_inode_si:
        push ax
        push bx
        mov bx, [pfs_op_dir]
        mov al, [bx + file_t.mount]
        call pfs_volume_of
        pop bx
        pop ax
        ret

; pfs_first_block: a new inode's block 0 (a directory's first block, a long link's one block): allocated, counted,
; zeroed in the cache.
;   in:  SI = the volume, DI = the inode
;   out: CF clear and AX:BX = the block; or CF set and AX = ENOSPC or EIO
pfs_first_block:
        push dx
        xor ax, ax
        xor dx, dx
        mov byte [pfs_bmap_alloc], 1
        call pfs_bmap                   ; DX:AX = the new block
        mov byte [pfs_bmap_alloc], 0
        jc .done
        call pfs_block_new              ; AX:BX
.done:  pop dx
        ret

; pfs_remove: unlink or rmdir: take a name out of a directory (written at once), and a link off its inode; an inode
; left with none and held by no open file is freed (pfs_inode_drop).
;   in:  BX = the directory's node, DX = the name, CL = 1 to remove a directory (rmdir), 0 anything else (unlink)
;   out: CF clear; or CF set and AX = ENOENT, EISDIR, ENOTDIR, ENOTEMPTY, EBUSY, EINVAL, EROFS or EIO
pfs_remove:
        push bx
        push cx
        push dx
        push si
        push di
        push ax                         ; (kept, unless an error comes back in it)
        mov [pfs_op_dir], bx
        mov [pfs_op_kind], cl
        call pfs_dir_open               ; SI = the volume
        jc .error
        call pfs_name_dots
        jc .dots
        call pfs_dir_find               ; AX = the inode
        jc .error
        mov [pfs_op_ino], ax
        call pfs_inode_get              ; BX = it
        jc .error
        mov ax, [bx + pfs_inode_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        je .is_dir
        cmp byte [pfs_op_kind], 0
        mov ax, ENOTDIR
        jne .error
        jmp .remove
.is_dir:
        cmp byte [pfs_op_kind], 0
        mov ax, EISDIR
        je .error
        mov ax, [pfs_op_ino]
        call pfs_tmp_of                 ; BX = a node for it
        call pfs_dir_empty
        jc .error
        mov ax, [pfs_op_ino]
        xor bx, bx
        call pfs_is_open                ; (as a current directory is not looked at: TECH_DEBT.md)
        mov ax, EBUSY
        jc .error
.remove:
        mov bx, [pfs_op_dir]
        call pfs_dir_remove             ; the entry goes first, written at once (rule 5)
        jc .error
        mov ax, [pfs_op_ino]
        call pfs_inode_get              ; BX = the inode
        jc .error
        mov di, bx
        dec word [di + pfs_inode_t.links]
        cmp byte [pfs_op_kind], 0
        je .stamp
        mov word [di + pfs_inode_t.links], 0    ; a directory: its "." goes with its name
.stamp: mov cl, PFS_STAMP_C
        call pfs_stamp
        mov bx, [pfs_op_dir]
        call pfs_node_inode             ; DI = the directory's
        jc .error
        cmp byte [pfs_op_kind], 0
        je .times
        dec word [di + pfs_inode_t.links]       ; the ".." of the directory removed
.times: mov cl, PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        mov ax, [pfs_op_ino]
        xor bx, bx
        call pfs_inode_drop
        jc .error
        pop ax
        clc
        jmp .done
.dots:  mov ax, EINVAL
.error: add sp, 2
        stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_is_open: does an open file (the system's table, kernel/fs/files.inc) hold an inode of a volume?
;   in:  SI = the volume, AX = the inode, BX = an open file not to count (0: none)
;   out: CF set when one does; CF clear when none
pfs_is_open:
        push cx
        push di
        mov cl, [si + pfs_volume_t.slot]
        mov di, ofile_table
.next:  cmp di, bx
        je .skip
        cmp byte [di + file_t.kind], NODE_PFS_DIR
        jb .skip
        cmp byte [di + file_t.kind], NODE_PFS_SPECIAL
        ja .skip
        cmp [di + file_t.mount], cl
        jne .skip
        cmp [di + file_t.cluster], ax
        jne .skip
        stc
        jmp .done
.skip:  add di, file_t_size
        cmp di, ofile_table_end
        jb .next
        clc
.done:  pop di
        pop cx
        ret

; pfs_inode_drop: free an inode that has no link left, unless an open file still holds it (then its last close does:
; pfs_release).
;   in:  SI = the volume, AX = the inode, BX = an open file not to count (0: none)
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_inode_drop:
        push bx
        push di
        push ax
        call pfs_is_open
        jc .kept
        call pfs_inode_get              ; BX = it
        jc .error
        cmp word [bx + pfs_inode_t.links], 0
        jne .kept
        pop ax
        push ax
        call pfs_inode_free
        jc .error
.kept:  pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop di
        pop bx
        ret

; pfs_inode_free: free an inode with no links: its blocks given back (a fast symbolic link's pointers and a device's
; number are no blocks), the inode zeroed and written at once (this file's header), its bit cleared.
;   in:  SI = the volume, AX = the inode
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_inode_free:
        push bx
        push cx
        push dx
        push di
        push ax
        call pfs_inode_get              ; BX = it
        jc .error
        mov di, bx
        mov ax, [di + pfs_inode_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFREG
        je .blocks
        cmp ax, S_IFDIR
        je .blocks
        cmp ax, S_IFLNK
        jne .clear
        cmp word [di + pfs_inode_t.size], PFS_FAST_LINK_MAX
        jbe .clear
.blocks:
        xor ax, ax
        xor dx, dx
        call pfs_free_from
        jc .error
.clear: push di
        mov cx, PFS_INODE_SIZE / 2
        xor ax, ax
        rep stosw
        pop di
        call pfs_inode_write
        jc .error
        pop ax
        push ax
        call pfs_ifree
        jc .error
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret

; pfs_link: a hard link: a new name in a directory for an inode of the same volume (not a directory's). The count
; goes up and is written before the entry (rule 4).
;   in:  BX = the directory's node, DX = the name, DI = the node of the inode to link to
;   out: CF clear; or CF set and AX = EEXIST, EXDEV, EPERM, EMLINK, EROFS, ENOTDIR or EIO
pfs_link:
        push bx
        push cx
        push dx
        push si
        push di
        push ax
        mov [pfs_op_dir], bx
        mov [pfs_op_node], di
        call pfs_dir_open               ; SI = the volume
        jc .error
        mov di, [pfs_op_node]
        mov al, [di + file_t.mount]
        cmp al, [si + pfs_volume_t.slot]
        mov ax, EXDEV
        jne .error
        call pfs_dir_find
        mov cx, ax
        mov ax, EEXIST
        jnc .error
        mov ax, cx
        cmp ax, ENOENT
        jne .error
        mov ax, [di + file_t.cluster]
        mov [pfs_op_ino], ax
        call pfs_inode_get              ; BX = it
        jc .error
        mov di, bx
        mov ax, [di + pfs_inode_t.mode]
        call pfs_mode_type              ; CL = its type
        and ax, S_IFMT
        cmp ax, S_IFDIR
        mov ax, EPERM
        je .error
        cmp word [di + pfs_inode_t.links], PFS_LINKS_MAX
        mov ax, EMLINK
        je .error
        inc word [di + pfs_inode_t.links]
        push cx
        mov cl, PFS_STAMP_C
        call pfs_stamp
        pop cx
        call pfs_inode_write            ; the count before the entry
        jc .error
        mov bx, [pfs_op_dir]
        mov ax, [pfs_op_ino]
        call pfs_dir_add
        jc .error
        call pfs_node_inode             ; DI = the directory's
        jc .error
        mov cl, PFS_STAMP_M | PFS_STAMP_C
        call pfs_stamp
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_set_mode: chmod: an inode's permissions (its kind is kept); ctime is now.
;   in:  BX = the node, CX = the mode (its low 12 bits are used)
;   out: CF clear; or CF set and AX = EROFS or EIO
pfs_set_mode:
        push cx
        push si
        push di
        call pfs_node_inode
        jc .done
        call pfs_writable
        jc .done
        and cx, 0o7777
        and word [di + pfs_inode_t.mode], S_IFMT
        or [di + pfs_inode_t.mode], cx
        mov cl, PFS_STAMP_C
        call pfs_stamp
        clc
.done:  pop di
        pop si
        pop cx
        ret

; pfs_set_times: utime: an inode's atime and mtime, given or now; ctime is now.
;   in:  BX = the node, SI = the two times (atime, then mtime: 32 bits each, in the kernel's data), or 0 for now
;   out: CF clear; or CF set and AX = EROFS or EIO
pfs_set_times:
        push cx
        push dx
        push si
        push di
        mov dx, si                      ; DX = the times
        call pfs_node_inode             ; SI = the volume, DI = the inode
        jc .done
        call pfs_writable
        jc .done
        mov cl, PFS_STAMP_A | PFS_STAMP_M | PFS_STAMP_C
        test dx, dx
        jz .stamp
        push ax
        mov si, dx
        mov ax, [si]
        mov [di + pfs_inode_t.atime], ax
        mov ax, [si + 2]
        mov [di + pfs_inode_t.atime + 2], ax
        mov ax, [si + 4]
        mov [di + pfs_inode_t.mtime], ax
        mov ax, [si + 6]
        mov [di + pfs_inode_t.mtime + 2], ax
        pop ax
        mov cl, PFS_STAMP_C
.stamp: call pfs_stamp
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        ret

; pfs_release: an open file of a pfs volume is closed for the last time (kernel/fs/files.inc): an inode unlinked
; while it was open is freed now, unless another open file holds it. Errors are not reported (a close cannot fail).
;   in:  BX = the open file
;   out: nothing
pfs_release:
        push ax
        push si
        push di
        call pfs_node_inode             ; SI, DI
        jc .done
        test byte [si + pfs_volume_t.flags], PFS_VOL_RW
        jz .done
        cmp word [di + pfs_inode_t.links], 0
        jne .done
        mov ax, [bx + file_t.cluster]
        call pfs_inode_drop
.done:  pop di
        pop si
        pop ax
        ret

