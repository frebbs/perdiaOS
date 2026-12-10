; kernel/fs/vfs.inc: the virtual file system: paths, open files, and the file system calls.
;
; Job: one way into every kind of file. A path ("/etc/motd", "readme.txt", "/dev/tty") is walked a name at a time
; from the root, or, when it does not start with "/", from the current directory (kernel/fs/vfs_cwd.inc). Each name is looked up in the directory
; reached so far, by whichever file system that directory belongs to:
;   FAT (kernel/storage/fat.inc), the boot floppy, mounted at "/";
;   the device directory, mounted over "/dev" (the disk keeps an empty DEV directory there, as a UNIX disk keeps an
;   empty /dev for devfs to be mounted on). It holds the devices of kernel/fs/dev.inc's table: tty, the terminal;
;   rtc, the real-time clock; nvram, the CMOS memory; fd0 and fd1, the floppy drives as block devices;
;   /tmp (kernel/fs/ramfs.inc), a file system in memory, the one that can be written: mounted over "/tmp" as /dev is;
;   pfs volumes (kernel/storage/pfs.inc), mounted on directories by the mount system call: the mount table, and the pfs
;   side of each call below, are kernel/fs/vfs_mount.inc's. A walk that reaches a mounted-on directory goes on in
;   the volume's root, and ".." from that root goes back over the mount point. Symbolic links (pfs has them) are
;   followed on the way, at most SYMLOOP_MAX of them in one walk.
; Names in a FAT directory are matched ignoring case, against a file's long name and its 8.3 name (fat_lookup); a
; name may be up to NAME_MAX (255) characters and a path up to PATH_MAX (256), Linux's limits for a name and, cut to
; what fits here, for a path.
; What the walk ends at is a NODE: its kind, its first cluster, its size. open makes an OPEN FILE of a node (the
; node, a position and open's flags, in the system's table of open files: kernel/fs/files.inc) and returns a
; descriptor naming it; read, write, getdents and fstat then act on it by its kind.
;
; Each process has its own descriptors and current directory, a VFS CONTEXT (vfs_ctx_t); vfs_context points at the
; running process's (the scheduler brings it into the kernel's data at each switch: kernel/proc/proc.inc), so
; nothing here knows about processes. A file descriptor is a slot number in that context: the slot points at an open
; file, which fork, dup and dup2 share (kernel/fs/files.inc). Descriptors 0, 1 and 2 start open on the terminal
; (vfs_ctx_init). The floppy is read-only: opening a FAT file for writing gives -EROFS. Files of /tmp, and of a pfs
; volume mounted read-write (kernel/fs/vfs_pfs.inc), can be made (open with O_CREAT) and written; of the devices, the
; terminals, /dev/ttyS0, /dev/nvram and the hard disk (/dev/hda and its partitions: kernel/fs/blk.inc) can be written
; to.

FILES_MAX           equ 16              ; descriptors a process may have (decided 2026-12-07: the window server holds a
                                        ; master per terminal window); the open files are kernel/fs/files.inc's
