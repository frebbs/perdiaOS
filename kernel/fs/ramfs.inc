; kernel/fs/ramfs.inc: /tmp, a small file system in memory, the one place perdiaOS can write files today.
;
; Job: give programs somewhere to write. The boot floppy (FAT12) and pfs volumes are read-only in the kernel, so a file
; received over the serial link (/bin/rx, docs/LINK.md) or made by a program goes to /tmp. Decided 2026-12-07: a RAM
; disk, as UNIX's tmpfs and DOS's RAMDRIVE.SYS are, rather than writing FAT12: it is much smaller (no FAT to update,
; no directory sectors, no ordering of writes that a power cut could catch half done), it is useful in its own right,
; and a disk file system can be made writable later without changing the programs. Like any tmpfs, it is empty at
; each boot.
;
; LAYOUT. The files' bytes are in ONE MEMORY SLOT of 64 KB (kernel/proc/mem.inc), taken from the memory for
; programs the first time a file is made (so a machine that never uses /tmp loses nothing) and kept from then on.
; Its descriptor in the GDT is SEL_RAMFS (kernel/pm/gdt.inc). The slot is cut into RAMFS_BLOCKS blocks of RAMFS_BLOCK
; bytes; block n is at offset n * RAMFS_BLOCK. Which block follows which is a table in the kernel's .bss, one byte a
; block (ramfs_next), as FAT chains its clusters: a block's entry is the next block of its file, RAMFS_END for a
; file's last block, RAMFS_FREE for a free one. The directory is flat (no subdirectories) and in the kernel's .bss
; too: RAMFS_FILES entries (ramfs_entry_t) of a name (at most RAMFS_NAME_MAX characters, matched ignoring case as
; FAT's are), a size and a first block. Every file is shown as rw-r--r-- and /tmp as rwxrwxrwt.
; At most 64 KB for all the files together (a file's size is 16 bits: at most 65 535 bytes) and RAMFS_FILES files.
;
; THE VFS (kernel/fs/vfs.inc) sends here: the name "tmp" in the root (ramfs_root_name; the disk keeps an empty TMP
; directory there, as it keeps DEV); a name looked up in /tmp (ramfs_step); open with O_CREAT of a name that is not
; there (ramfs_open_missing) and with O_TRUNC (ramfs_open_flags); read, write, getdents and stat of /tmp's nodes.
; An open file's node keeps its entry's number in file_t.cluster; its size is read from the entry each time, so a
; file being written can be read through another descriptor. A write to an open file with O_APPEND goes to the end;
; lseek (kernel/fs/files.inc) may put the position past the end, and a write there leaves zeros between: every block
; is zeroed when it is taken. A file's time (st_mtime, and st_atime and st_ctime with it) is the clock's when it was
; made or last written (kernel/syscall/sys_clock.inc).
; UNLINK(path) (10) and RENAME(old, new) (38), and the freeing of a file unlinked while open, are in
; kernel/fs/ramfs_names.inc.

RAMFS_BLOCK         equ 512
RAMFS_BLOCK_SHIFT   equ 9               ; RAMFS_BLOCK = 1 << RAMFS_BLOCK_SHIFT
RAMFS_BLOCKS        equ 128             ; 64 KB of blocks: one memory slot
RAMFS_FILES         equ 16
RAMFS_NAME_MAX      equ 23
RAMFS_UNUSED        equ 0               ; ramfs_entry_t.used: a free entry,
RAMFS_USED          equ 1               ;   a file,
RAMFS_UNLINKED      equ 2               ;   a file unlinked while open: freed at its last close
RAMFS_FREE          equ 0xFE            ; ramfs_next: a free block
RAMFS_END           equ 0xFF            ;   the last block of a file (and an empty file's first)
RAMFS_SIZE_MAX      equ 0xFFFF          ; a file's largest size
RAMFS_DIR_MODE      equ S_IFDIR | 0o1777    ; anyone may make files in it (the sticky bit, as on UNIX's /tmp)
RAMFS_FILE_MODE     equ S_IFREG | 0o644

; A file of /tmp.
struc ramfs_entry_t
    .name       resb RAMFS_NAME_MAX + 1
    .size       resw 1
    .first      resb 1                  ; its first block, or RAMFS_END when it is empty
    .used       resb 1                  ; RAMFS_UNUSED, RAMFS_USED or RAMFS_UNLINKED
    .mtime      resd 1                  ; when it was made or last written, in UNIX time (32 bytes an entry)
endstruc

        section .rodata
ramfs_name_tmp      db "tmp", 0

        section .bss
ramfs_ready         resb 1              ; 1 once the memory slot is taken and the blocks are counted free
ramfs_next          resb RAMFS_BLOCKS   ; each block's next block, RAMFS_END or RAMFS_FREE
ramfs_name          resb RAMFS_NAME_MAX + 1     ; the name open is to make
        alignb 2
ramfs_user          resw 1              ; read's and write's place in the caller's buffer
ramfs_dir           resb RAMFS_FILES * ramfs_entry_t_size

        section .text

; ramfs_memory: make sure /tmp has its memory: the first time, take a 64 KB memory block, point SEL_RAMFS at it and mark
; every block free.
;   in:  nothing
;   out: CF clear; or CF set and AX = ENOMEM when no free block is that big
ramfs_memory:
        cmp byte [ramfs_ready], 1
        je .ok
        push bx
        push cx
        push dx
        push di
        mov cx, MEM_SEGMENT_UNITS       ; 64 KB
        mov dx, MEM_OWNER_TMP
        call mem_alloc                  ; AX = the block
        jc .done
        call mem_unit_base              ; DL:AX = its base
        mov cx, MEM_SEGMENT_LIMIT
        mov bl, ACC_KDATA
        mov di, pm_gdt + SEL_RAMFS
        call gdt_write_descriptor
        mov di, ramfs_next
        mov cx, RAMFS_BLOCKS
        mov al, RAMFS_FREE
        rep stosb
        mov byte [ramfs_ready], 1
        clc
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret
.ok:    clc
        ret

; ramfs_entry_of: a file's directory entry.
;   in:  AX = its number
;   out: DI = its ramfs_entry_t
ramfs_entry_of:
        push ax
        shl ax, 5                       ; 32 bytes an entry
        add ax, ramfs_dir
        mov di, ax
        pop ax
        ret

; ramfs_root_name: is a name in the root directory "tmp", /tmp's mount point? Then vfs_node becomes /tmp.
;   in:  SI = the name
;   out: CF clear when it was (vfs_node is /tmp); CF set when not
ramfs_root_name:
        push di
        mov di, ramfs_name_tmp
        call str_equal_nocase
        jc .done
        call ramfs_node_dir
.done:  pop di
        ret

; ramfs_node_dir: vfs_node becomes /tmp itself.
;   in:  nothing
;   out: nothing
ramfs_node_dir:
        mov byte [vfs_node + file_t.kind], NODE_RAM_DIR
        mov byte [vfs_node + file_t.mount], 0
        mov word [vfs_node + file_t.cluster], 0
        mov word [vfs_node + file_t.size], 0
        mov word [vfs_node + file_t.size + 2], 0
        ret

; ramfs_step: look a name up in /tmp (vfs_node), for vfs_step: "." is /tmp, ".." the root, any other a file.
;   in:  SI = the name
;   out: CF clear and vfs_node = what it names; or CF set and AX = ENOENT
ramfs_step:
        push di
        cmp byte [si], '.'
        jne .file
        cmp byte [si + 1], 0
        je .found                       ; ".": /tmp, as it is
        cmp word [si + 1], '.'          ; "..": the root (a "." and its zero)
        jne .file
        mov byte [vfs_node + file_t.kind], NODE_FAT_DIR
        mov word [vfs_node + file_t.cluster], 0
        jmp .found
.file:  call ramfs_lookup               ; AX = the entry's number
        jc .done
        call ramfs_node_file
.found: clc
.done:  pop di
        ret

; ramfs_node_file: vfs_node becomes a file of /tmp.
;   in:  AX = its entry's number
;   out: nothing
ramfs_node_file:
        push di
        call ramfs_entry_of
        mov byte [vfs_node + file_t.kind], NODE_RAM_FILE
        mov byte [vfs_node + file_t.mount], 0
        mov [vfs_node + file_t.cluster], ax
        push ax
        mov ax, [di + ramfs_entry_t.size]
        mov [vfs_node + file_t.size], ax
        pop ax
        mov word [vfs_node + file_t.size + 2], 0
        mov word [vfs_node + file_t.wtime], 0
        mov word [vfs_node + file_t.wdate], 0
        mov word [vfs_node + file_t.adate], 0
        pop di
        ret

; ramfs_lookup: find a file of /tmp by its name, ignoring case.
;   in:  SI = the name
;   out: CF clear and AX = its entry's number; or CF set and AX = ENOENT
ramfs_lookup:
        push di
        xor ax, ax
.next:  call ramfs_entry_of
        cmp byte [di + ramfs_entry_t.used], RAMFS_USED
        jne .skip
        call str_equal_nocase           ; (the name is at the entry's start)
        jnc .found
.skip:  inc ax
        cmp ax, RAMFS_FILES
        jb .next
        mov ax, ENOENT
        stc
.found: pop di
        ret

; ramfs_open_missing: open's walk did not find the path: with O_CREAT, a name in /tmp is made (an empty file) and
; becomes vfs_node; in a directory of a pfs volume, pfs makes it (vfs_pfs_create).
;   in:  AX = the walk's errno, CX = open's flags, SI = the path (vfs_path)
;   out: CF clear and vfs_node = the new file; or CF set and AX = the errno: the walk's, when it was not ENOENT or
;        there is no O_CREAT; ramfs_parent's; ENOSPC (no free entry) or ENOMEM
ramfs_open_missing:
        cmp ax, ENOENT
        jne .fail
        test cx, O_CREAT
        jz .fail
        push cx
        call vfs_split_path                 ; vfs_node = the directory, vfs_new_name = the name (kernel/fs/vfs_pfs.inc)
        pop cx
        jc .fail
        cmp byte [vfs_node + file_t.kind], NODE_PFS_DIR
        jne .ram
        jmp vfs_pfs_create              ; a pfs volume's directory (kernel/fs/vfs_pfs.inc)
.ram:   call ramfs_take_name
        jc .fail
        jmp ramfs_create
.fail:  stc
        ret

; ramfs_parent: cut a path at its last "/" into its directory, walked to vfs_node, and its last name (vfs_split_path,
; kernel/fs/vfs_pfs.inc), which must be a name of /tmp: copied into ramfs_name.
;   in:  SI = the path (vfs_path: it is cut)
;   out: CF clear; or CF set and AX = ENAMETOOLONG, ENOENT (the path ends in "/"), the directory's walk's errno, or
;        EROFS (another directory: it is on a read-only disk)
ramfs_parent:
        push cx
        call vfs_split_path
        pop cx
        jnc ramfs_take_name
        ret

; ramfs_take_name: vfs_split_path's directory must be /tmp, and its name short enough for /tmp: copied into ramfs_name.
;   in:  vfs_node, vfs_new_name
;   out: CF clear; or CF set and AX = EROFS or ENAMETOOLONG
ramfs_take_name:
        push cx
        push si
        push di
        mov ax, EROFS                   ; any other directory is on a read-only disk
        cmp byte [vfs_node + file_t.kind], NODE_RAM_DIR
        jne .refuse
        mov si, vfs_new_name
        call str_len
        mov ax, ENAMETOOLONG
        cmp cx, RAMFS_NAME_MAX
        ja .refuse
        mov di, ramfs_name
        call str_copy
        clc
        jmp .out
.refuse:
        stc
.out:   pop di
        pop si
        pop cx
.done:  ret

; ramfs_create: make an empty file of /tmp named ramfs_name, which becomes vfs_node.
;   in:  nothing
;   out: CF clear; or CF set and AX = ENOSPC (every entry used) or ENOMEM
ramfs_create:
        push di
        call ramfs_memory
        jc .done
        xor ax, ax
.next:  call ramfs_entry_of
        cmp byte [di + ramfs_entry_t.used], RAMFS_UNUSED
        je .free
        inc ax
        cmp ax, RAMFS_FILES
        jb .next
        mov ax, ENOSPC
        stc
        jmp .done
.free:  push si
        push cx
        push ax
        mov si, ramfs_name
        mov cx, RAMFS_NAME_MAX
        call str_copy                   ; (the name is the entry's first field)
        mov word [di + ramfs_entry_t.size], 0
        mov byte [di + ramfs_entry_t.first], RAMFS_END
        mov byte [di + ramfs_entry_t.used], RAMFS_USED
        call ramfs_touch
        pop ax
        pop cx
        pop si
        call ramfs_node_file
        clc
.done:  pop di
        ret

; ramfs_open_flags: open's flags on a node: O_TRUNC, on a file of /tmp opened for writing, empties it.
;   in:  CX = open's flags, vfs_node
;   out: CF clear
ramfs_open_flags:
        cmp byte [vfs_node + file_t.kind], NODE_RAM_FILE
        jne .done
        test cx, O_TRUNC
        jz .done
        test cx, O_ACCMODE
        jz .done
        push ax
        push di
        mov ax, [vfs_node + file_t.cluster]
        call ramfs_entry_of
        call ramfs_free_chain
        mov word [di + ramfs_entry_t.size], 0
        mov word [vfs_node + file_t.size], 0
        pop di
        pop ax
.done:  clc
        ret

; ramfs_free_chain: give back every block of a file; it is then empty (its size is the caller's to set).
;   in:  DI = its entry
;   out: nothing
ramfs_free_chain:
        push bx
        mov bl, [di + ramfs_entry_t.first]
        mov byte [di + ramfs_entry_t.first], RAMFS_END
.next:  cmp bl, RAMFS_END
        je .done
        xor bh, bh
        mov al, [ramfs_next + bx]
        mov byte [ramfs_next + bx], RAMFS_FREE
        mov bl, al
        jmp .next
.done:  pop bx
        ret

; ramfs_block: the block holding a byte of a file, found by following its chain; with CL = 1, blocks are added to
; the file's end as needed to reach it.
;   in:  DI = the file's entry, DX = the byte's position, CL = 1 to add blocks, 0 not to
;   out: CF clear and BX = the block; or CF set (AX = ENOSPC when a block was needed and none is free)
ramfs_block:
        push dx
        push si
        shr dx, RAMFS_BLOCK_SHIFT       ; DX = the blocks to pass over
        lea si, [di + ramfs_entry_t.first]  ; SI = the byte naming the next block
        xor bh, bh
.next:  mov bl, [si]
        cmp bl, RAMFS_END
        jne .have
        test cl, cl
        jz .none
        call ramfs_alloc_block          ; BX = a free block, now the file's last
        jc .full
        mov [si], bl
.have:  test dx, dx
        jz .found
        dec dx
        lea si, [ramfs_next + bx]
        jmp .next
.found: clc
        jmp .done
.full:  mov ax, ENOSPC
.none:  stc
.done:  pop si
        pop dx
        ret

; ramfs_alloc_block: take a free block, the lowest, and mark it the last of its file.
;   in:  nothing
;   out: CF clear and BX = the block; or CF set when none is free
ramfs_alloc_block:
        xor bx, bx
.next:  cmp byte [ramfs_next + bx], RAMFS_FREE
        je .found
        inc bx
        cmp bx, RAMFS_BLOCKS
        jb .next
        stc
        ret
.found: mov byte [ramfs_next + bx], RAMFS_END
        push ax                         ; zeroed: a write past the end leaves zeros before it
        push cx
        push di
        push es
        push SEL_RAMFS
        pop es
        mov di, bx
        shl di, RAMFS_BLOCK_SHIFT
        mov cx, RAMFS_BLOCK / 2
        xor ax, ax
        rep stosw
        pop es
        pop di
        pop cx
        pop ax
        clc
        ret

; ramfs_piece: how much of a read or write fits in the block at a position: the bytes to the block's end, at most
; the count left. And where the position is in the slot.
;   in:  BX = the block, DX = the position, BP = the count left
;   out: CX = the bytes, SI = their offset in SEL_RAMFS
ramfs_piece:
        mov si, dx
        and si, RAMFS_BLOCK - 1
        mov cx, RAMFS_BLOCK
        sub cx, si                      ; to the block's end
        cmp cx, bp
        jbe .fits
        mov cx, bp
.fits:  push bx
        shl bx, RAMFS_BLOCK_SHIFT
        add si, bx
        pop bx
        ret

; ramfs_read: read(fd, buffer, count) on a file of /tmp: from its position, up to its size.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the end)
ramfs_read:
        test byte [bx + file_t.flags], O_WRONLY
        jnz ramfs_badf                  ; opened for writing only
        push es
        mov [ramfs_user], cx
        mov ax, [bx + file_t.cluster]
        call ramfs_entry_of             ; DI = the entry
        mov ax, [di + ramfs_entry_t.size]
        xor bp, bp
        cmp word [bx + file_t.pos + 2], 0
        jne .count
        sub ax, [bx + file_t.pos]       ; AX = what is left in the file
        jbe .count
        mov bp, ax
        cmp bp, dx
        jbe .count
        mov bp, dx                      ; BP = the bytes still to read
.count: push SEL_RAMFS
        pop es
        xor ax, ax                      ; AX = the bytes read
.piece: test bp, bp
        jz .done
        mov dx, [bx + file_t.pos]
        push bx
        xor cl, cl
        call ramfs_block                ; BX = the block (the file's size says it is there)
        jc .lost
        call ramfs_piece                ; CX = the bytes, SI = where they are
        pop bx
        push di
        mov di, [ramfs_user]
        call copy_to_user_es
        pop di
        add [ramfs_user], cx
        add [bx + file_t.pos], cx
        add ax, cx
        sub bp, cx
        jmp .piece
.lost:  pop bx                          ; (never: a block of the size is always there)
.done:  pop es
        clc
        ret

; ramfs_write: write(fd, buffer, count) on a file of /tmp: at its position, the file growing a block at a time.
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written (fewer than count when /tmp is full, or the buffer ran out of the
;        caller's segment); or CF set and AX = ENOSPC (not a byte fitted), EFBIG (the file is at its largest size),
;        EBADF (opened for reading only) or EFAULT (a bad buffer: not a byte written)
ramfs_write:
        test byte [bx + file_t.flags], O_ACCMODE
        jz ramfs_badf
        push es
        mov [ramfs_user], cx
        mov ax, [bx + file_t.cluster]
        call ramfs_entry_of             ; DI = the entry
        test word [bx + file_t.flags], O_APPEND
        jz .placed
        mov ax, [di + ramfs_entry_t.size]   ; O_APPEND: at the end, whatever the position was
        mov [bx + file_t.pos], ax
        mov word [bx + file_t.pos + 2], 0
.placed:
        call ramfs_touch
        mov bp, dx                      ; BP = the bytes to write: no further than RAMFS_SIZE_MAX
        mov ax, EFBIG
        cmp word [bx + file_t.pos + 2], 0
        jne .error
        mov dx, RAMFS_SIZE_MAX
        sub dx, [bx + file_t.pos]
        cmp bp, dx
        jbe .room
        mov bp, dx
.room:  test bp, bp
        jnz .start
        test dx, dx
        jz .error                       ; at the largest size
        xor ax, ax                      ; a write of nothing
        jmp .done
.start: push SEL_RAMFS
        pop es
        xor ax, ax                      ; AX = the bytes written
.piece: test bp, bp
        jz .done
        mov dx, [bx + file_t.pos]
        push ax
        push bx
        mov cl, 1
        call ramfs_block                ; BX = the block, added if needed
        jc .full
        call ramfs_piece                ; CX = the bytes, SI = where they go in the slot
        pop bx
        pop ax
        push di
        mov di, si
        mov si, [ramfs_user]
        call user_readable              ; asked first: a failed copy would zero the file's bytes in the slot
        jc .fault_di
        call copy_from_user             ; to ES:DI, the slot
        pop di
        jc .fault                       ; (never: the range was asked above)
        add [ramfs_user], cx
        add ax, cx
        sub bp, cx
        add [bx + file_t.pos], cx
        mov dx, [bx + file_t.pos]
        cmp dx, [di + ramfs_entry_t.size]
        jbe .piece
        mov [di + ramfs_entry_t.size], dx
        jmp .piece
.fault_di:
        pop di
.fault: pop es
        jmp user_fault_after            ; AX = the bytes written before the bad pointer, or EFAULT
.full:  pop bx
        pop ax
        test ax, ax
        jnz .done                       ; some bytes went in: say how many
        mov ax, ENOSPC
.error: pop es
        stc
        ret
.done:  pop es
        clc
        ret

; ramfs_entry: /tmp's entry at or after a position, for getdents (vfs_next_entry): the files in their entries' order.
;   in:  BX = the open directory (its file_t.pos: the entry's number to start from)
;   out: CF clear, AX = the inode number (the entry's number + 1), DL = DT_REG, SI = the name and vfs_entry_after =
;        the position after it; or CF set past the last file
ramfs_entry:
        push di
        mov ax, [bx + file_t.pos]
.next:  cmp ax, RAMFS_FILES
        jae .end
        call ramfs_entry_of
        cmp byte [di + ramfs_entry_t.used], RAMFS_USED
        je .found
        inc ax
        jmp .next
.found: inc ax
        mov [vfs_entry_after], ax
        mov si, di
        mov dl, DT_REG
        clc
        jmp .done
.end:   stc
.done:  pop di
        ret

; ramfs_stat: fill vfs_stat (zeroed by the caller) for a node of /tmp: its mode, size, blocks and inode number.
;   in:  BX = the node (NODE_RAM_DIR or NODE_RAM_FILE)
;   out: nothing
ramfs_stat:
        push ax
        push di
        push si
        mov word [vfs_stat + stat_t.mode], RAMFS_DIR_MODE
        mov word [vfs_stat + stat_t.ino], 1
        cmp byte [bx + file_t.kind], NODE_RAM_DIR
        je .done
        mov ax, [bx + file_t.cluster]
        call ramfs_entry_of
        inc ax
        mov [vfs_stat + stat_t.ino], ax
        mov word [vfs_stat + stat_t.mode], RAMFS_FILE_MODE
        mov ax, [di + ramfs_entry_t.size]
        mov [vfs_stat + stat_t.size], ax
        add ax, RAMFS_BLOCK - 1         ; its blocks (of 512 bytes, as stat counts them)
        rcr ax, 1                       ; (the carry of the addition is the 17th bit)
        shr ax, RAMFS_BLOCK_SHIFT - 1
        mov [vfs_stat + stat_t.blocks], ax
        mov si, ramfs_entry_t.mtime     ; its time, as st_atime, st_mtime and st_ctime
        add si, di
        mov di, vfs_stat + stat_t.atime
        call ramfs_put_time
        mov di, vfs_stat + stat_t.mtime
        call ramfs_put_time
        mov di, vfs_stat + stat_t.ctime
        call ramfs_put_time
.done:  pop si
        pop di
        pop ax
        ret

; ramfs_put_time: copy a file's time (4 bytes) into one of struct stat's times.
;   in:  SI = the time, DI = where it goes
;   out: nothing
ramfs_put_time:
        push si
        movsw
        movsw
        pop si
        ret

; ramfs_touch: a file was made or written: its time is now.
;   in:  DI = its entry
;   out: nothing
ramfs_touch:
        push ax
        push dx
        call clock_read                 ; DX:AX (kernel/syscall/sys_clock.inc)
        mov [di + ramfs_entry_t.mtime], ax
        mov [di + ramfs_entry_t.mtime + 2], dx
        pop dx
        pop ax
        ret

; ramfs_badf: a read of a file opened for writing only, or a write of one opened for reading only (a tail).
;   in:  nothing
;   out: CF set and AX = EBADF
ramfs_badf:
        mov ax, EBADF
        stc
        ret

; ramfs_size: the size of an open file of /tmp, for lseek (kernel/fs/files.inc).
;   in:  BX = the open file
;   out: AX = its size
ramfs_size:
        push di
        mov ax, [bx + file_t.cluster]
        call ramfs_entry_of
        mov ax, [di + ramfs_entry_t.size]
        pop di
        ret
