; kernel/fs/vfs_pfs.inc: the VFS's side of writing a pfs volume, and the system calls that change a disk's files.
;
; Job: let programs write the pfs volumes mounted read-write (step 11c; docs/PFS.md). The work is done by pfs in the
; storage segment (kernel/storage/pfs_ops.inc and the files beside it); here are the system calls and the VFS's part:
; paths walked, nodes and open files, bytes copied from the caller. Decided 2026-12-10: only pfs is written this way;
; the boot floppy's FAT stays read-only (EROFS), and /tmp (kernel/fs/ramfs.inc) keeps its own calls.
;   open(path, O_CREAT)          a new file on a pfs volume (vfs_pfs_create, from ramfs_open_missing); a pfs file opened
;                                for writing needs its volume read-write (EROFS), and O_TRUNC empties it (vfs_pfs_open)
;   write(fd, buffer, count)     at the position (the end with O_APPEND): pfs_write_chunk gives the place in a block of
;                                the cache (found, or allocated as the file grows), the bytes are copied there from the
;                                caller, pfs_write_end moves the size and the times (vfs_pfs_write)
;   unlink(path) 10, rename(old, new) 38: from kernel/fs/ramfs.inc's calls, for a pfs name (vfs_pfs_remove,
;                                vfs_pfs_rename); a rename to another volume is EXDEV
;   link(old, new) 9, symlink(target, path) 83, mkdir(path, mode) 39, rmdir(path) 40, chmod(path, mode) 15,
;   utime(path, times) 30, truncate(path, length) 92, ftruncate(fd, length) 93, sync() 36, fsync(fd) 118
; A call on anything that is not pfs gives EROFS (the boot floppy), or what Linux gives for it. A name is made or
; removed through its directory: vfs_split_path walks the path's directory and keeps its last name; "." and ".." are
; neither made nor removed. Permissions are not checked: perdiaOS has one user. A new file is rw-r--r--, whatever
; open's third argument; mkdir and chmod take the mode given.

        SYSCALL SYS_link,      sys_link
        SYSCALL SYS_symlink,   sys_symlink
        SYSCALL SYS_mkdir,     sys_mkdir
        SYSCALL SYS_rmdir,     sys_rmdir
        SYSCALL SYS_chmod,     sys_chmod
        SYSCALL SYS_utime,     sys_utime
        SYSCALL SYS_truncate,  sys_truncate
        SYSCALL SYS_ftruncate, sys_ftruncate
        SYSCALL SYS_sync,      sys_sync
        SYSCALL SYS_fsync,     sys_fsync

VFS_PFS_FILE_MODE   equ S_IFREG | 0o644 ; a file made by open
VFS_PFS_LINK_MODE   equ S_IFLNK | 0o777 ; a symbolic link
VFS_UTIME_SIZE      equ 8               ; struct utimbuf: actime and modtime, 32 bits each

        section .rodata
msg_pfs_unclean     db "pfs: the volume was not cleanly unmounted: mounted read-only; run fsck -y on its device", 13, 10, 0
msg_pfs_locked      db "pfs: the disk is write-protected: mounted read-only", 13, 10, 0

        section .bss
vfs_new_name        resb NAME_MAX + 1   ; vfs_split_path: the path's last name
vfs_old_name        resb NAME_MAX + 1   ; rename's old name; symlink's target
vfs_old_dir         resb file_t_size    ; rename: the old name's directory
vfs_pfs_node        resb file_t_size    ; a node pfs fills (mkdir, symlink) or is given (link)
vfs_times           resb VFS_UTIME_SIZE ; utime's two times
pfs_tmp_node        resb file_t_size    ; the storage segment's (kernel/storage/pfs_ops.inc, pfs_tmp_of): its size is here

        section .text

; vfs_split_path: split a path into the directory its last name is in, walked to vfs_node, and that name, copied to
; vfs_new_name: for the calls that make, remove or rename a name. Slashes at the path's end are dropped ("dir/" is
; "dir"); a path with no "/" names something in the current directory.
;   in:  SI = the path (vfs_path: it is cut)
;   out: CF clear and CX = the name's length; or CF set and AX = ENOENT (no name: "/" or ""), ENAMETOOLONG, or the
;        errno of the directory's walk
vfs_split_path:
        push bx
        push si
        push di
        mov di, si                      ; DI = the path's start
        call str_len                    ; CX = its length