%if NAME_MAX != FAT_LONG_MAX            ; (PATH_MAX and NAME_MAX, open's flags, stat_t and dirent_t: calls.inc)
%error "NAME_MAX must be FAT's longest name"
%endif
NODE_FREE           equ 0               ; the kinds of node (and of open file)
NODE_TTY            equ 1
NODE_FAT_FILE       equ 2
NODE_FAT_DIR        equ 3
NODE_DEV_DIR        equ 4
NODE_RTC            equ 5               ; the devices of kernel/fs/dev.inc
NODE_NVRAM          equ 6
NODE_PROCS          equ 7
NODE_FD0            equ 8               ; the floppy drives as block devices, /dev/fd0 and /dev/fd1 (dev.inc)
NODE_FD1            equ 9
NODE_PFS_DIR        equ 10              ; the nodes of a mounted pfs volume (kernel/fs/vfs_mount.inc): from here on
NODE_PFS_FILE       equ 11
NODE_PFS_LINK       equ 12              ; a symbolic link (a walk follows it; lstat and readlink see it)
NODE_PFS_SPECIAL    equ 13              ; a device, FIFO or socket inode: stat sees it, read does not
NODE_TTYS           equ 14              ; /dev/ttyS0, COM1 as raw bytes (kernel/fs/ttys.inc)
NODE_RAM_DIR        equ 15              ; /tmp (kernel/fs/ramfs.inc)
NODE_RAM_FILE       equ 16              ; a file of /tmp: file_t.cluster is its directory entry's number
NODE_WIN            equ 17              ; /dev/win, a graphical window (kernel/fs/win.inc): file_t.cluster its number
NODE_PTMX           equ 18              ; /dev/ptmx, a pseudo-terminal's master (kernel/fs/pty.inc): FILE_TTY_UNIT
NODE_FB             equ 19              ; /dev/fb0, the screen given to a program (kernel/fs/fb.inc)
TTY_RDEV            equ 0x0400          ; the terminals' device numbers: major 4, minor n for ttyn, as on Linux
CTTY_RDEV           equ 0x0500          ; /dev/tty, the controlling terminal: major 5, minor 0, as on Linux
FILE_TTY_UNIT       equ file_t.cluster  ; a terminal's node: its unit (kernel/tty.inc) in the cluster's low byte

; A node, and an open file (the same fields plus a position).
struc file_t
    .kind       resb 1
    .mount      resb 1                  ; pfs: the mount table's slot of its volume (kernel/fs/vfs_mount.inc)
    .cluster    resw 1                  ; the first cluster (FAT), 0 for the root directory; pfs: the inode
    .size       resd 1
    .pos        resd 1                  ; bytes into a file, or the next entry's number in a directory
    .wtime      resw 1                  ; FAT: the time and date last written,
    .wdate      resw 1
    .adate      resw 1                  ; and the date last read (0 when the node has none, as the root)
    .refs       resw 1                  ; an open file: the descriptors naming it (kernel/fs/files.inc)
    .flags      resw 1                  ;   open's flags it keeps: the access mode, O_APPEND
endstruc

; A process's view of the files (one per process, in its process table entry): its descriptors and its current
; directory (kernel/fs/vfs_cwd.inc), as a node and as text.
struc vfs_ctx_t
    .files      resw FILES_MAX              ; descriptor n: its open file (in ofile_table), or 0 when it is closed
    .cwd_node   resb file_t_size
    .cwd        resb PATH_MAX + 1
    .pad        resb 1                  ; an even size, so the process table's entries stay word-aligned
endstruc
; (struct linux_dirent and struct stat, dirent_t and stat_t, are in kernel/syscall/calls.inc: programs use them too.)

        SYSCALL SYS_open,     sys_open
        SYSCALL SYS_read,     sys_read
        SYSCALL SYS_write,    sys_write
        SYSCALL SYS_getdents, sys_getdents
        SYSCALL SYS_stat,     sys_stat
        SYSCALL SYS_fstat,    sys_fstat

        section .rodata
vfs_name_dev        db "dev", 0

        section .data
vfs_context         dw 0                ; the running process's vfs_ctx_t (set by the scheduler)

        section .bss
vfs_node            resb file_t_size    ; what vfs_resolve found
vfs_path            resb PATH_MAX + 1
vfs_component       resb NAME_MAX + 1
vfs_entry_after     resw 1              ; the directory position after the entry vfs_next_entry gave
vfs_buffer          resb SECTOR_SIZE    ; a block device's sector on its way to or from a program (blk.inc)
vfs_dirent          resb dirent_t_size + NAME_MAX + 2
vfs_stat            resb stat_t_size

        section .text

; vfs_init: mount the root: the boot floppy's FAT, or, for a kernel started from the hard disk (AL = 80h, as the
; loaders hand over: docs/BOOT.md), the pfs volume on /dev/hda1 (vfs_root_hd, kernel/fs/vfs_mount.inc).
;   in:  AL = the boot drive
;   out: CF clear; or CF set and AX = the errno of the failed mount
vfs_init:
        test al, al
        js vfs_root_hd                  ; 80h and up: a hard disk
        STORAGE fat_mount
        ret

