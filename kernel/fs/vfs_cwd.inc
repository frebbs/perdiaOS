; kernel/fs/vfs_cwd.inc: the current directory: where a relative path starts, and chdir and getcwd.
;
; Job: give paths that do not start with "/" a place to start from, as UNIX does. "motd" in /etc means /etc/motd,
; "../readme.txt" there means /readme.txt. The VFS (kernel/fs/vfs.inc) walks a path a name at a time from a starting
; NODE; vfs_start picks it: the root for "/...", else the current directory's node (the context's cwd_node). The
; names "." and ".." need nothing here: every FAT directory but the root holds entries of those names (the
; directory itself and its parent), and vfs_step treats the root's and /dev's own.
;
; The current directory is also kept as TEXT, the absolute path getcwd returns ("/etc"). chdir works it out from
; the old one and the path given, a name at a time: "/" starts again from the root, "." changes nothing, ".." drops
; the last name, any other name is added. Decided 2026-12-07: the text is kept LOGICALLY, as a shell's $PWD is: "cd"
; through a symbolic link to a directory (on a pfs volume) keeps the link's name, and ".." in the text drops it,
; where the walk, which follows each ".." entry, would reach the target's parent.
; Decided 2026-12-10 (it was 2026-12-07: the names as typed, "cd ETC" giving "/ETC"): when the walk followed no
; symbolic link, the text is worked out from the directory itself instead, as UNIX's getcwd once did (vfs_cwd_rebuild):
; from the directory up to the root, each one's name is found in its parent's entries (".." gives the parent), so
; each name is spelled as its directory entry spells it ("cd ETC" gives "/etc"), and a volume's root is named by its
; mount point. FCHDIR(fd) (133) makes an open directory the current one, its text worked out the same way: an open
; file keeps its node, not its path.
;
; Each process has its own current directory, in its VFS context (vfs_ctx_t, kernel/fs/vfs.inc: vfs_context points
; at the running process's); fork copies the parent's, so a child starts where its parent was.

        SYSCALL SYS_chdir,  sys_chdir
        SYSCALL SYS_fchdir, sys_fchdir
        SYSCALL SYS_getcwd, sys_getcwd

        section .rodata
vfs_dot_dot         db "..", 0

        section .bss
vfs_cwd_new         resb PATH_MAX + 1   ; chdir's result, until the walk has succeeded
vfs_cwd_keep        resb file_t_size    ; the directory chdir goes to, while vfs_cwd_rebuild walks up from it
vfs_cwd_dir         resb file_t_size    ; a parent, as an open directory whose entries vfs_cwd_rebuild reads

        section .text

; vfs_cwd_init: a new view's current directory: the root.
;   in:  BX = the vfs_ctx_t (zeroed)
;   out: nothing
vfs_cwd_init:
        mov word [bx + vfs_ctx_t.cwd], '/'      ; "/" and its zero
        mov byte [bx + vfs_ctx_t.cwd_node + file_t.kind], NODE_FAT_DIR  ; FAT's root: cluster 0
        ret

; vfs_start: put in vfs_node where a path's walk starts: the root for a path starting with "/", the current
; directory for any other. An empty path names nothing, as on Linux. A node with a volume mounted on it is that
; volume's root (the FAT's root, when / is the hard disk's pfs volume: kernel/fs/vfs_mount.inc, vfs_root_hd).
;   in:  SI = the path
;   out: CF clear; or CF set and AX = ENOENT for an empty path, or EIO (the volume's root cannot be read)
vfs_start:
        push cx
        push si
        push di
        cmp byte [si], 0
        je .empty
        mov di, vfs_node
        mov cx, file_t_size
        cmp byte [si], '/'
        je .root
        mov si, [vfs_context]
        add si, vfs_ctx_t.cwd_node
        rep movsb
        jmp .ok
.root:  xor al, al
        rep stosb
        mov byte [vfs_node + file_t.kind], NODE_FAT_DIR
.ok:    call vfs_mount_cover            ; the FAT's root is a pfs volume's on a hard disk boot (vfs_root_hd)
        jmp .done
.empty: mov ax, ENOENT
        stc
.done:  pop di
        pop si
        pop cx
        ret

; sys_chdir: chdir(path): make a directory the current one.
;   in:  BX = the path
;   out: CF clear and AX = 0; or CF set and AX = ENOENT, ENOTDIR, ENAMETOOLONG or EIO
sys_chdir:
        call vfs_path_from_user         ; SI = vfs_path
        jc .done
        call vfs_resolve
        jc .done
        call vfs_cwd_is_dir
        jc .done
        cmp byte [vfs_links], 0
        jne .logical
        call vfs_cwd_rebuild            ; no link on the way: the names as their entries spell them
        jmp .text
.logical:
        call vfs_cwd_join               ; through a link: the path as given (the file's header)
.text:  jc .done
        jmp vfs_cwd_set
.done:  ret

; sys_fchdir: fchdir(fd): make an open directory the current one.
;   in:  BX = the descriptor
;   out: CF clear and AX = 0; or CF set and AX = EBADF, ENOTDIR, ENAMETOOLONG, ENOENT or EIO
sys_fchdir:
        call vfs_file                   ; BX = the open file: its node
        jc .done
        mov si, bx
        mov di, vfs_node
        mov cx, file_t_size
        rep movsb
        call vfs_cwd_is_dir
        jc .done
        call vfs_cwd_rebuild
        jc .done
        jmp vfs_cwd_set
.done:  ret

; vfs_cwd_is_dir: is vfs_node a directory?
;   in:  nothing (vfs_node)
;   out: CF clear when it is; or CF set and AX = ENOTDIR
vfs_cwd_is_dir:
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_FAT_DIR
        je .dir
        cmp al, NODE_DEV_DIR
        je .dir
        cmp al, NODE_PFS_DIR
        je .dir
        cmp al, NODE_RAM_DIR
        je .dir
        mov ax, ENOTDIR
        stc
        ret
.dir:   clc
        ret

; vfs_cwd_set: the current directory becomes vfs_node, its text vfs_cwd_new.
;   in:  nothing
;   out: CF clear and AX = 0
vfs_cwd_set:
        mov si, vfs_cwd_new
        mov di, [vfs_context]
        add di, vfs_ctx_t.cwd
        mov cx, PATH_MAX
        call str_copy
        mov si, vfs_node
        mov di, [vfs_context]
        add di, vfs_ctx_t.cwd_node
        mov cx, file_t_size
        rep movsb
        mov word [di - file_t_size + file_t.pos], 0     ; (an open directory's position is not the node's)
        mov word [di - file_t_size + file_t.pos + 2], 0
        xor ax, ax
        clc
        ret

; vfs_cwd_rebuild: a directory's absolute path, worked out from the directory itself (the file's header), into
; vfs_cwd_new: built from its end, a name at a time, up to the root. vfs_node is left as it was.
;   in:  nothing (vfs_node = the directory)
;   out: CF clear; or CF set and AX = ENAMETOOLONG, ENOENT (a directory not in its parent) or the walk's errno
vfs_cwd_rebuild:
        push bx
        push cx
        push dx
        push si
        push di
        mov si, vfs_node
        mov di, vfs_cwd_keep
        mov cx, file_t_size
        rep movsb
        mov di, vfs_cwd_new + PATH_MAX  ; DI = where the text built so far starts
        mov byte [di], 0
.up:    mov al, [vfs_node + file_t.kind]
        mov dx, [vfs_node + file_t.cluster]
        cmp al, NODE_FAT_DIR
        jne .not_root
        test dx, dx
        jz .root
.not_root:
        mov si, vfs_name_dev            ; /dev and /tmp: names of the root
        cmp al, NODE_DEV_DIR
        je .last
        mov si, ramfs_name_tmp
        cmp al, NODE_RAM_DIR
        je .last
        cmp al, NODE_PFS_DIR
        jne .parent
        cmp dx, PFS_ROOT_INO
        jne .parent
        mov al, [vfs_node + file_t.mount]       ; a volume's root: named by its mount point
        call vfs_mount_slot             ; BX = the slot
        lea si, [bx + mount_t.point]
        push di
        mov di, vfs_node
        mov cx, file_t_size
        rep movsb
        pop di
        jmp .up
.parent:
        mov si, vfs_dot_dot             ; DX = the directory's number, its cluster or inode
        call vfs_step                   ; vfs_node = its parent
        jc .done
        push di
        mov si, vfs_node
        mov di, vfs_cwd_dir
        mov cx, file_t_size
        rep movsb
        mov word [di - file_t_size + file_t.pos], 0     ; (an fchdir'd directory brings its open file's position)
        mov word [di - file_t_size + file_t.pos + 2], 0
        pop di
        mov bx, vfs_cwd_dir             ; (at its first entry: the node's position is 0)
.entry: call vfs_next_entry             ; vfs_dirent
        jnc .look
        test ax, ax
        jnz .failed                     ; EIO
        mov ax, ENOENT
        jmp .failed
.look:  mov ax, [vfs_entry_after]
        mov [bx + file_t.pos], ax
        cmp [vfs_dirent + dirent_t.ino], dx
        jne .entry                      ; ("." and ".." have the parent's and its parent's numbers)
        mov si, vfs_dirent + dirent_t.name
        call .prepend
        jc .failed
        jmp .up
.last:  call .prepend
        jc .failed
.root:  cmp byte [di], 0
        jne .move
        dec di                          ; the root itself: "/"
        mov byte [di], '/'
.move:  mov si, di
        mov di, vfs_cwd_new
        mov cx, PATH_MAX
        call str_copy
        clc
.done:  pushf
        push ax
        mov si, vfs_cwd_keep
        mov di, vfs_node
        mov cx, file_t_size
        rep movsb
        pop ax
        popf
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
.failed:
        stc
        jmp .done
.prepend:                               ; "/" and the name at SI before DI, if there is room
        call str_len                    ; CX = its length
        mov ax, di
        sub ax, cx
        dec ax
        cmp ax, vfs_cwd_new
        jb .long
        mov di, ax
        push di
        mov byte [di], '/'
        inc di
        rep movsb
        pop di
        clc
        ret
.long:  mov ax, ENAMETOOLONG
        stc
        ret

; vfs_cwd_join: the absolute path, as text, of a path taken from the current directory: into vfs_cwd_new.
;   in:  SI = the path (it has been walked, so its names are no longer than NAME_MAX)
;   out: CF clear; or CF set and AX = ENAMETOOLONG when the result would pass PATH_MAX
vfs_cwd_join:
        push cx
        push si
        push di
        mov di, vfs_cwd_new
        cmp byte [si], '/'
        jne .relative
        mov word [di], '/'              ; from the root: "/"
        inc di                          ; DI = the zero at the end, always
        jmp .next
.relative:
        push si
        mov si, [vfs_context]
        add si, vfs_ctx_t.cwd
        mov cx, PATH_MAX
        call str_copy                   ; CX = its length
        pop si
        add di, cx
.next:  cmp byte [si], '/'
        jne .name
        inc si
        jmp .next
.name:  cmp byte [si], 0
        je .ok
        call vfs_cwd_dots               ; AL = how many dots the name is (0: a real name)
        cmp al, 1
        je .skip                        ; "."
        cmp al, 2
        je .up                          ; ".."
        cmp di, vfs_cwd_new + 1
        je .copy                        ; at the root, "/" is already there
        mov al, '/'
        call .store
        jc .done
.copy:  lodsb
        cmp al, '/'
        je .named
        test al, al
        jz .named
        call .store
        jc .done
        jmp .copy
.named: dec si                          ; back onto the "/" or the zero
        mov byte [di], 0
        jmp .next
.skip:  add si, 1
        jmp .next
.up:    add si, 2
        cmp di, vfs_cwd_new + 1
        je .next                        ; the root's parent is the root
.back:  dec di
        cmp byte [di], '/'
        jne .back
        cmp di, vfs_cwd_new
        jne .cut
        inc di                          ; the last name was at the root: keep the "/"
.cut:   mov byte [di], 0
        jmp .next
.ok:    mov byte [di], 0
        clc
.done:  pop di
        pop si
        pop cx
        ret
.store:                                 ; AL to the end of the path, if there is room
        cmp di, vfs_cwd_new + PATH_MAX
        jae .long
        stosb
        clc
        ret
.long:  mov ax, ENAMETOOLONG
        stc
        ret

; vfs_cwd_dots: is the name at SI "." or ".."?
;   in:  SI = a name, ending at "/" or a zero
;   out: AL = 1 for ".", 2 for "..", 0 for any other name
vfs_cwd_dots:
        xor al, al
        cmp byte [si], '.'
        jne .done
        mov al, 1
        cmp byte [si + 1], '/'
        je .done
        cmp byte [si + 1], 0
        je .done
        mov al, 2
        cmp byte [si + 1], '.'
        jne .other
        cmp byte [si + 2], '/'
        je .done
        cmp byte [si + 2], 0
        je .done
.other: xor al, al
.done:  ret

; sys_getcwd: getcwd(buffer, size): the current directory's absolute path. As Linux's system call, it returns the
; length with the zero (the C library's getcwd returns the buffer).
;   in:  BX = the buffer, CX = its size
;   out: CF clear and AX = the bytes written, the zero included; or CF set and AX = ERANGE when they do not fit
sys_getcwd:
        mov dx, cx
        mov si, [vfs_context]
        add si, vfs_ctx_t.cwd
        call str_len                    ; CX = the length
        inc cx
        cmp dx, cx
        jb .range
        mov di, bx
        call copy_to_user
        mov ax, cx
        clc
        ret
.range: mov ax, ERANGE
        stc
        ret
