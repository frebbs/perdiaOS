; kernel/storage/pfs_rename.inc: rename on a pfs volume.
;
; Job: rename(old, new) within one pfs volume (kernel/fs/vfs_pfs.inc calls pfs_rename through the storage segment's
; entry table), in docs/PFS.md's order (rule 6): the NEW NAME is written first, at once (a new entry, or the entry
; of the name it replaces made to name the inode instead), and only then the OLD NAME goes, at once: a crash between
; leaves the file with both names (a link count one too low, which fsck corrects), never with none. Then, for a
; directory moved to another parent, its ".." is written to name the new parent and both parents' link counts follow;
; and an inode the new name used to name loses that link (freed at 0, as unlink frees: pfs_inode_drop).
; As POSIX has it: a file may replace a file and a directory an empty directory; a directory cannot be moved inside
; itself (EINVAL); the two names of one inode leave everything as it is; "." and ".." cannot be renamed (EINVAL).

PFS_DEPTH_MAX       equ 1024            ; ".." entries followed at most up a tree (a broken disk's loop ends there)

        section .storage

; pfs_rename: rename a name of a directory to a name of a directory of the same volume (this file's header).
;   in:  BX = the old name's directory (a node), DX = the old name, SI = the new name's directory, DI = the new name
;   out: CF clear; or CF set and AX = EXDEV, EINVAL, ENOENT, ENOTDIR, EISDIR, ENOTEMPTY, EBUSY, EROFS or EIO
pfs_rename:
        push bx
        push cx
        push dx
        push si
        push di
        push ax                         ; (kept, unless an error comes back in it)
        mov [pfs_ren_old_dir], bx
        mov [pfs_ren_old_name], dx
        mov [pfs_ren_new_dir], si
        mov [pfs_ren_new_name], di
        mov al, [bx + file_t.mount]
        cmp al, [si + file_t.mount]
        mov ax, EXDEV
        jne .error
        mov bx, si                      ; the new name: in a directory written to
        mov dx, di
        call pfs_dir_open               ; SI = the volume
        jc .error
        call pfs_name_dots
        jc .invalid
        call pfs_dir_find               ; AX = the inode it names, if it does
        jnc .named
        cmp ax, ENOENT
        jne .error
        xor ax, ax
.named: mov [pfs_ren_ino2], ax
        mov bx, [pfs_ren_old_dir]       ; the old name
        mov dx, [pfs_ren_old_name]
        call pfs_dir_open
        jc .error
        call pfs_name_dots
        jc .invalid
        call pfs_dir_find
        jc .error
        mov [pfs_op_ino], ax
        cmp ax, [pfs_ren_ino2]
        je .ok                          ; two names of one inode: nothing to do
        call pfs_inode_get              ; BX = it
        jc .error
        mov ax, [bx + pfs_inode_t.mode]
        call pfs_mode_type
        mov [pfs_op_type], cl
        mov byte [pfs_op_kind], 0
        cmp cl, PFS_TYPE_DIR
        jne .replaced
        mov byte [pfs_op_kind], 1
        mov bx, [pfs_ren_new_dir]       ; a directory: not into itself or below it
        mov ax, [bx + file_t.cluster]
        mov dx, [pfs_op_ino]
        call pfs_is_below
        jc .invalid
.replaced:
        mov ax, [pfs_ren_ino2]
        test ax, ax
        jz .write
        call pfs_inode_get              ; BX = the inode the new name names
        jc .error
        mov ax, [bx + pfs_inode_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        je .over_dir
        cmp byte [pfs_op_kind], 0       ; a file over a file
        je .write
        mov ax, ENOTDIR
        jmp .error
.over_dir:
        cmp byte [pfs_op_kind], 0
        mov ax, EISDIR
        je .error
        mov ax, [pfs_ren_ino2]          ; a directory over an empty directory not in use
        call pfs_tmp_of
        call pfs_dir_empty
        jc .error
        mov ax, [pfs_ren_ino2]
        xor bx, bx
        call pfs_is_open
        mov ax, EBUSY
        jc .error
.write: mov bx, [pfs_ren_new_dir]       ; 1. the new name, written at once
        mov dx, [pfs_ren_new_name]
        call pfs_name_set
        mov ax, [pfs_op_ino]
        mov cl, [pfs_op_type]
        cmp word [pfs_ren_ino2], 0
        je .add
        call pfs_dir_set
        jmp .added
.add:   call pfs_dir_add
.added: jc .error
        call pfs_block_sync
        jc .error
        mov bx, [pfs_ren_old_dir]       ; 2. the old name goes, at once
        mov dx, [pfs_ren_old_name]
        call pfs_name_set
        call pfs_dir_remove
        jc .error
        call pfs_ren_parents            ; 3. a directory moved: its ".." and the parents' counts
        jc .error
        mov ax, [pfs_ren_ino2]          ; 4. the inode replaced loses its name
        test ax, ax
        jz .stamp
        call pfs_inode_get
        jc .error
        mov di, bx
        dec word [di + pfs_inode_t.links]
        cmp byte [pfs_op_kind], 0
        je .dropped
        mov word [di + pfs_inode_t.links], 0    ; a directory: its "." too; the parent loses its ".."
        mov cl, PFS_STAMP_C
        call pfs_stamp
        mov bx, [pfs_ren_new_dir]
        call pfs_node_inode
        jc .error
        dec word [di + pfs_inode_t.links]
        call pfs_inode_dirty
        jmp .drop
.dropped:
        mov cl, PFS_STAMP_C
        call pfs_stamp
.drop:  mov ax, [pfs_ren_ino2]
        xor bx, bx
        call pfs_inode_drop
        jc .error
.stamp: mov ax, [pfs_op_ino]            ; the times: the inode's ctime, both directories' mtime and ctime
        call pfs_inode_get
        jc .error
        mov di, bx
        mov cl, PFS_STAMP_C
        call pfs_stamp
        mov cl, PFS_STAMP_M | PFS_STAMP_C
        mov bx, [pfs_ren_old_dir]
        call pfs_node_inode
        jc .error
        call pfs_stamp
        mov bx, [pfs_ren_new_dir]
        call pfs_node_inode
        jc .error
        call pfs_stamp
.ok:    pop ax
        clc
        jmp .done
.invalid:
        mov ax, EINVAL
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; pfs_ren_parents: after a directory has moved to another parent (pfs_rename): its ".." names the new parent (written
; at once), the old parent loses a link and the new one gains one. Nothing for a file, or a move in one directory.
;   in:  SI = the volume (pfs_op_ino, pfs_op_kind, pfs_ren_old_dir, pfs_ren_new_dir)
;   out: CF clear; or CF set and AX = EIO or EROFS
pfs_ren_parents:
        push bx
        push dx
        push di
        push es
        cmp byte [pfs_op_kind], 0
        je .none
        mov bx, [pfs_ren_old_dir]
        mov dx, [bx + file_t.cluster]
        mov bx, [pfs_ren_new_dir]
        mov bx, [bx + file_t.cluster]
        cmp bx, dx
        je .none
        mov ax, [pfs_op_ino]
        call pfs_tmp_of                 ; BX = a node for the directory moved
        call pfs_dotdot                 ; AX:DI = its ".."
        jc .done
        mov es, ax
        mov bx, [pfs_ren_new_dir]
        mov ax, [bx + file_t.cluster]
        mov [es:di + pfs_dirent_t.inode], ax
        call pfs_block_sync
        jc .done
        mov bx, [pfs_ren_old_dir]
        call pfs_node_inode             ; DI = the old parent's inode
        jc .done
        dec word [di + pfs_inode_t.links]
        call pfs_inode_dirty
        mov bx, [pfs_ren_new_dir]
        call pfs_node_inode
        jc .done
        inc word [di + pfs_inode_t.links]
        call pfs_inode_dirty
.none:  clc
.done:  pop es
        pop di
        pop dx
        pop bx
        ret

; pfs_is_below: is a directory a given one, or inside it? Its ".." entries are followed up to the root.
;   in:  SI = the volume, AX = the directory, DX = the one it may be inside
;   out: CF set when it is (or the way up is broken: refused all the same); CF clear when it is not
pfs_is_below:
        push ax
        push bx
        push cx
        push di
        push es
        mov cx, PFS_DEPTH_MAX
.up:    cmp ax, dx
        je .yes
        cmp ax, PFS_ROOT_INO
        je .no
        call pfs_tmp_of                 ; BX = a node for it
        call pfs_dotdot                 ; AX:DI = its ".."
        jc .yes
        mov es, ax
        mov ax, [es:di + pfs_dirent_t.inode]
        loop .up
.yes:   stc
        jmp .done
.no:    clc
.done:  pop es
        pop di
        pop cx
        pop bx
        pop ax
        ret