; vfs_resolve: walk a path to its node, left in vfs_node: from the root, or from the current directory. Symbolic
; links on the way are followed, the last name's too (vfs_resolve_link, kernel/fs/vfs_mount.inc, keeps a last one).
;   in:  SI = the path (in the kernel, zero-terminated)
;   out: CF clear; or CF set and AX = ENOENT, ENOTDIR, ENAMETOOLONG, ELOOP or EIO
vfs_resolve:
        mov byte [vfs_follow], 1
; vfs_walk: vfs_resolve's walk; a symbolic link that is the path's last name is followed only when vfs_follow is set.
;   in:  SI = the path, vfs_follow
;   out: as vfs_resolve
vfs_walk:
        push bx
        push cx
        push si
        push di
        mov byte [vfs_links], 0
        call vfs_start                  ; the root or the current directory (kernel/fs/vfs_cwd.inc)
        jc .done
.next:  cmp byte [si], '/'
        jne .component
        inc si
        jmp .next
.component:
        cmp byte [si], 0
        je .end
        mov di, vfs_component           ; copy the name up to the next "/" or the end
        mov cx, NAME_MAX
.copy:  lodsb
        test al, al
        jz .copied
        cmp al, '/'
        je .copied
        jcxz .too_long
        stosb
        dec cx
        jmp .copy
.copied:
        dec si                          ; back onto the "/" or the zero
        mov byte [di], 0
        call vfs_keep_parent            ; the directory the name is in: where a relative link's target starts
        push si
        mov si, vfs_component
        call vfs_step
        pop si
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_PFS_LINK
        jne .next
        call vfs_link_follow            ; SI = the path left to walk, the link's target first (vfs_mount.inc)
        jc .done
        jmp .next
.too_long:
        mov ax, ENAMETOOLONG
        stc
        jmp .done
.end:   cmp byte [si - 1], '/'        ; the path ended after a "/": the node it names must be a directory
        jne .ok                         ; ("/etc/motd/" is ENOTDIR; the start node is a directory, so "" and "/" pass)
        call vfs_cwd_is_dir             ; (ENOTDIR and CF set when it is not)
        jmp .done
.ok:    clc
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; vfs_step: move vfs_node one name further: into the directory or onto the file of that name. A directory with a
; volume mounted on it becomes that volume's root (vfs_mount_cover).
;   in:  SI = the name (zero-terminated)
;   out: CF clear; or CF set and AX = ENOENT, ENOTDIR or EIO
vfs_step:
        push di
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_PFS_DIR            ; a directory of a mounted pfs volume (kernel/fs/vfs_mount.inc)
        jne .not_pfs
        call vfs_pfs_step
        jc .done
        jmp .ok