.trim:  jcxz .none
        mov bx, si
        add bx, cx
        cmp byte [bx - 1], '/'
        jne .find
        mov byte [bx - 1], 0
        dec cx
        jmp .trim
.find:  xor bx, bx                      ; BX = just past the last "/" (0: none)
.scan:  lodsb
        test al, al
        jz .scanned
        cmp al, '/'
        jne .scan
        mov bx, si
        jmp .scan
.scanned:
        mov si, bx
        test bx, bx
        jnz .name
        mov si, di
.name:  call str_len
        cmp cx, NAME_MAX
        ja .long
        push di
        mov di, vfs_new_name
        call str_copy                   ; CX = the name's length
        pop di
        push cx
        test bx, bx                     ; the directory: the path up to its last "/" (kept), or "."
        jz .here
        mov byte [bx], 0
        jmp .walk
.here:  mov word [di], '.'              ; (a "." and its zero)
.walk:  mov si, di
        call vfs_resolve
        pop cx
        jmp .done
.none:  mov ax, ENOENT
        stc
        jmp .done
.long:  mov ax, ENAMETOOLONG
        stc
.done:  pop di
        pop si
        pop bx
        ret

; vfs_pfs_kind: is a node of a pfs volume (a directory, file, symbolic link or special inode)?
;   in:  BX = the node
;   out: CF clear when it is; CF set when not
vfs_pfs_kind:
        cmp byte [bx + file_t.kind], NODE_PFS_DIR
        jb .no
        cmp byte [bx + file_t.kind], NODE_PFS_SPECIAL
        ja .no
        clc
        ret
.no:    stc
        ret

; vfs_pfs_dir: is vfs_node a pfs directory (where a name is to be made or removed)? Else EROFS: the other
; directories are on the read-only floppy (/tmp's are ramfs's to make).
;   in:  nothing (vfs_node)
;   out: CF clear; or CF set and AX = EROFS
vfs_pfs_dir:
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        je .yes                         ; (CF clear: equal)
        mov ax, EROFS
        stc
.yes:   ret

; vfs_pfs_create: open's O_CREAT in a pfs directory: an empty file of the name vfs_split_path kept, which becomes vfs_node.
;   in:  vfs_node = the directory, vfs_new_name = the name
;   out: CF clear; or CF set and AX = pfs_make's errno
vfs_pfs_create:
        push bx
        push cx
        push dx
        push di
        mov bx, vfs_node                ; (pfs_make reads the directory before it fills the node)
        mov dx, vfs_new_name
        mov cx, VFS_PFS_FILE_MODE
        mov di, vfs_node
        STORAGE pfs_make
        pop di
        pop dx
        pop cx
        pop bx
        ret

; vfs_pfs_open: open's checks for a pfs file opened for writing: its volume must be read-write, and O_TRUNC empties it.
;   in:  CX = open's flags, vfs_node
;   out: CF clear; or CF set and AX = EROFS or the truncation's errno
vfs_pfs_open:
        cmp byte [vfs_node + file_t.kind], NODE_PFS_FILE
        jne .ok
        test cx, O_ACCMODE
        jz .ok
        push bx
        push dx
        push si
        mov al, [vfs_node + file_t.mount]
        STORAGE pfs_volume_of           ; SI = the volume
        test byte [si + pfs_volume_t.flags], PFS_VOL_RW
        mov ax, EROFS
        stc
        jz .done
        test cx, O_TRUNC
        jz .done_ok
        mov bx, vfs_node
        xor ax, ax
        xor dx, dx
        STORAGE pfs_truncate
        jc .done
        mov word [vfs_node + file_t.size], 0
        mov word [vfs_node + file_t.size + 2], 0
.done_ok:
        clc
.done:  pop si
        pop dx
        pop bx
        ret
.ok:    clc
        ret

