; kernel/fs/ramfs_names.inc: unlink and rename, and the freeing of a /tmp file whose name has gone.
;
; Job: take a file's name away (UNLINK, 10) or give it another (RENAME, 38). Both calls are here; a name on a pfs
; volume is sent to kernel/fs/vfs_pfs.inc (step 11c), a name in /tmp is handled with kernel/fs/ramfs.inc's directory.
; In /tmp a rename stays in /tmp (another file of the new name is replaced; a new name elsewhere is EXDEV, Linux's
; answer for another file system). As on UNIX, a file unlinked while open stays readable and writable through its
; open files: its entry is kept, RAMFS_UNLINKED and nameless to lookups and listings, and its blocks are freed when
; the last of them is closed (ramfs_release, from the close of kernel/fs/files.inc). Split from ramfs.inc to keep
; each file under 800 lines; the layout of /tmp (its blocks, its entries) is described there.

        SYSCALL SYS_unlink, sys_unlink
        SYSCALL SYS_rename, sys_rename

        section .bss
        alignb 2
ramfs_moving        resw 1              ; rename: the entry of the file renamed

        section .text

; ramfs_node_entry: the entry of the file of /tmp vfs_node is, for unlink and rename.
;   in:  nothing (vfs_node)
;   out: CF clear and AX = its number; or CF set and AX = EISDIR (a directory) or EROFS (anything not in /tmp)
ramfs_node_entry:
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_RAM_FILE
        je .file
        cmp al, NODE_RAM_DIR
        je .dir
        cmp al, NODE_FAT_DIR
        je .dir
        cmp al, NODE_DEV_DIR
        je .dir
        cmp al, NODE_PFS_DIR
        je .dir
        mov ax, EROFS
        stc
        ret
.dir:   mov ax, EISDIR
        stc
        ret
.file:  mov ax, [vfs_node + file_t.cluster]     ; (CF clear)
        ret

; sys_unlink: unlink(path): take a file's name away (the file's header); only /tmp's files can lose theirs.
;   in:  BX = the path
;   out: CF clear and AX = 0; or CF set and AX = EISDIR, EROFS, or the errno of the path's walk
sys_unlink:
        call vfs_path_from_user
        jc .done
        call vfs_resolve_link           ; (a symbolic link is not followed: it is what would go)
        jc .done
        push bx
        mov bx, vfs_node
        call vfs_pfs_kind               ; a name on a pfs volume: pfs takes it away (kernel/fs/vfs_pfs.inc)
        pop bx
        jc .ram
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        mov ax, EISDIR
        stc
        je .done
        mov si, vfs_path
        xor cl, cl
        jmp vfs_pfs_remove
.ram:   call ramfs_node_entry           ; AX = the entry
        jc .done
        call ramfs_remove
        xor ax, ax
.done:  ret

; sys_rename: rename(old, new): give a file of /tmp another name in /tmp; a file of the new name is replaced (its name
; goes as unlink's would). A file renamed to its own name is left as it is.
;   in:  BX = the old path, CX = the new
;   out: CF clear and AX = 0; or CF set and AX = EISDIR or EROFS (old is no file of /tmp), EXDEV (new is not in
;        /tmp), ENAMETOOLONG, ENOENT, or the errno of a path's walk
sys_rename:
        push cx
        call vfs_path_from_user
        jc .error_pop
        call vfs_resolve_link
        jc .error_pop
        push bx
        mov bx, vfs_node
        call vfs_pfs_kind               ; a name on a pfs volume (kernel/fs/vfs_pfs.inc)
        pop bx
        jc .ram
        mov si, vfs_path
        jmp vfs_pfs_rename              ; (it takes the new path from the stack)
.ram:   call ramfs_node_entry
        jc .error_pop
        mov [ramfs_moving], ax
        pop bx
        call vfs_path_from_user
        jc .done
        call ramfs_parent               ; ramfs_name = the new name, its directory /tmp
        jnc .named
        cmp ax, EROFS
        jne .error
        mov ax, EXDEV                   ; another directory: another file system
.error: stc
.done:  ret
.named: mov si, ramfs_name
        call ramfs_lookup               ; AX = a file of the new name already
        jc .free
        cmp ax, [ramfs_moving]
        je .same
        call ramfs_remove
.free:  mov ax, [ramfs_moving]
        call ramfs_entry_of
        mov si, ramfs_name
        mov cx, RAMFS_NAME_MAX
        call str_copy                   ; (the name is the entry's first field)
.same:  xor ax, ax
        clc
        ret
.error_pop:
        pop cx
        stc
        ret

; ramfs_remove: a file's name goes (unlink, or rename onto it): the file is freed now, or, while an open file still
; holds it, at the last close of those (ramfs_release); until then its entry is RAMFS_UNLINKED.
;   in:  AX = its entry's number
;   out: nothing
ramfs_remove:
        push bx
        push di
        call ramfs_entry_of
        mov byte [di + ramfs_entry_t.used], RAMFS_UNLINKED
        xor bx, bx                      ; no open file is being closed
        call ramfs_forget
        pop di
        pop bx
        ret

; ramfs_release: an open file is being closed for the last time (kernel/fs/files.inc): a file of /tmp unlinked
; meanwhile is freed, unless another open file still holds it.
;   in:  BX = the open file
;   out: nothing
ramfs_release:
        cmp byte [bx + file_t.kind], NODE_RAM_FILE
        jne .done
        push ax
        push di
        mov ax, [bx + file_t.cluster]
        call ramfs_entry_of
        cmp byte [di + ramfs_entry_t.used], RAMFS_UNLINKED
        jne .kept
        call ramfs_forget
.kept:  pop di
        pop ax
.done:  ret

; ramfs_forget: free an unlinked file, its blocks and its entry, unless an open file (other than one being closed)
; still holds it.
;   in:  AX = its entry's number, DI = its entry, BX = the open file being closed (0: none)
;   out: nothing
ramfs_forget:
        push ax
        push si
        mov si, ofile_table
.next:  cmp si, bx
        je .skip
        cmp byte [si + file_t.kind], NODE_RAM_FILE
        jne .skip
        cmp [si + file_t.cluster], ax
        je .held
.skip:  add si, file_t_size
        cmp si, ofile_table_end
        jb .next
        call ramfs_free_chain
        mov word [di + ramfs_entry_t.size], 0
        mov byte [di + ramfs_entry_t.used], RAMFS_UNUSED
.held:  pop si
        pop ax
        ret

