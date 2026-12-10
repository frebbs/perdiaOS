; kernel/fs/vfs_mount.inc: the mount table, and the VFS's side of the pfs volumes mounted in it.
;
; Job: let a second kind of file system sit in the one tree. The MOUNT TABLE has MOUNT_MAX slots; each holds the
; directory a volume is mounted on (its MOUNT POINT, kept as the node the walk reached there) and, in
; kernel/storage/pfs.inc, the volume. "/" stays the boot floppy's FAT, and /dev the device directory, both built in
; (kernel/fs/vfs.inc); the table holds what mount added. Decided 2026-12-07: the boot floppy carries an empty
; directory, /mnt, as the place to mount on, as it carries an empty /dev.
;   mount(source, target, type, flags)  Linux's call 21, its arguments simplified: source is a block device's file
;       (/dev/fd0, /dev/fd1), target a directory, type "pfs", the one kind there is to mount; flags (SI) may say
;       MS_RDONLY, data (DI) is not read. Since step 11c a clean volume is mounted read-write unless MS_RDONLY is
;       given; one not cleanly unmounted, or on a write-protected disk, is mounted read-only, and the console says why
;       (kernel/storage/pfs_volume.inc has the mount rules). Errors: ENOTBLK (the source is no block device), ENOTDIR,
;       ENODEV (another type), EBUSY (the target is "/", /dev or a volume's root already, the drive is mounted, or the
;       table is full), EINVAL (no pfs volume this driver reads), EIO, ENOENT.
;   umount(target)  Linux's call 22 (oldumount): EINVAL when the target is no volume's root, EBUSY while a file of
;       the volume is open, the current directory is on it, or another volume is mounted on one of its directories.
;       A read-write volume is written whole and marked clean first (pfs_unmount); when that fails, it stays mounted.
;   readlink(path, buffer, size)  85: a symbolic link's target, not followed, with no zero added; EINVAL when the
;       path's last name is no symbolic link.
;   lstat(path, buffer)  107: stat of the path's last name itself, a symbolic link not followed.
; The walk (vfs_resolve) calls in here at each name: vfs_pfs_step looks a name up in a pfs directory, and
; vfs_mount_cover turns a mount point into the root of the volume mounted on it. ".." from a volume's root steps
; back over the mount point: the walk takes the mount point's node and steps ".." from it in its own file system.
; A SYMBOLIC LINK met on the way is followed by vfs_link_follow: the path still to walk becomes the link's target
; followed by the rest ("deep/file.txt" through deep -> docs/notes/deep is walked as "docs/notes/deep/file.txt"),
; from the root when the target starts with "/" (the whole tree's root: a link on a pfs volume can lead to the
; FAT's files), else from the directory holding the link. At most SYMLOOP_MAX links are followed in one walk,
; then ELOOP, as Linux stops a loop. A link that is the path's last name is followed too, except for lstat and
; readlink (vfs_resolve_link).
; For open, read, getdents and stat, a pfs node is handled here: a file reads from its position through the block
; cache, a directory lists its entries (their type from the entry itself, as ext2 gives d_type), and stat fills
; every field from the inode (mode, links, uid, gid, size, the three times, blocks; st_dev the floppy's number).

MOUNT_MAX           equ PFS_VOLUMES     ; one pfs volume per slot
MOUNT_TYPE_MAX      equ 8               ; the longest file system type name read
MOUNT_PATH_SIZE     equ 40              ; the mount point's path kept for /dev/mounts, its zero included
SYMLOOP_MAX         equ 8               ; symbolic links followed in one walk (tools/pfs.py: SYMLINK_DEPTH)
PFS_TYPES           equ 8               ; the entry types pfs knows, 0 (unknown) to 7 (symbolic link)

; One slot of the mount table.
struc mount_t
    .used       resb 1
    .pad        resb 1
    .point      resb file_t_size        ; the directory mounted on, as the walk reached it
    .path       resb MOUNT_PATH_SIZE    ; its absolute path, for /dev/mounts (kernel/fs/dev.inc); a longer one is cut
endstruc

        SYSCALL SYS_mount,    sys_mount
        SYSCALL SYS_umount,   sys_umount
        SYSCALL SYS_readlink, sys_readlink
        SYSCALL SYS_lstat,    sys_lstat

        section .rodata
vfs_type_pfs        db "pfs", 0
VFS_TYPE_PFS_SIZE   equ $ - vfs_type_pfs
; getdents' d_type for each pfs entry type (docs/PFS.md, "Directories": ext2's numbers).
vfs_pfs_dtypes      db DT_UNKNOWN, DT_REG, DT_DIR, DT_CHR, DT_BLK, DT_FIFO, DT_SOCK, DT_LNK
; The fields stat copies from a pfs inode: (offset in the inode, offset in struct stat, bytes).
vfs_pfs_stat_fields:
        db pfs_inode_t.mode, stat_t.mode, 8     ; mode, links, uid, gid: the same order in both
        db pfs_inode_t.size, stat_t.size, 4
        db pfs_inode_t.atime, stat_t.atime, 4
        db pfs_inode_t.mtime, stat_t.mtime, 4
        db pfs_inode_t.ctime, stat_t.ctime, 4
vfs_pfs_stat_fields_end:

        section .bss
vfs_mounts          resb MOUNT_MAX * mount_t_size
vfs_follow          resb 1              ; 1: the walk follows a symbolic link that is the path's last name
vfs_links           resb 1              ; the symbolic links followed so far in this walk
vfs_mount_drive     resb 1              ; mount: the source's drive,
vfs_mount_part      resb 1              ;   its partition (0: the whole device)
vfs_mount_rdev      resw 1              ;   and its device number
vfs_parent          resb file_t_size    ; the directory holding the name the walk last stepped to
vfs_link_path       resb PATH_MAX + 1   ; the path left to walk after a symbolic link
vfs_link_tmp        resb PATH_MAX + 1
vfs_pfs_name        resb NAME_MAX + 1   ; a pfs entry's name, zero-terminated, for getdents
vfs_mount_type      resb MOUNT_TYPE_MAX + 1
        alignb 2
vfs_mount_flags     resw 1              ; mount: its flags (MS_RDONLY)

        section .text

; vfs_mount_slot: a slot of the mount table.
;   in:  AL = the slot's number
;   out: BX = the slot (a mount_t)
vfs_mount_slot:
        push ax
        xor ah, ah
        imul bx, ax, mount_t_size
        add bx, vfs_mounts
        pop ax
        ret

; vfs_mount_cover: if vfs_node is a directory with a volume mounted on it, make it that volume's root.
;   in:  nothing (vfs_node)
;   out: CF clear; or CF set and AX = EIO (the root's inode cannot be read)
vfs_mount_cover:
        push bx
        push cx
        push si
        push di
        mov cl, [vfs_node + file_t.kind]
        cmp cl, NODE_FAT_DIR
        je .look
        cmp cl, NODE_PFS_DIR
        jne .none
.look:  xor al, al                      ; AL = the slot
.slot:  call vfs_mount_slot
        cmp byte [bx + mount_t.used], 0
        je .next
        cmp [bx + mount_t.point + file_t.kind], cl
        jne .next
        mov di, [vfs_node + file_t.cluster]
        cmp [bx + mount_t.point + file_t.cluster], di
        jne .next
        cmp cl, NODE_PFS_DIR            ; a pfs directory is told by its volume too
        jne .covered
        mov ch, [vfs_node + file_t.mount]
        cmp [bx + mount_t.point + file_t.mount], ch
        je .covered
.next:  inc al
        cmp al, MOUNT_MAX
        jb .slot
.none:  clc
        jmp .done
.covered:
        STORAGE pfs_volume_of           ; SI = the volume of slot AL
        mov ax, PFS_ROOT_INO
        mov di, vfs_node
        STORAGE pfs_node
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; vfs_pfs_step: vfs_step in a pfs directory: the entry of that name, or, for ".." at a volume's root, the mount
; point's parent; at the root of "/" on a hard disk boot, "dev" and "tmp" are stepped to from the FAT's root as there.
;   in:  SI = the name, vfs_node = a pfs directory
;   out: CF clear; or CF set and AX = ENOENT or EIO
vfs_pfs_step:
        push bx
        push cx
        push si
        push di
        cmp word [vfs_node + file_t.cluster], PFS_ROOT_INO
        jne .look
        mov al, [vfs_node + file_t.mount]
        call vfs_mount_slot             ; BX = the slot
        call vfs_cwd_dots               ; AL = 2 for ".."
        cmp al, 2
        je .over
        call vfs_mount_is_root          ; the root of "/" itself? Its "dev" and "tmp" are the kernel's /dev and /tmp,
        jne .look                       ; as in the FAT's root
        mov di, vfs_name_dev
        call str_equal_nocase
        jnc .over
        mov di, ramfs_name_tmp
        call str_equal_nocase
        jc .look
.over:  push si
        lea si, [bx + mount_t.point]
        mov di, vfs_node
        mov cx, file_t_size
        rep movsb                       ; the mount point ...
        pop si
        call vfs_step                   ; ... and ".." from there, by its own file system
        jmp .done
.look:  mov bx, vfs_node
        STORAGE pfs_lookup              ; AX = the inode
        jc .done
        push ax
        mov al, [vfs_node + file_t.mount]
        STORAGE pfs_volume_of           ; SI = the volume
        pop ax
        mov di, vfs_node
        STORAGE pfs_node
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; vfs_keep_parent: remember vfs_node as the directory the walk's next name is in (vfs_parent).
;   in:  nothing
;   out: nothing
vfs_keep_parent:
        push cx
        push si
        push di
        mov si, vfs_node
        mov di, vfs_parent
        mov cx, file_t_size
        rep movsb
        pop di
        pop si
        pop cx
        ret

; vfs_resolve_link: walk a path as vfs_resolve does, but leave a symbolic link that is its last name unfollowed
; (for lstat and readlink).
;   in:  SI = the path
;   out: as vfs_resolve
vfs_resolve_link:
        mov byte [vfs_follow], 0
        jmp vfs_walk

; vfs_link_follow: the walk has stepped onto a symbolic link: go on through its target, unless it is the path's last
; name and is not to be followed. The path left becomes the target and then the rest, in vfs_link_path; the walk
; starts again from the root for an absolute target, else from the link's directory.
;   in:  SI = the rest of the path (at the "/" or the zero after the link's name); vfs_node = the link,
;        vfs_parent = its directory
;   out: CF clear and SI = the path to walk on (unchanged when the link is kept); or CF set and AX = ELOOP,
;        ENAMETOOLONG or EIO
vfs_link_follow:
        push bx
        push cx
        push di
        mov bx, si
.slash: cmp byte [bx], '/'              ; is there anything after the link but slashes?
        jne .rest
        inc bx
        jmp .slash
.rest:  cmp byte [bx], 0
        jne .follow
        cmp byte [vfs_follow], 0
        je .kept
.follow:
        inc byte [vfs_links]
        cmp byte [vfs_links], SYMLOOP_MAX
        ja .loop
        push si
        mov bx, vfs_node
        STORAGE pfs_link_target         ; AX:SI = the target, CX = its length
        jc .failed
        cmp cx, PATH_MAX
        ja .long
        mov di, vfs_link_tmp
        push ds
        mov ds, ax                      ; (in the block cache, or the kernel's tables)
        rep movsb                       ; the target ...
        pop ds
        pop si
.copy:  lodsb                           ; ... then the rest of the path, and its zero
        cmp di, vfs_link_tmp + PATH_MAX
        ja .too_long
        stosb
        test al, al
        jnz .copy
        mov si, vfs_link_tmp
        mov di, vfs_link_path
        mov cx, PATH_MAX
        call str_copy
        mov si, vfs_link_path
        cmp byte [si], '/'
        jne .relative
        call vfs_start                  ; the root
        jmp .kept
.relative:
        push si
        mov si, vfs_parent
        mov di, vfs_node
        mov cx, file_t_size
        rep movsb
        pop si
.kept:  clc
        jmp .done
.long:  pop si
.too_long:
        mov ax, ENAMETOOLONG
        stc
        jmp .done
.failed:
        pop si
        stc
        jmp .done
.loop:  mov ax, ELOOP
        stc
.done:  pop di
        pop cx
        pop bx
        ret

; vfs_mount_read: read(fd, buffer, count) on the kinds of open file this file adds: a pfs file reads from its
; position, up to its size, through the block cache; a pfs directory gives EISDIR; a pfs device inode gives EINVAL;
; the block devices /dev/fd0, /dev/fd1, /dev/hda and its partitions read the disk itself (dev_blk_read,
; kernel/fs/blk.inc).
;   in:  BX = the open file (a file_t), CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the end); or CF set and AX = EISDIR, EINVAL or EIO
vfs_mount_read:
        mov al, [bx + file_t.kind]
        cmp al, NODE_HD
        je .block
        cmp al, NODE_PFS_DIR
        jae .pfs
.block: jmp dev_blk_read                ; (NODE_FD0, NODE_FD1, NODE_HD: kernel/fs/blk.inc)
.pfs:   cmp al, NODE_PFS_FILE
        je .file
        cmp al, NODE_PFS_DIR
        mov ax, EISDIR
        je .error
        mov ax, EINVAL
.error: stc
        ret
.file:  mov di, cx                      ; DI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes read so far
.chunk: test dx, dx
        jz .ok
        push dx
        mov ax, [bx + file_t.pos]
        mov dx, [bx + file_t.pos + 2]
        STORAGE pfs_read_chunk          ; AX:SI = the bytes at the position, CX = how many
        pop dx
        jc .done
        jcxz .ok                        ; the end of the file
        cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push es
        mov es, ax                      ; the chunk is in the block cache (or the zeros of a hole)
        call copy_to_user_es
        pop es
        add di, cx
        add bp, cx
        sub dx, cx
        add [bx + file_t.pos], cx
        adc word [bx + file_t.pos + 2], 0
        jmp .chunk
.ok:    mov ax, bp
        clc
.done:  ret

; vfs_pfs_entry: the next used entry of an open pfs directory from its position, for vfs_next_entry; the position
; is not moved (vfs_entry_after says where the entry after it is).
;   in:  BX = the open directory
;   out: CF clear, AX = the inode, DL = d_type, SI = the name (zero-terminated) and vfs_entry_after set; or CF set
;        and AX = 0 at the end (or EIO)
vfs_pfs_entry:
        push cx
        push di
        xor ax, ax
        cmp word [bx + file_t.pos + 2], 0
        jne .end
        mov ax, [bx + file_t.pos]
.next:  STORAGE pfs_dir_entry           ; AX:DI = the entry (in the block cache), CX = the next one's position
        jc .done
        mov si, ax                      ; SI = the entry's selector
        mov ax, cx
        push es
        mov es, si
        cmp word [es:di + pfs_dirent_t.inode], 0
        pop es
        je .next
        mov [vfs_entry_after], cx
        push ds
        mov ds, si                      ; DS: the entry's, for a moment (the name is copied with MOVSB)
        mov dl, [di + pfs_dirent_t.type]
        mov cl, [di + pfs_dirent_t.namelen]
        xor ch, ch
        mov ax, [di + pfs_dirent_t.inode]
        lea si, [di + pfs_dirent_t.name]
        mov di, vfs_pfs_name            ; ES:DI: the kernel's
        rep movsb
        pop ds
        mov byte [di], 0
        push ax
        mov al, dl
        mov dl, DT_UNKNOWN
        cmp al, PFS_TYPES
        jae .typed
        push bx
        mov bx, vfs_pfs_dtypes
        xlatb
        pop bx
        mov dl, al
.typed: pop ax
        mov si, vfs_pfs_name
        clc
        jmp .done
.end:   stc
.done:  pop di
        pop cx
        ret

; vfs_pfs_stat: fill vfs_stat from a pfs node's inode (vfs_stat_to_user has zeroed it): the fields of
; vfs_pfs_stat_fields, the blocks (pfs counts 1 KB blocks, stat 512-byte ones), the inode's number, the device the
; volume is on, and a device inode's own number.
;   in:  BX = the node
;   out: CF clear; or CF set and AX = EIO
vfs_pfs_stat:
        push cx
        push dx
        push si
        push di
        push bp
        push ax
        STORAGE pfs_node_inode          ; SI = the volume, DI = the inode
        jc .error
        mov ax, [si + pfs_volume_t.rdev]
        mov [vfs_stat + stat_t.dev], ax
        mov ax, [bx + file_t.cluster]
        mov [vfs_stat + stat_t.ino], ax
        mov word [vfs_stat + stat_t.blksize], PFS_BLOCK_SIZE
        mov ax, [di + pfs_inode_t.blocks]
        mov dx, [di + pfs_inode_t.blocks + 2]
        shl ax, 1
        rcl dx, 1
        mov [vfs_stat + stat_t.blocks], ax
        mov [vfs_stat + stat_t.blocks + 2], dx
        mov ax, [di + pfs_inode_t.mode] ; a device: its number is in the first pointer
        and ax, S_IFMT
        cmp ax, S_IFCHR
        je .device
        cmp ax, S_IFBLK
        jne .fields
.device:
        mov ax, [di + pfs_inode_t.direct]
        mov [vfs_stat + stat_t.rdev], ax
.fields:
        mov bp, vfs_pfs_stat_fields
.field: mov al, [ds:bp]                ; DS: [bp] alone is in SS, the process area
        xor ah, ah
        mov si, di
        add si, ax                      ; from the inode
        mov al, [ds:bp + 1]
        push di
        mov di, vfs_stat
        add di, ax                      ; to struct stat
        mov cl, [ds:bp + 2]
        xor ch, ch
        rep movsb
        pop di
        add bp, 3
        cmp bp, vfs_pfs_stat_fields_end
        jb .field
        pop ax
        clc
        jmp .done
.error: add sp, 2
        stc
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        ret

; sys_mount: mount(source, target, type, flags, data): mount the pfs volume on a floppy drive's block device on a
; directory (this file's comment).
;   in:  BX = the source's path, CX = the target's path, DX = the type, SI = flags (MS_RDONLY); DI = data, not read
;   out: CF clear and AX = 0; or CF set and AX = ENODEV, ENOTBLK, ENOTDIR, EBUSY, EINVAL, EIO, ENOENT,
;        ENAMETOOLONG or EFAULT
sys_mount:
        push cx
        mov [vfs_mount_flags], si
        mov si, dx                      ; the type: "pfs" or nothing
        mov di, vfs_mount_type
        mov cx, MOUNT_TYPE_MAX + 1
        call copy_string_from_user
        jnc .typed
        cmp ax, ENAMETOOLONG
        jne .error_pop
        mov ax, ENODEV                  ; longer than any type there is
        jmp .error_pop
.typed: mov si, vfs_mount_type
        mov di, vfs_type_pfs
        mov cx, VFS_TYPE_PFS_SIZE
        repe cmpsb                      ; (the zero too)
        mov ax, ENODEV
        jne .error_pop
        call vfs_path_from_user         ; the source: a block device
        jc .error_pop
        call vfs_resolve
        jc .error_pop
        call blk_mount_source           ; AL = the drive, AH = the partition, CX = the number (kernel/fs/blk.inc)
        jc .error_pop
        mov [vfs_mount_drive], al
        mov [vfs_mount_part], ah
        mov [vfs_mount_rdev], cx
        pop bx                          ; the target: a directory that is no mount point yet
        call vfs_path_from_user
        jc .error
        call vfs_resolve
        jc .error
        call vfs_mount_target
        jc .error
        call vfs_mount_free             ; BL = a free slot
        jc .error
        mov al, [vfs_mount_drive]
        mov ah, [vfs_mount_part]
        mov cx, [vfs_mount_rdev]
        mov dx, [vfs_mount_flags]
        STORAGE pfs_mount               ; DX = how it was mounted
        jc .error
        call vfs_pfs_mounted            ; read-only when not asked: why, on the console (kernel/fs/vfs_pfs.inc)
        mov al, bl
        call vfs_mount_slot             ; BX = the slot
        mov byte [bx + mount_t.used], 1
        lea di, [bx + mount_t.point]
        mov si, vfs_node
        mov cx, file_t_size
        rep movsb
        mov si, vfs_path                ; (the target's path, still there)
        call vfs_cwd_join               ; vfs_cwd_new = it, from the root (it was walked: it fits)
        lea di, [bx + mount_t.path]
        mov si, vfs_cwd_new
        mov cx, MOUNT_PATH_SIZE - 1
        call str_copy
        xor ax, ax
        clc
        ret
.error_pop:
        pop cx
.error: stc
        ret

; vfs_mount_target: may a volume be mounted on vfs_node? It must be a directory, and not "/", /dev, or a volume's
; root (a directory with something mounted on it already reads as that).
;   in:  nothing (vfs_node)
;   out: CF clear; or CF set and AX = ENOTDIR or EBUSY
vfs_mount_target:
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_FAT_DIR
        je .fat
        cmp al, NODE_PFS_DIR
        je .pfs
        cmp al, NODE_DEV_DIR
        je .busy
        cmp al, NODE_RAM_DIR
        je .busy                        ; (/tmp: a directory, and covered by no mount)
        mov ax, ENOTDIR
        stc
        ret
.fat:   cmp word [vfs_node + file_t.cluster], 0
        je .busy                        ; the root
        clc
        ret
.pfs:   cmp word [vfs_node + file_t.cluster], PFS_ROOT_INO
        je .busy
        clc
        ret
.busy:  mov ax, EBUSY
        stc
        ret

; vfs_mount_free: a free slot of the mount table, when what is to be mounted overlaps no mounted volume: not the
; same drive, or two different partitions of the hard disk.
;   in:  nothing (vfs_mount_drive, vfs_mount_part)
;   out: CF clear and BL = the slot; or CF set and AX = EBUSY (it is mounted, or no slot is free)
vfs_mount_free:
        push cx
        push si
        mov cl, 0xFF                    ; CL = the free slot found (FFh: none yet)
        xor al, al
.slot:  call vfs_mount_slot
        cmp byte [bx + mount_t.used], 0
        jne .used
        cmp cl, 0xFF
        jne .next
        mov cl, al
        jmp .next
.used:  STORAGE pfs_volume_of           ; SI = its volume
        mov ah, [si + pfs_volume_t.disk + blockdev_t.drive]
        cmp ah, [vfs_mount_drive]
        jne .next
        mov ah, [si + pfs_volume_t.part]
        test ah, ah
        jz .busy                        ; it fills the drive
        cmp byte [vfs_mount_part], 0
        je .busy                        ; the new one would
        cmp ah, [vfs_mount_part]
        je .busy
.next:  inc al
        cmp al, MOUNT_MAX
        jb .slot
        cmp cl, 0xFF
        je .busy
        mov bl, cl
        clc
        jmp .done
.busy:  mov ax, EBUSY
        stc
.done:  pop si
        pop cx
        ret

; sys_umount: umount(target): unmount the volume whose root the target is.
;   in:  BX = the target's path
;   out: CF clear and AX = 0; or CF set and AX = EINVAL, EBUSY, or the errno of the path's walk
sys_umount:
        call vfs_path_from_user
        jc .done
        call vfs_resolve
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        jne .invalid
        cmp word [vfs_node + file_t.cluster], PFS_ROOT_INO
        jne .invalid
        mov al, [vfs_node + file_t.mount]
        call vfs_mount_slot
        call vfs_mount_is_root          ; "/" itself (vfs_root_hd) stays mounted: EBUSY, as Linux answers
        mov ax, EBUSY
        je .error
        mov al, [vfs_node + file_t.mount]
        call vfs_mount_busy
        jc .done
        STORAGE pfs_unmount             ; a read-write volume written and marked clean first
        jc .done
        call vfs_mount_slot
        mov byte [bx + mount_t.used], 0
        xor ax, ax
        clc
        ret
.invalid:
        mov ax, EINVAL
.error: stc
.done:  ret

; vfs_mount_is_root: is a slot's volume "/" itself, mounted on the FAT's root by vfs_root_hd?
;   in:  BX = the slot
;   out: ZF set when it is
vfs_mount_is_root:
        cmp byte [bx + mount_t.point + file_t.kind], NODE_FAT_DIR
        jne .done
        cmp word [bx + mount_t.point + file_t.cluster], 0
.done:  ret

; vfs_root_hd: the root of a kernel started from the hard disk (vfs_init): the pfs volume on /dev/hda1, mounted in
; slot 0 on the FAT's root (no FAT is mounted), so that every walk from "/" goes on in the volume's root
; (vfs_mount_cover, from vfs_start and vfs_step) and its "dev" and "tmp" are the kernel's (vfs_pfs_step). Mounted
; read-write when clean, else read-only with the console's reason (vfs_pfs_mounted), as mount does.
;   in:  nothing
;   out: CF clear; or CF set and AX = the errno of pfs_mount (ENXIO: no hard disk or no partition 1; EINVAL, EIO)
vfs_root_hd:
        mov di, vfs_node                ; the FAT's root, as vfs_start makes it: the mount point
        mov cx, file_t_size
        xor al, al
        rep stosb
        mov byte [vfs_node + file_t.kind], NODE_FAT_DIR
        mov ax, HD_DRIVE + 0x0100       ; AL = the drive, AH = partition 1
        xor bl, bl                      ; slot 0
        mov cx, HD_RDEV + 1             ; /dev/hda1's number
        xor dx, dx                      ; no flags: read-write when it can be
        STORAGE pfs_mount
        jc .done
        call vfs_pfs_mounted
        mov byte [vfs_mounts + mount_t.used], 1
        mov si, vfs_node
        mov di, vfs_mounts + mount_t.point
        mov cx, file_t_size
        rep movsb
        mov word [vfs_mounts + mount_t.path], '/'       ; "/" and its zero, for /dev/mounts
        clc
.done:  ret

; vfs_mount_busy: is a volume in use: a file of it open (the system's open files: kernel/fs/files.inc), the current
; directory on it in any process's view of the files, or a volume mounted on one of its directories? The running
; process's view is in proc_vfs; the others' wait in the process area (SEL_PROC, kernel/proc/proc.inc), each at its
; entry's ctx. Zombies have closed theirs.
;   in:  AL = its slot
;   out: CF clear when it is not; or CF set and AX = EBUSY
vfs_mount_busy:
        push bx
        push dx
        push si
        mov dl, al                      ; DL = the slot asked about
        mov bx, ofile_table
.file:  call vfs_mount_on               ; (a free entry's kind, NODE_FREE, is on no volume)
        jnc .busy
        add bx, file_t_size
        cmp bx, ofile_table_end
        jb .file
        mov bx, proc_vfs                ; the running process's view, in the kernel's data
        call vfs_mount_in_ctx
        jnc .busy
        mov si, proc_table              ; the others' views, in the process area
.proc:  cmp si, [proc_current]
        je .next_proc
        cmp byte [si + proc_t.state], PROC_FREE
        je .next_proc
        cmp byte [si + proc_t.state], PROC_ZOMBIE
        je .next_proc
        mov bx, [si + proc_t.ctx]
        push ds
        mov ax, SEL_PROC
        mov ds, ax
        call vfs_mount_in_ctx           ; reads only through BX: DS may be the process area
        pop ds
        jnc .busy
.next_proc:
        add si, proc_t_size
        cmp si, proc_table_end
        jb .proc
        xor al, al                      ; the mount points
.point: call vfs_mount_slot
        cmp byte [bx + mount_t.used], 0
        je .next
        add bx, mount_t.point
        call vfs_mount_on
        jnc .busy
.next:  inc al
        cmp al, MOUNT_MAX
        jb .point
        mov al, dl
        clc
        jmp .done
.busy:  mov ax, EBUSY
        stc
.done:  pop si
        pop dx
        pop bx
        ret

; vfs_mount_in_ctx: is a view's current directory on the volume of a slot?
;   in:  DS:BX = the vfs_ctx_t, DL = the slot
;   out: CF clear when it is; CF set when not
vfs_mount_in_ctx:
        push bx
        add bx, vfs_ctx_t.cwd_node
        call vfs_mount_on
        pop bx
        ret

; vfs_mount_on: is a node on the volume of a slot?
;   in:  BX = the node, DL = the slot
;   out: CF clear when it is; CF set when not
vfs_mount_on:
        cmp byte [bx + file_t.kind], NODE_PFS_DIR
        jb .no
        cmp byte [bx + file_t.kind], NODE_PFS_SPECIAL
        ja .no                          ; (the kinds after pfs's: /dev/ttyS0, /tmp)
        cmp [bx + file_t.mount], dl
        jne .no
        clc
        ret
.no:    stc
        ret

; sys_readlink: readlink(path, buffer, size): a symbolic link's target, cut to the buffer's size, no zero added.
;   in:  BX = the path, CX = the buffer, DX = its size
;   out: CF clear and AX = the bytes written; or CF set and AX = EINVAL (not a symbolic link, or a size of 0),
;        or the errno of the path's walk
sys_readlink:
        mov ax, EINVAL
        test dx, dx
        jz .error
        call vfs_path_from_user
        jc .done
        call vfs_resolve_link
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_PFS_LINK
        mov ax, EINVAL
        jne .error
        mov di, cx
        mov bx, vfs_node
        STORAGE pfs_link_target         ; AX:SI = the target, CX = its length
        jc .done
        cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push es
        mov es, ax
        call copy_to_user_es
        pop es
        mov ax, cx
        clc
        ret
.error: stc
.done:  ret

; sys_lstat: lstat(path, buffer): stat, but of a symbolic link itself when it is the path's last name.
;   in:  BX = the path, CX = a struct stat
;   out: CF clear and AX = 0; or CF set and AX = the errno of the path's walk (or EIO)
sys_lstat:
        call vfs_path_from_user
        jc .done
        call vfs_resolve_link
        jc .done
        mov bx, vfs_node
        jmp vfs_stat_to_user
.done:  ret