.not_pfs:
        cmp al, NODE_RAM_DIR
        jne .not_ram
        call ramfs_step                 ; a name in /tmp (kernel/fs/ramfs.inc)
        jnc .ok                         ; (its ".." is the FAT's root: covered when / is a pfs volume)
        jmp .done
.not_ram:
        cmp al, NODE_DEV_DIR
        je .dev
        cmp al, NODE_FAT_DIR
        jne .not_dir
        cmp word [vfs_node + file_t.cluster], 0
        jne .fat                        ; "dev" is special only in the root directory: the mount point
        mov di, vfs_name_dev
        call str_match_word
        jc .root_tmp
        mov byte [vfs_node + file_t.kind], NODE_DEV_DIR
        jmp .ok
.root_tmp:
        call ramfs_root_name            ; "tmp", the other mount point: /tmp
        jnc .ok
.root_fat:
        cmp byte [si], '.'              ; the root's "." and ".." are the root itself
        jne .fat
        cmp byte [si + 1], 0
        je .ok
        cmp byte [si + 1], '.'
        jne .fat
        cmp byte [si + 2], 0
        je .ok
.fat:   push bx
        mov bx, [vfs_node + file_t.cluster]
        STORAGE fat_lookup              ; by its long name or its 8.3 name
        pop bx
        jc .done
        mov ax, [fat_entry + FAT_DIRENT_CLUSTER]
        mov [vfs_node + file_t.cluster], ax
        mov ax, [fat_entry + FAT_DIRENT_SIZE]
        mov [vfs_node + file_t.size], ax
        mov ax, [fat_entry + FAT_DIRENT_SIZE + 2]
        mov [vfs_node + file_t.size + 2], ax
        mov ax, [fat_entry + FAT_DIRENT_WTIME]
        mov [vfs_node + file_t.wtime], ax
        mov ax, [fat_entry + FAT_DIRENT_WDATE]
        mov [vfs_node + file_t.wdate], ax
        mov ax, [fat_entry + FAT_DIRENT_ADATE]
        mov [vfs_node + file_t.adate], ax
        mov byte [vfs_node + file_t.kind], NODE_FAT_FILE
        test byte [fat_entry + FAT_DIRENT_ATTR], FAT_ATTR_DIRECTORY
        jz .ok
        mov byte [vfs_node + file_t.kind], NODE_FAT_DIR   ; (".." to the root has cluster 0: the root)
        jmp .ok
.dev:   call dev_lookup                 ; /dev holds dev.inc's devices; "." is /dev, ".." the root
        jc .dev_dots
        mov [vfs_node + file_t.kind], al
        mov [vfs_node + FILE_TTY_UNIT], ah      ; (a terminal's unit)
        jmp .ok
.dev_dots:
        cmp byte [si], '.'
        jne .enoent
        cmp byte [si + 1], 0
        je .ok
        cmp byte [si + 1], '.'
        jne .enoent
        cmp byte [si + 2], 0
        jne .enoent
        mov byte [vfs_node + file_t.kind], NODE_FAT_DIR
        mov word [vfs_node + file_t.cluster], 0
        jmp .ok
.enoent:
        mov ax, ENOENT
        stc
        jmp .done
.not_dir:
        mov ax, ENOTDIR
        stc
        jmp .done
.ok:    call vfs_mount_cover            ; CF clear, or set when the mounted root cannot be read
.done:  pop di
        ret

; vfs_path_from_user: copy a path from the calling program into vfs_path.
;   in:  BX = the path's offset in the caller's segment
;   out: CF clear and SI = vfs_path; or CF set and AX = ENAMETOOLONG
vfs_path_from_user:
        push cx
        push di
        mov si, bx
        mov di, vfs_path
        mov cx, PATH_MAX + 1
        call copy_string_from_user
        mov si, vfs_path
        pop di
        pop cx
        ret

; sys_open: open(path, flags).
;   in:  BX = the path, CX = the flags (O_RDONLY, O_WRONLY or O_RDWR in the low two bits)
;   out: CF clear and AX = the new descriptor (the lowest free one); or CF set and AX = ENOENT, ENOTDIR, EROFS,
;        EACCES, EISDIR, EMFILE, ENFILE, ENAMETOOLONG or EIO
sys_open:
        call vfs_path_from_user
        jc .done
        call vfs_resolve
        jnc .node
        call ramfs_open_missing         ; O_CREAT: a new file, in /tmp (kernel/fs/ramfs.inc)
        jc .done
.node:  call ramfs_open_flags           ; O_TRUNC
        call vfs_pfs_open               ; a pfs file for writing: a read-write volume; O_TRUNC (vfs_pfs.inc)
        jc .error
        test cx, O_ACCMODE
        jz .find                        ; read-only: any kind of node
        mov al, [vfs_node + file_t.kind]
        SND_NODE_NEAR al, .find         ; the sound devices (kernel/fs/snd.inc)
        cmp al, NODE_TTY
        je .find
        cmp al, NODE_TTYS
        je .find
        cmp al, NODE_WIN
        je .find
        cmp al, NODE_PTMX
        je .find
        cmp al, NODE_FB                 ; (and the devices numbered after it: the network's, kernel/fs/net.inc)
        jae .find
        cmp al, NODE_RAM_FILE
        je .find
        cmp al, NODE_PFS_FILE           ; (its volume is read-write: vfs_pfs_open)
        je .find
        cmp al, NODE_NVRAM
        je .find
        cmp al, NODE_RTC
        mov ax, EACCES                  ; the clock is set through stime, not written as a file
        je .error
        cmp byte [vfs_node + file_t.kind], NODE_PROCS
        je .error                       ; nor is the process list
        mov al, [vfs_node + file_t.kind]
        cmp al, NODE_FAT_DIR
        je .isdir
        cmp al, NODE_DEV_DIR
        je .isdir
        cmp al, NODE_PFS_DIR
        je .isdir
        cmp al, NODE_RAM_DIR
        je .isdir
        mov ax, EROFS                   ; the floppies are not written to (FAT, the block devices)
        jmp .error
.isdir: mov ax, EISDIR
        jmp .error
.find:  push cx                         ; a descriptor and an open file free, before a device is taken: from
        xor ax, ax                      ; here to vfs_install nothing sleeps, so they stay free
        call vfs_fd_free
        jc .full
        call ofile_free
.full:  pop cx
        jc .error
        push cx
        cmp byte [vfs_node + file_t.kind], NODE_TTYS
        jne .fbopen
        call ttys_open                  ; one process at a time: EBUSY
        jc .refused
.fbopen:
%ifndef PERDIA_TEXT_CONSOLE
        cmp byte [vfs_node + file_t.kind], NODE_FB
        jne .ptmx
        call fb_open                    ; one owner: EBUSY
        jc .refused
%endif
.ptmx:  cmp byte [vfs_node + file_t.kind], NODE_PTMX
        jne .take
        call pty_open                   ; a new pseudo-terminal: AL = its unit; or ENXIO
        jc .refused
        mov [vfs_node + FILE_TTY_UNIT], al
.take:  call snd_open                   ; a sound device: ENODEV without its hardware, EBUSY (kernel/fs/snd.inc)
        jc .refused
        call dev_open                   ; /dev/eth0, /dev/net, /dev/mouse: ENODEV, EBUSY (kernel/fs/dev.inc)
        jc .refused
        pop cx
        jmp vfs_install                 ; the open file, at position 0, and its descriptor (kernel/fs/files.inc)
.refused:
        pop cx
.error: stc
.done:  ret

; sys_read: read(fd, buffer, count): the terminal reads a line; a FAT or pfs file reads from its position, up to
; its size; the clock's devices give their content (kernel/fs/dev.inc).
;   in:  BX = the descriptor, CX = the buffer, DX = count
;   out: CF clear and AX = the bytes read (0 at the end); or CF set and AX = EBADF, EISDIR, EINVAL or EIO
sys_read:
        call vfs_file
        jc .done
        mov al, [bx + file_t.kind]
        cmp al, NODE_TTY
        jne .not_tty
        jmp tty_read
.not_tty:
        cmp al, NODE_PIPE
        jne .not_pipe
        jmp pipe_read                   ; a pipe's read end (kernel/fs/pipe.inc)
.not_pipe:
        call net_kind
        je net_node_read                ; /dev/eth0, /dev/net (kernel/fs/net.inc)
        cmp al, NODE_TTYS
        jne .not_ttys
        jmp ttys_read                   ; /dev/ttyS0 (kernel/fs/ttys.inc)
.not_ttys:
        SND_NODE al, snd_read           ; the sound devices (kernel/fs/snd.inc)
        cmp al, NODE_WIN
        jne .not_win
        jmp win_dev_read                ; /dev/win (kernel/fs/win.inc)
.not_win:
        cmp al, NODE_PTMX
        jne .not_master
        jmp pty_read                    ; a pseudo-terminal's master (kernel/fs/pty.inc)
.not_master:
%ifndef PERDIA_TEXT_CONSOLE
        cmp al, NODE_FB
        jne .not_fb
        jmp fb_read                     ; /dev/fb0's events (kernel/fs/fb.inc)
.not_fb:
%endif
        MOUSE_NODE al, mouse_read       ; /dev/mouse (kernel/fs/mouse.inc)
        cmp al, NODE_RAM_FILE
        jne .not_ram
        jmp ramfs_read                  ; a file of /tmp (kernel/fs/ramfs.inc)
.not_ram:
        cmp al, NODE_RAM_DIR
        je .dir
        cmp al, NODE_FAT_FILE
        je .fat
        cmp al, NODE_FD0
        jb .not_mounted
        jmp vfs_mount_read              ; pfs files, the block devices (kernel/fs/vfs_mount.inc)
.not_mounted:
        cmp al, NODE_RTC
        jb .dir
        jmp dev_read                    ; /dev/rtc, /dev/nvram (kernel/fs/dev.inc)
.dir:   mov ax, EISDIR
        stc
.done:  ret
.fat:   mov di, cx                      ; DI = where in the caller's buffer
        xor bp, bp                      ; BP = the bytes read so far
.chunk: mov ax, [bx + file_t.size]      ; left in the file = size - pos (a 16-bit count is enough per read)
        mov si, [bx + file_t.size + 2]
        sub ax, [bx + file_t.pos]
        sbb si, [bx + file_t.pos + 2]
        jb .ok                          ; (a position past the end: nothing)
        jnz .big
        cmp ax, dx
        jb .have_left
.big:   mov ax, dx
.have_left:
        test ax, ax
        jz .ok
        push dx
        push ax                         ; what this read may still take from the file
        push bx
        mov ax, [bx + file_t.pos]
        mov dx, [bx + file_t.pos + 2]
        mov bx, [bx + file_t.cluster]
        STORAGE fat_read_chunk          ; AX:SI = the bytes at the position (in the block cache), CX = how many
        pop bx
        pop dx                          ; DX = what this read may still take
        jc .failed
        cmp cx, dx
        jbe .sized
        mov cx, dx
.sized: pop dx
        jcxz .ok                        ; the chain ended before the size said
        push es
        mov es, ax                      ; from the block cache straight to the caller's buffer
        call copy_to_user_es
        pop es
        add di, cx
        add bp, cx
        sub dx, cx
        add [bx + file_t.pos], cx
        adc word [bx + file_t.pos + 2], 0
        test dx, dx
        jnz .chunk
.ok:    mov ax, bp
        clc
        ret
.failed:
        pop dx                          ; (CF kept: AX = EIO)
        ret

; sys_write: write(fd, buffer, count) on the kinds of file that can be written (this file's header).
;   in:  BX = the descriptor, CX = the buffer, DX = count
;   out: CF clear and AX = the bytes written; or CF set and AX = EBADF
sys_write:
        call vfs_file
        jc .done
        mov al, [bx + file_t.kind]
        cmp al, NODE_PIPE
        jne .not_pipe
        jmp pipe_write                  ; a pipe's write end (kernel/fs/pipe.inc)
.not_pipe:
        call net_kind
        je net_node_write               ; /dev/eth0, /dev/net (kernel/fs/net.inc)
        cmp al, NODE_TTYS
        jne .not_ttys
        jmp ttys_write
.not_ttys:
        SND_NODE al, snd_write          ; the sound devices (kernel/fs/snd.inc)
        cmp al, NODE_WIN
        jne .not_win
        jmp win_dev_write
.not_win:
        cmp al, NODE_PTMX
        jne .not_master
        jmp pty_write                   ; a pseudo-terminal's master (kernel/fs/pty.inc)
.not_master:
        cmp al, NODE_RAM_FILE
        jne .not_ram
        jmp ramfs_write
.not_ram:
        cmp al, NODE_PFS_FILE
        jne .not_pfs
        jmp vfs_pfs_write               ; a file of a pfs volume (kernel/fs/vfs_pfs.inc)
.not_pfs:
        cmp al, NODE_NVRAM
        jne .tty
        jmp dev_write
.tty:   cmp byte [bx + file_t.kind], NODE_HD
        jne .not_hd
        jmp dev_blk_write               ; /dev/hda and its partitions (kernel/fs/blk.inc)
.not_hd:
        cmp byte [bx + file_t.kind], NODE_TTY
        jne .badf
        jmp tty_write
.badf:  mov ax, EBADF
        stc
.done:  ret

; sys_getdents: getdents(fd, buffer, count): as many directory entries as fit, as struct linux_dirent records.
;   in:  BX = the descriptor of an open directory, CX = the buffer, DX = its size
;   out: CF clear and AX = the bytes filled (0 at the end); or CF set and AX = EBADF, ENOTDIR, EINVAL or EIO
sys_getdents:
        call vfs_file
        jc .done
        mov al, [bx + file_t.kind]
        cmp al, NODE_FAT_DIR
        je .start
        cmp al, NODE_DEV_DIR
        je .start
        cmp al, NODE_PFS_DIR
        je .start
        cmp al, NODE_RAM_DIR
        je .start
        mov ax, ENOTDIR
        stc
.done:  ret
.start: mov di, cx                      ; DI = where the next record goes, in the caller's buffer
        xor bp, bp                      ; BP = the bytes filled
.entry: call vfs_next_entry             ; vfs_dirent, CX = its length; CF set at the end
        jc .end
        cmp cx, dx
        ja .full
        mov si, vfs_dirent
        call copy_to_user
        add di, cx
        add bp, cx
        sub dx, cx
        mov ax, [vfs_entry_after]       ; this entry is given out
        mov [bx + file_t.pos], ax
        mov word [bx + file_t.pos + 2], 0
        jmp .entry
.full:  test bp, bp
        jnz .end_ok
        mov ax, EINVAL                  ; not even one record fits
        stc
        ret
.end:   test ax, ax
        jz .end_ok
        stc                             ; EIO
        ret
.end_ok:
        mov ax, bp
        clc
        ret

; vfs_next_entry: the directory entry at or after an open directory's position, as a linux_dirent record in
; vfs_dirent, named by its long name when it has one. The position is not moved: the caller moves it to
; vfs_entry_after once the record is given out, so a record that does not fit is given by the next call, long name
; and all (its pieces come before it on the disk).
;   in:  BX = the open directory's file_t
;   out: CF clear, CX = the record's length and vfs_entry_after = the position after it; or CF set and AX = 0 at
;        the end (or EIO)
vfs_next_entry:
        push dx
        push si
        push di
        cmp byte [bx + file_t.kind], NODE_DEV_DIR
        je .dev
        cmp byte [bx + file_t.kind], NODE_RAM_DIR
        jne .not_ram
        call ramfs_entry                ; AX = the inode, DL = d_type, SI = the name (kernel/fs/ramfs.inc)
        jc .end
        jmp .copy
.not_ram:
        cmp byte [bx + file_t.kind], NODE_PFS_DIR
        jne .fat
        call vfs_pfs_entry              ; AX = the inode, DL = d_type, SI = the name (kernel/fs/vfs_mount.inc)
        jc .done
        jmp .copy
.fat:   push bx
        mov ax, [bx + file_t.pos]
        mov bx, [bx + file_t.cluster]
        STORAGE fat_dir_scan            ; AX = the entry's number, SI = the entry, fat_name = its name
        pop bx
        jc .done
        inc ax
        mov [vfs_entry_after], ax
        mov ax, [si + FAT_DIRENT_CLUSTER]
        mov dl, DT_REG
        test byte [si + FAT_DIRENT_ATTR], FAT_ATTR_DIRECTORY
        jz .named
        mov dl, DT_DIR
.named: mov si, fat_name
        jmp .copy
.dev:   mov ax, [bx + file_t.pos]       ; /dev's entries: dev.inc's table, in order
        inc ax
        mov [vfs_entry_after], ax
        dec ax
        call dev_entry                  ; SI = the name, AX = the device number, DL = d_type
        jc .end
.copy:  mov di, vfs_dirent + dirent_t.name  ; AX = the inode number, DL = d_type, SI = the name
        mov cx, NAME_MAX
        call str_copy                   ; CX = the name's length
        test ax, ax
        jnz .ino
        inc ax                          ; an empty file has cluster 0: number it 1 rather than 0
.ino:   mov [vfs_dirent + dirent_t.ino], ax
        mov word [vfs_dirent + dirent_t.ino + 2], 0
        mov ax, [vfs_entry_after]       ; d_off: the position after this entry
        mov [vfs_dirent + dirent_t.off], ax
        mov word [vfs_dirent + dirent_t.off + 2], 0
        add cx, dirent_t.name + 2       ; the name's zero and d_type
        inc cx
        and cx, ~1                      ; records are an even number of bytes
        mov [vfs_dirent + dirent_t.reclen], cx
        mov di, vfs_dirent
        add di, cx
        mov [di - 1], dl                ; d_type, in the record's last byte
        clc
        jmp .done
.end:   xor ax, ax
        stc
.done:  pop di
        pop si
        pop dx
        ret

; sys_stat: stat(path, buffer).
;   in:  BX = the path, CX = a struct stat
;   out: CF clear and AX = 0; or CF set and AX = the errno of the path's walk
sys_stat:
        call vfs_path_from_user
        jc .done
        call vfs_resolve
        jc .done
        mov bx, vfs_node
        jmp vfs_stat_to_user
.done:  ret

; sys_fstat: fstat(fd, buffer).
;   in:  BX = the descriptor, CX = a struct stat
;   out: CF clear and AX = 0; or CF set and AX = EBADF
sys_fstat:
        call vfs_file
        jc .done
        jmp vfs_stat_to_user
.done:  ret

; vfs_stat_times: a FAT node's times, into vfs_stat: st_mtime from the date and time last written; st_ctime (the
; last change to the file or its entry) the same, as FAT keeps nothing closer; st_atime from the date last read, at
; midnight, as FAT keeps no time for it.
;   in:  BX = the node (a file_t)
;   out: nothing
vfs_stat_times:
        push ax
        push cx
        push dx
        mov ax, [bx + file_t.wdate]
        mov cx, [bx + file_t.wtime]
        STORAGE fat_unix_time
        mov [vfs_stat + stat_t.mtime], ax
        mov [vfs_stat + stat_t.mtime + 2], dx
        mov [vfs_stat + stat_t.ctime], ax
        mov [vfs_stat + stat_t.ctime + 2], dx
        mov ax, [bx + file_t.adate]
        xor cx, cx
        STORAGE fat_unix_time
        mov [vfs_stat + stat_t.atime], ax
        mov [vfs_stat + stat_t.atime + 2], dx
        pop dx
        pop cx
        pop ax
        ret

; vfs_stat_to_user: fill a struct stat from a node and copy it to the caller.
;   in:  BX = the node (a file_t), CX = the struct's offset in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = EIO (a pfs inode that cannot be read)
vfs_stat_to_user:
        push cx
        mov di, vfs_stat
        mov cx, stat_t_size
        xor al, al
        rep stosb
        mov word [vfs_stat + stat_t.nlink], 1
        mov word [vfs_stat + stat_t.blksize], SECTOR_SIZE
        mov al, [bx + file_t.kind]
        cmp al, NODE_WIN
        jae .not_pfs                    ; (a device, as every kind from here on: dev_stat)
        cmp al, NODE_RAM_DIR
        jb .not_ram
        call ramfs_stat                 ; /tmp and its files (kernel/fs/ramfs.inc)
        jmp .copy
.not_ram:
        cmp al, NODE_TTYS
        je .not_pfs                     ; (a device: dev_stat)
        cmp al, NODE_PFS_DIR
        jb .not_pfs
        call vfs_pfs_stat               ; a pfs node: its inode's fields (kernel/fs/vfs_mount.inc)
        jnc .copy
        pop cx
        ret
.not_pfs:
        mov ah, [bx + FILE_TTY_UNIT]
        call dev_stat                   ; a device: AX = its mode, DX = its number
        jnc .device
        mov ax, [bx + file_t.cluster]
        mov [vfs_stat + stat_t.ino], ax
        call vfs_stat_times
        cmp byte [bx + file_t.kind], NODE_FAT_FILE
        je .file
        mov word [vfs_stat + stat_t.mode], S_IFDIR | 0o755
        jmp .copy
.device:
        mov [vfs_stat + stat_t.mode], ax
        mov [vfs_stat + stat_t.rdev], dx
        mov [vfs_stat + stat_t.ino], dx
        jmp .copy
.file:  mov word [vfs_stat + stat_t.mode], S_IFREG | 0o644
        mov ax, [bx + file_t.size]
        mov dx, [bx + file_t.size + 2]
        mov [vfs_stat + stat_t.size], ax
        mov [vfs_stat + stat_t.size + 2], dx
        add ax, SECTOR_SIZE - 1         ; blocks of 512 bytes, rounded up
        adc dx, 0
        push bx
        mov bx, SECTOR_SIZE
        call math_div32
        pop bx
        mov [vfs_stat + stat_t.blocks], ax
        mov [vfs_stat + stat_t.blocks + 2], dx
.copy:  pop di
        mov si, vfs_stat
        mov cx, stat_t_size
        call copy_to_user
        xor ax, ax
        clc
        ret