; vfs_pfs_write: write(fd, buffer, count) on a pfs file (this file's header).
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written (fewer when the disk filled, or the buffer ran out of the caller's
;        segment); or CF set and AX = EBADF, EROFS, ENOSPC, EFBIG, EIO or EFAULT
vfs_pfs_write:
        test byte [bx + file_t.flags], O_ACCMODE
        jz .badf
        mov si, cx                      ; SI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes written so far
        test word [bx + file_t.flags], O_APPEND
        jz .chunk
        push si
        STORAGE pfs_node_inode          ; DI = the inode: the position is its size
        pop si
        jc .done
        mov ax, [di + pfs_inode_t.size]
        mov cx, [di + pfs_inode_t.size + 2]
        mov [bx + file_t.pos], ax
        mov [bx + file_t.pos + 2], cx
.chunk: test dx, dx
        jz .ok
        mov cx, [bx + file_t.pos]       ; CX = this block's part: to the block's end, at most what is left
        and cx, PFS_BLOCK_SIZE - 1
        neg cx
        add cx, PFS_BLOCK_SIZE
        cmp cx, dx
        jbe .check
        mov cx, dx
.check: call user_readable              ; asked first: a failed copy would zero the file's bytes in the cache
        jc .fault
        push dx
        mov ax, [bx + file_t.pos]
        mov dx, [bx + file_t.pos + 2]
        STORAGE pfs_write_chunk         ; AX:DI = the place, CX = the room in its block
        pop dx
        jc .stopped
        cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push es
        mov es, ax                      ; the block, in the cache
        call copy_from_user
        pop es
        jc .fault                       ; (never: the range was asked above)
        add si, cx
        add bp, cx
        sub dx, cx
        add [bx + file_t.pos], cx
        adc word [bx + file_t.pos + 2], 0
        push dx
        mov ax, [bx + file_t.pos]
        mov dx, [bx + file_t.pos + 2]
        STORAGE pfs_write_end           ; DX:AX = the size now
        mov [bx + file_t.size], ax
        mov [bx + file_t.size + 2], dx
        pop dx
        jmp .chunk
.fault: mov ax, bp
        jmp user_fault_after            ; the bytes written before the bad pointer, or EFAULT
.stopped:
        test bp, bp
        jz .done                        ; nothing written: the error (CF set)
.ok:    mov ax, bp
        clc
.done:  ret
.badf:  mov ax, EBADF
        stc
        ret

; vfs_pfs_remove: unlink or rmdir of a name on a pfs volume: its directory is walked and pfs takes the name out.
;   in:  SI = the path (vfs_path), CL = 1 for rmdir, 0 for unlink
;   out: CF clear and AX = 0; or CF set and AX = the errno
vfs_pfs_remove:
        push cx
        call vfs_split_path
        pop cx
        jc .done
        call vfs_pfs_dir
        jc .done
        mov bx, vfs_node
        mov dx, vfs_new_name
        STORAGE pfs_remove
        jc .done
        xor ax, ax
.done:  ret

; vfs_pfs_rename: rename(old, new) when old is a name on a pfs volume (from sys_rename, kernel/fs/ramfs.inc): both
; directories walked, and pfs renames (EXDEV when new is on another volume or file system).
;   in:  SI = old's path (vfs_path); on the stack (pushed by sys_rename): new's path in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = the errno (the stack's word taken)
vfs_pfs_rename:
        call vfs_split_path                 ; the old name's directory and name
        jc .error_pop
        mov si, vfs_new_name
        mov di, vfs_old_name
        mov cx, NAME_MAX
        call str_copy
        mov si, vfs_node
        mov di, vfs_old_dir
        mov cx, file_t_size
        rep movsb
        pop bx                          ; the new name's
        call vfs_path_from_user
        jc .done
        call vfs_split_path
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        mov ax, EXDEV
        jne .error
        mov bx, vfs_old_dir
        mov dx, vfs_old_name
        mov si, vfs_node
        mov di, vfs_new_name
        STORAGE pfs_rename
        jc .done
        xor ax, ax
        ret
.error_pop:
        pop cx
.error: stc
.done:  ret

; vfs_pfs_release: the last close of an open file (kernel/fs/files.inc): pfs frees an inode unlinked while it was open.
;   in:  BX = the open file
;   out: nothing
vfs_pfs_release:
        call vfs_pfs_kind
        jc .done
        STORAGE pfs_release
.done:  ret

; vfs_pfs_size: a pfs file's size from its inode, for lseek's SEEK_END (another open file may have made it grow).
;   in:  BX = the open file (a pfs file)
;   out: CF clear and DI:AX = the size; or CF set and AX = EIO
vfs_pfs_size:
        push si
        STORAGE pfs_node_inode          ; DI = the inode
        jc .done
        mov ax, [di + pfs_inode_t.size]
        mov di, [di + pfs_inode_t.size + 2]
.done:  pop si
        ret

; vfs_pfs_mounted: say why a pfs volume was mounted read-only when mount did not ask for it (the console's message).
;   in:  DX = pfs_mount's answer (PFS_MOUNTED_*)
;   out: nothing
vfs_pfs_mounted:
        push si
        mov si, msg_pfs_unclean
        cmp dx, PFS_MOUNTED_UNCLEAN
        je .say
        mov si, msg_pfs_locked
        cmp dx, PFS_MOUNTED_LOCKED
        jne .done
.say:   call console_puts
.done:  pop si
        ret

; sys_mkdir: mkdir(path, mode): a directory on a pfs volume.
;   in:  BX = the path, CX = the mode (its permissions)
;   out: CF clear and AX = 0; or CF set and AX = EEXIST, EROFS, ENOENT, ENOSPC, EMLINK or another errno
sys_mkdir:
        push cx
        call vfs_path_from_user
        jc .error_pop
        call vfs_resolve
        mov ax, EEXIST
        jnc .error_pop
        call vfs_split_path
        jc .error_pop
        call vfs_pfs_dir
        pop cx
        jc .done
        and cx, 0o7777
        or cx, S_IFDIR
        mov bx, vfs_node
        mov dx, vfs_new_name
        mov di, vfs_pfs_node
        STORAGE pfs_make
        jc .done
        xor ax, ax
        ret
.error_pop:
        pop cx
        stc
.done:  ret

; sys_rmdir: rmdir(path): an empty directory of a pfs volume goes (not a volume's root: EBUSY).
;   in:  BX = the path
;   out: CF clear and AX = 0; or CF set and AX = ENOTDIR, ENOTEMPTY, EBUSY, EROFS or another errno
sys_rmdir:
        call vfs_path_from_user
        jc .done
        call vfs_resolve_link
        jc .done
        mov bx, vfs_node
        call vfs_pfs_kind
        jc .other
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        mov ax, ENOTDIR
        jne .error
        cmp word [vfs_node + file_t.cluster], PFS_ROOT_INO
        mov ax, EBUSY
        je .error
        mov si, vfs_path
        mov cl, 1
        jmp vfs_pfs_remove
.other: mov ax, EROFS                   ; the floppy's directories, /dev, /tmp
.error: stc
.done:  ret

; sys_link: link(old, new): a hard link on a pfs volume (old must not be a directory: EPERM; new on the same volume:
; EXDEV).
;   in:  BX = the old path, CX = the new path
;   out: CF clear and AX = 0; or CF set and AX = the errno
sys_link:
        push cx
        call vfs_path_from_user
        jc .error_pop
        call vfs_resolve_link
        jc .error_pop
        mov bx, vfs_node
        call vfs_pfs_kind
        mov ax, EPERM
        jc .error_pop
        mov si, vfs_node
        mov di, vfs_pfs_node
        mov cx, file_t_size
        rep movsb
        pop bx
        call vfs_path_from_user
        jc .done
        call vfs_split_path
        jc .done
        call vfs_pfs_dir
        jc .exdev
        mov bx, vfs_node
        mov dx, vfs_new_name
        mov di, vfs_pfs_node
        STORAGE pfs_link
        jc .done
        xor ax, ax
        ret
.exdev: mov ax, EXDEV
        stc
        ret
.error_pop:
        pop cx
        stc
.done:  ret

; sys_symlink: symlink(target, path): a symbolic link on a pfs volume (its target is kept as given, not looked at).
;   in:  BX = the target, CX = the link's path
;   out: CF clear and AX = 0; or CF set and AX = EEXIST, ENAMETOOLONG, EROFS or another errno
sys_symlink:
        push cx
        mov si, bx
        mov di, vfs_old_name
        mov cx, NAME_MAX + 1
        call copy_string_from_user
        pop bx
        jc .done
        call vfs_path_from_user
        jc .done
        call vfs_resolve_link
        mov ax, EEXIST
        jnc .error
        call vfs_split_path
        jc .done
        call vfs_pfs_dir
        jc .done
        mov bx, vfs_node
        mov dx, vfs_new_name
        mov cx, VFS_PFS_LINK_MODE
        mov ax, vfs_old_name
        mov di, vfs_pfs_node
        STORAGE pfs_make
        jc .done
        xor ax, ax
        ret
.error: stc
.done:  ret

; vfs_pfs_node_of: walk a path to a node of a pfs volume, for chmod, utime and truncate.
;   in:  BX = the path in the caller's segment
;   out: CF clear and BX = the node (vfs_node); or CF set and AX = EROFS (not on pfs) or the walk's errno
vfs_pfs_node_of:
        call vfs_path_from_user
        jc .done
        call vfs_resolve
        jc .done
        mov bx, vfs_node
        call vfs_pfs_kind
        jnc .done
        mov ax, EROFS
.done:  ret

; sys_chmod: chmod(path, mode): a pfs inode's permissions.
;   in:  BX = the path, CX = the mode
;   out: CF clear and AX = 0; or CF set and AX = EROFS or another errno
sys_chmod:
        call vfs_pfs_node_of
        jc .done
        STORAGE pfs_set_mode
        jc .done
        xor ax, ax
.done:  ret

; sys_utime: utime(path, times): a pfs inode's atime and mtime (times: a struct utimbuf in the caller's segment, or 0
; for now).
;   in:  BX = the path, CX = the times
;   out: CF clear and AX = 0; or CF set and AX = EROFS or another errno
sys_utime:
        xor si, si                      ; SI = the times (0: now)
        jcxz .walk
        push si
        push di
        mov si, cx
        mov di, vfs_times
        mov cx, VFS_UTIME_SIZE
        call copy_from_user
        pop di
        pop si
        jc .done                        ; a bad pointer: the times stay (the call gives -EFAULT)
        mov si, vfs_times
.walk:  push si
        call vfs_pfs_node_of
        pop si
        jc .done
        STORAGE pfs_set_times
        jc .done
        xor ax, ax
.done:  ret

; sys_truncate: truncate(path, length): a pfs file's size (the length in DX:CX).
;   in:  BX = the path, DX:CX = the length
;   out: CF clear and AX = 0; or CF set and AX = EISDIR, EINVAL, EROFS or another errno
sys_truncate:
        push dx
        push cx
        call vfs_pfs_node_of
        pop cx
        pop dx
        jc .done
        mov ax, cx
        jmp vfs_pfs_truncate
.done:  ret

; sys_ftruncate: ftruncate(fd, length): an open pfs file's size (the length in DX:CX); it must be open for writing.
;   in:  BX = the descriptor, DX:CX = the length
;   out: CF clear and AX = 0; or CF set and AX = EBADF, EINVAL, EROFS or EIO
sys_ftruncate:
        call vfs_file                   ; BX = the open file
        jc .done
        mov ax, EINVAL
        test byte [bx + file_t.flags], O_ACCMODE
        stc
        jz .done
        mov ax, cx
        jmp vfs_pfs_truncate
.done:  ret

; vfs_pfs_truncate: set a pfs node's size (a file's; a directory: EISDIR; anything else: EINVAL).
;   in:  BX = the node, DX:AX = the size
;   out: CF clear and AX = 0; or CF set and AX = the errno
vfs_pfs_truncate:
        cmp byte [bx + file_t.kind], NODE_PFS_FILE
        je .file
        cmp byte [bx + file_t.kind], NODE_PFS_DIR
        mov ax, EISDIR
        je .error
        call vfs_pfs_kind
        mov ax, EROFS
        jc .error
        mov ax, EINVAL
.error: stc
        ret
.file:  STORAGE pfs_truncate
        jc .done
        mov [bx + file_t.size], ax
        mov [bx + file_t.size + 2], dx
        xor ax, ax
.done:  ret

; sys_sync: sync(): everything changed on the pfs volumes is written (their dirty inodes and blocks).
;   in:  nothing
;   out: CF clear and AX = 0; or CF set and AX = the first write's errno
sys_sync:
        xor ah, ah
        call vfs_sync_all
        jc .done
        xor ax, ax
.done:  ret

; sys_fsync: fsync(fd): everything changed on the open file's pfs volume is written (all of it, not the file's only:
; one sync of the volume costs the floppy about what the file's own blocks would). Another kind of file: nothing to do.
;   in:  BX = the descriptor
;   out: CF clear and AX = 0; or CF set and AX = EBADF or the write's errno
sys_fsync:
        call vfs_file
        jc .done
        call vfs_pfs_kind
        jc .none
        mov al, [bx + file_t.mount]
        xor ah, ah
        STORAGE pfs_sync
        jc .done
.none:  xor ax, ax
        clc
.done:  ret
