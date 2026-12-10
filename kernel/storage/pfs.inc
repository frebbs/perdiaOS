; kernel/storage/pfs.inc: the perdia file system (pfs): volumes, inodes, reading files, directories and links.
;
; Job: read a pfs volume (docs/PFS.md has the format) from a block device, for the VFS (kernel/fs/vfs_mount.inc). It is
; code of the storage segment (kernel/storage/storage.inc): the VFS calls it through the segment's entries, and its
; constant tables are read through CS.
; pfs is perdiaOS's own UNIX-style file system: the disk is counted in BLOCKS of 1 KB (two sectors); a file is an
; INODE (64 bytes: its kind and permissions, link count, owner, size, three times, and where its blocks are), and a
; directory is a file of variable-length ENTRIES, each a name of up to 255 bytes and an inode number. So the same
; inode can have several names (hard links), and a symbolic link is an inode whose contents are a path.
;   pfs_mount        check a volume's superblock (block 1) and keep what the other routines need of it
;   pfs_node         an inode as a VFS node (its kind, number and size)
;   pfs_read_chunk   where a position of a file is: its block, through the inode's block pointers (pfs_bmap)
;   pfs_dir_entry    one directory entry, checked; pfs_lookup finds a name among them
;   pfs_link_target  a symbolic link's target
; Writing (step 11c) is in the files beside it: pfs_file.inc (a file's blocks: pfs_bmap, growing, truncating),
; pfs_alloc.inc (the bitmaps), pfs_dir.inc (entries added and removed), pfs_ops.inc (the calls: make, remove, link,
; rename, attributes, sync, read-write mounts). Blocks come through the block cache (kernel/storage/bcache.inc),
; inodes through the inode cache (kernel/storage/pfs_cache.inc). A block is in a buffer of the cache, in extended memory, so the bytes this file hands
; out of one (pfs_read_chunk's, pfs_dir_entry's, pfs_link_target's) are a far pointer: a selector in AX and an offset,
; which the caller reads through a segment register of its own (and puts back); a hole's zeros and a fast link's
; target are in the kernel's tables (KTAB_SEG). An inode (in the inode cache) is in the kernel's data.
;
; NUMBERS. Block numbers on the disk are 32 bits (a 112 MB disk has 114 741 blocks of 1 KB), so they live in DX:AX
; and are added and compared a word at a time (ADD/ADC, CMP of the high words first). A file's block index is its
; byte position shifted right by 10. The index is mapped to a block on the disk by the inode's pointers:
;   index 0-6          the 7 direct pointers in the inode
;   index 7-262        the indirect block: 256 pointers, entry (index - 7)
;   index 263-65 798   the double indirect block: 256 pointers to indirect blocks; (index - 263) is split into its
;                      high byte (the entry in the double indirect block) and its low byte (the entry in that
;                      indirect block): a byte move, no division
; A pointer of 0 is a HOLE: the block reads as zeros. Every other pointer must lie in the data area (from
; first_data_block to the volume's end), or the read gives EIO: a broken disk must not send the driver to read
; anywhere it likes.
;
; VOLUMES. Each slot of the VFS's mount table has a pfs_volume_t here (PFS_VOLUMES of them); a VFS node of a pfs
; volume carries its slot (file_t.mount) and its inode number (file_t.cluster). A volume is a whole disk (start 0,
; as on a pfs floppy: docs/PFS.md, "Whole-device volumes") or a partition of the hard disk (start = its first LBA,
; from the MBR: hd_partition, kernel/storage/hd.inc), whose superblock must not claim more blocks than it holds.
; Decided 2026-12-10 (step 11c, docs/PFS.md's mount rules): a volume is mounted READ-WRITE when it was unmounted
; cleanly (its state's clean bit set, no errors bit) and the mount does not ask for read-only (MS_RDONLY); the mount
; then clears the clean bit, counts the mount and writes the superblock at once (pfs_mount_mode, pfs_volume.inc), so
; a crash leaves the volume marked unclean. Any other volume is mounted READ-ONLY and nothing is written to it; the
; VFS says why (not clean: fsck must run; or the disk is write-protected). A superblock with a features bit set is
; refused (EINVAL): a later version that sets one has something this driver cannot read.

PFS_BLOCK_SIZE      equ 1024
PFS_BLOCK_SHIFT     equ 10              ; a position shifted right by this is its block index
PFS_SUPERBLOCK      equ 1               ; block 0 is the volume's boot block
PFS_MAGIC_LOW       equ 'PF'            ; the magic number "PFS" 1Ah, as two words: "PF" ...
PFS_MAGIC_HIGH      equ 'S' | 0x1A << 8 ; ... and "S" 1Ah
PFS_VERSION         equ 1
PFS_STATE_KNOWN     equ 0x0003          ; state: bit 0 clean, bit 1 errors left; any other bit is refused
PFS_STATE_CLEAN     equ 0x0001
PFS_STATE_ERRORS    equ 0x0002
PFS_INODE_SIZE      equ 64
PFS_INODE_SHIFT     equ 6               ; an inode's offset in its block: (number - 1) % 16 * 64
PFS_INODES_SHIFT    equ 4               ; 16 inodes a block: (number - 1) / 16 is the block in the table
PFS_INODES_MASK     equ 15
PFS_ROOT_INO        equ 1
PFS_DIRECT          equ 7               ; direct pointers in an inode
PFS_PTRS_PER_BLOCK  equ 256             ; 32-bit pointers in a block
PFS_PTR_SHIFT       equ 2               ; 4 bytes a pointer
PFS_FAST_LINK_MAX   equ 36              ; a symbolic link this short is kept in the inode's pointers
PFS_LINK_MAX        equ PFS_BLOCK_SIZE - 1  ; a longer one in one block
PFS_ZEROS           equ 64              ; a hole is read from a run of zeros this long at a time
PFS_VOLUMES         equ 2               ; volumes mounted at once (the VFS's MOUNT_MAX)
PFS_DIR_POS_LAST    equ 0xFFFE          ; the last directory position (pfs_dir_entry)

; The superblock (block 1), as docs/PFS.md has it.
struc pfs_super_t
    .magic      resd 1
    .version    resw 1
    .state      resw 1
    .block_size resw 1
    .inode_size resw 1
    .blocks     resd 1
    .inodes     resd 1
    .free_blocks resd 1
    .free_inodes resd 1
    .boot_blocks resw 1
    .root_inode resw 1
    .block_bitmap resd 1
    .block_bitmap_blocks resw 1
    .inode_bitmap_blocks resw 1
    .inode_bitmap resd 1
    .inode_table resd 1
    .table_blocks resd 1
    .first_data resd 1
    .mkfs_time  resd 1
    .mount_time resd 1
    .write_time resd 1
    .check_time resd 1
    .mount_count resw 1
    .max_mount_count resw 1
    .features   resd 1
    .label      resb 16
    .backup     resd 1                  ; the block holding a copy of this one (the volume's last; 0: none)
endstruc

; An inode, as on the disk.
struc pfs_inode_t
    .mode       resw 1                  ; stat's st_mode: the kind and the permissions
    .links      resw 1
    .uid        resw 1
    .gid        resw 1
    .size       resd 1
    .atime      resd 1
    .mtime      resd 1
    .ctime      resd 1
    .blocks     resd 1                  ; blocks held (stat's st_blocks is twice this)
    .direct     resd PFS_DIRECT         ; (a fast symbolic link's target; a device's number)
    .indirect   resd 1
    .double     resd 1
endstruc

; A directory entry's header; the name follows it.
struc pfs_dirent_t
    .inode      resw 1                  ; 0: an empty entry
    .reclen     resw 1                  ; bytes to the next entry
    .namelen    resb 1
    .type       resb 1                  ; 1 file, 2 directory, 3 char device, 4 block device, 5 FIFO, 6 socket, 7 link
    .name       resb 0
endstruc

; One of a volume's two bitmaps (kernel/storage/pfs_alloc.inc), described alike so that one routine searches either.
struc pfs_bitmap_t
    .first      resd 1                  ; its first block
    .blocks     resw 1                  ; its blocks
    .bits       resd 1                  ; the blocks (or inodes) it counts
    .next       resd 1                  ; where the next search starts (next-fit)
    .free       resd 1                  ; its clear bits: the superblock's free count, kept here while mounted
endstruc

; What the driver keeps of a mounted volume.
struc pfs_volume_t
    .disk       resb blockdev_t_size    ; the drive and its geometry (kernel/storage/disk.inc)
    .slot       resb 1                  ; its slot in the mount table
    .flags      resb 1                  ; PFS_VOL_RW, PFS_VOL_CHANGED
    .part       resb 1                  ; the hard disk's partition it is on (1-4), or 0: the whole device
    .pad        resb 1
    .start      resd 1                  ; the LBA of block 0 (0: the volume fills the disk)
    .blocks     resd 1                  ; blocks in the volume (0: the slot holds none)
    .first_data resd 1                  ; the data area's first block
    .inode_table resd 1
    .inodes     resw 1                  ; inodes in the table (numbers are 16 bits)
    .rdev       resw 1                  ; the device it is on, for stat's st_dev
    .backup     resd 1                  ; the superblock's copy (0: none)
    .bmap_blocks resb pfs_bitmap_t_size ; the block bitmap
    .bmap_inodes resb pfs_bitmap_t_size ; the inode bitmap (bit n: inode n + 1)
endstruc
PFS_VOL_RW          equ 0x01            ; pfs_volume_t.flags: mounted read-write
PFS_VOL_CHANGED     equ 0x02            ;   something changed since the superblock was last written (its write_time)

        section .storage
; The superblock's words that must have one value: (offset, value).
pfs_super_rules:
        dw pfs_super_t.magic, PFS_MAGIC_LOW
        dw pfs_super_t.magic + 2, PFS_MAGIC_HIGH
        dw pfs_super_t.version, PFS_VERSION
        dw pfs_super_t.block_size, PFS_BLOCK_SIZE
        dw pfs_super_t.inode_size, PFS_INODE_SIZE
        dw pfs_super_t.root_inode, PFS_ROOT_INO
        dw pfs_super_t.inodes + 2, 0    ; inode numbers are 16 bits
        dw pfs_super_t.features, 0
        dw pfs_super_t.features + 2, 0
pfs_super_rules_end:
; The superblock's fields the driver keeps: (offset in the superblock, offset in pfs_volume_t, bytes).
pfs_super_kept:
        db pfs_super_t.blocks, pfs_volume_t.blocks, 4
        db pfs_super_t.first_data, pfs_volume_t.first_data, 4
        db pfs_super_t.inode_table, pfs_volume_t.inode_table, 4
        db pfs_super_t.inodes, pfs_volume_t.inodes, 2
        db pfs_super_t.backup, pfs_volume_t.backup, 4
        db pfs_super_t.block_bitmap, pfs_volume_t.bmap_blocks + pfs_bitmap_t.first, 4
        db pfs_super_t.block_bitmap_blocks, pfs_volume_t.bmap_blocks + pfs_bitmap_t.blocks, 2
        db pfs_super_t.blocks, pfs_volume_t.bmap_blocks + pfs_bitmap_t.bits, 4
        db pfs_super_t.first_data, pfs_volume_t.bmap_blocks + pfs_bitmap_t.next, 4
        db pfs_super_t.free_blocks, pfs_volume_t.bmap_blocks + pfs_bitmap_t.free, 4
        db pfs_super_t.inode_bitmap, pfs_volume_t.bmap_inodes + pfs_bitmap_t.first, 4
        db pfs_super_t.inode_bitmap_blocks, pfs_volume_t.bmap_inodes + pfs_bitmap_t.blocks, 2
        db pfs_super_t.inodes, pfs_volume_t.bmap_inodes + pfs_bitmap_t.bits, 4
        db pfs_super_t.free_inodes, pfs_volume_t.bmap_inodes + pfs_bitmap_t.free, 4
pfs_super_kept_end:
; The kind of VFS node for each kind of inode (st_mode's S_IFMT bits); any other is NODE_PFS_SPECIAL.
pfs_node_kinds:
        dw S_IFDIR, NODE_PFS_DIR
        dw S_IFREG, NODE_PFS_FILE
        dw S_IFLNK, NODE_PFS_LINK
pfs_node_kinds_end:

        section .bss
pfs_volumes         resb PFS_VOLUMES * pfs_volume_t_size

        section .ktab                   ; (KTAB_SEG: a chunk handed out is in it or in the block cache)
pfs_zeros           resb PFS_ZEROS      ; what a hole reads as
pfs_link_fast       resb PFS_FAST_LINK_MAX  ; a fast symbolic link's target, copied out of its inode

        section .storage

; pfs_volume_of: the volume of a mount table slot.
;   in:  AL = the slot
;   out: SI = its pfs_volume_t
pfs_volume_of:
        push ax
        xor ah, ah
        imul si, ax, pfs_volume_t_size
        add si, pfs_volumes
        pop ax
        ret

; pfs_mount: mount a pfs volume (one that fills a floppy or a disk, or a partition of the hard disk) into a slot:
; learn the disk's geometry and the partition's place, read the superblock and check it (pfs_super_rules, the state,
; the data area inside the volume, a partition's volume inside the partition), check that the root is a directory,
; and mount it read-write or read-only (pfs_mount_mode, kernel/storage/pfs_volume.inc).
;   in:  AL = the drive (BIOS number), AH = the partition (1-4: the hard disk's; 0: the whole device), BL = the slot,
;        CX = the device's number (for stat's st_dev), DX = mount's flags (MS_RDONLY)
;   out: CF clear and DX = how it is mounted: PFS_MOUNTED_RW, or read-only: PFS_MOUNTED_RO (asked for),
;        PFS_MOUNTED_UNCLEAN (not cleanly unmounted, or errors left: fsck must run) or PFS_MOUNTED_LOCKED (the disk
;        refused the superblock's write: write-protected); or CF set and AX = EIO (the disk cannot be read) or EINVAL
;        (not a pfs volume this driver reads)
pfs_mount:
        push bx
        push cx
        push si
        push di
        push ax                         ; (kept, unless an error comes back in it)
        push ax
        mov al, bl
        call pfs_volume_of              ; SI = the volume
        mov di, si                      ; start from nothing
        push cx
        mov cx, pfs_volume_t_size
        xor al, al
        rep stosb
        pop cx
        pop ax
        mov [si + pfs_volume_t.disk + blockdev_t.drive], al
        mov [si + pfs_volume_t.part], ah
        mov [si + pfs_volume_t.slot], bl
        mov [si + pfs_volume_t.rdev], cx
        mov [pfs_mount_flags], dx       ; (for pfs_mount_mode)
        call pfs_cache_drop             ; nothing cached may be taken for this disk's (a volume mounted here before)
        call disk_probe                 ; the geometry (SI is the volume and its blockdev_t, at offset 0)
        jc .failed
        call pfs_partition              ; the start; DX:AX = the most blocks the volume may have
        jc .failed
        push dx
        push ax
        mov word [si + pfs_volume_t.blocks], PFS_SUPERBLOCK + 1  ; enough to read the superblock
        mov word [si + pfs_volume_t.blocks + 2], 0
        mov ax, PFS_SUPERBLOCK
        xor dx, dx
        call pfs_block_read             ; AX:BX = the superblock
        jc .failed_limit
        call pfs_super_check
        jc .failed_limit
        pop ax                          ; the volume's blocks must fit its partition
        pop dx
        cmp dx, [si + pfs_volume_t.blocks + 2]
        jb .too_big
        ja .fits
        cmp ax, [si + pfs_volume_t.blocks]
        jb .too_big
.fits:  mov ax, PFS_ROOT_INO
        call pfs_inode_get              ; BX = the root's inode
        jc .failed
        mov ax, [bx + pfs_inode_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        mov ax, EINVAL
        jne .failed
        call pfs_mount_mode             ; DX = how it is mounted
        pop ax
        clc
        jmp .done
.too_big:
        mov ax, EINVAL
        jmp .failed
.failed_limit:
        add sp, 4                       ; (the limit)
.failed:
        mov word [si + pfs_volume_t.blocks], 0      ; the slot holds no volume
        mov word [si + pfs_volume_t.blocks + 2], 0
        add sp, 2                       ; AX holds the error
        stc
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; pfs_partition: where a volume starts: at 0 on a whole device, or at its partition of the hard disk (the MBR's,
; hd_partition), whose length bounds the volume.
;   in:  SI = the volume (its drive and part set)
;   out: CF clear, the volume's start set and DX:AX = the most blocks it may have (FFFF:FFFFh on a whole device, whose
;        size is not checked: TECH_DEBT.md TD-104); or CF set and AX = ENXIO or EIO
pfs_partition:
        push di
        mov al, [si + pfs_volume_t.part]
        test al, al
        jz .whole
        lea di, [si + pfs_volume_t.start]   ; hd_partition's start and length, over the volume's start and blocks
        call hd_partition
        jc .done
        mov ax, [si + pfs_volume_t.blocks]  ; (its sectors: the blocks are set again after)
        mov dx, [si + pfs_volume_t.blocks + 2]
        shr dx, 1                       ; whole blocks of two sectors
        rcr ax, 1
        clc
        jmp .done
.whole: mov ax, 0xFFFF
        mov dx, ax
        clc
.done:  pop di
        ret
%if pfs_volume_t.blocks - pfs_volume_t.start != blkpart_t.sectors - blkpart_t.start
%error "pfs_partition: a volume's start and blocks must lie as a blkpart_t's start and sectors"
%endif

; pfs_super_check: is a superblock one this driver reads? If so, keep its sizes in the volume.
;   in:  AX:BX = the superblock (1 KB, in the block cache), SI = the volume
;   out: CF clear; or CF set and AX = EINVAL
pfs_super_check:
        push cx
        push dx
        push di
        push es
        push ax                         ; (kept, unless an error comes back in it)
        mov es, ax                      ; ES: the superblock's segment
        mov di, pfs_super_rules         ; the words that must have one value
.rule:  push bx
        add bx, [cs:di]
        mov ax, [es:bx]
        pop bx
        cmp ax, [cs:di + 2]
        jne .bad
        add di, 4
        cmp di, pfs_super_rules_end
        jb .rule
        test word [es:bx + pfs_super_t.state], ~PFS_STATE_KNOWN & 0xFFFF
        jnz .bad
        cmp word [es:bx + pfs_super_t.inodes], 0
        je .bad
        mov ax, [es:bx + pfs_super_t.first_data]    ; the data area starts inside the volume
        mov dx, [es:bx + pfs_super_t.first_data + 2]
        cmp dx, [es:bx + pfs_super_t.blocks + 2]
        ja .bad
        jb .inside
        cmp ax, [es:bx + pfs_super_t.blocks]
        jae .bad
.inside:
        mov di, pfs_super_kept          ; keep the sizes
.keep:  push si
        push bx
        mov al, [cs:di + 1]
        xor ah, ah
        add si, ax                      ; to: the volume's field
        mov al, [cs:di]
        add bx, ax                      ; from: the superblock's
        mov cl, [cs:di + 2]
        xor ch, ch
.copy:  mov al, [es:bx]
        mov [si], al
        inc bx
        inc si
        loop .copy
        pop bx
        pop si
        add di, 3
        cmp di, pfs_super_kept_end
        jb .keep
        pop ax
        clc
        jmp .done
.bad:   add sp, 2
        mov ax, EINVAL
        stc
.done:  pop es
        pop di
        pop dx
        pop cx
        ret

; pfs_node: fill a VFS node from an inode: its kind (pfs_node_kinds), its slot, its number, its size, position 0.
;   in:  SI = the volume, AX = the inode's number, DI = the node (a file_t)
;   out: CF clear; or CF set and AX = EIO
pfs_node:
        push bx
        push cx
        mov cx, ax                      ; CX = the number
        call pfs_inode_get              ; BX = the inode
        jc .done
        mov [di + file_t.cluster], cx
        mov al, [si + pfs_volume_t.slot]
        mov [di + file_t.mount], al
        mov ax, [bx + pfs_inode_t.size]
        mov [di + file_t.size], ax
        mov ax, [bx + pfs_inode_t.size + 2]
        mov [di + file_t.size + 2], ax
        xor ax, ax
        mov [di + file_t.pos], ax
        mov [di + file_t.pos + 2], ax
        mov ax, [bx + pfs_inode_t.mode]
        and ax, S_IFMT
        mov bx, pfs_node_kinds
        mov cl, NODE_PFS_SPECIAL
.kind:  cmp ax, [cs:bx]
        je .found
        add bx, 4
        cmp bx, pfs_node_kinds_end
        jb .kind
        jmp .set
.found: mov cl, [cs:bx + 2]
.set:   mov [di + file_t.kind], cl
        clc
.done:  pop cx
        pop bx
        ret

; pfs_node_inode: the volume and the inode of a VFS node.
;   in:  BX = the node (a file_t of a pfs volume)
;   out: CF clear, SI = the volume and DI = the inode (in the inode cache); or CF set and AX = EIO
pfs_node_inode:
        push bx
        push ax
        mov al, [bx + file_t.mount]
        call pfs_volume_of
        mov ax, [bx + file_t.cluster]
        call pfs_inode_get              ; BX = the inode
        jc .error
        mov di, bx
        pop ax
        pop bx
        ret
.error: add sp, 2                       ; AX holds the error
        pop bx
        ret

; pfs_read_chunk: where a position of a file is, in memory: in its block, read into the block cache, or in a run
; of zeros for a hole.
;   in:  BX = the node (a file_t of a pfs volume), DX:AX = the position
;   out: CF clear, AX:SI = the bytes from the position (AX a selector: of the block cache, or KTAB_SEG for a hole's
;        zeros) and CX = how many of them there are (to the end of the block or of the file, and at most PFS_ZEROS
;        in a hole; 0 at or past the file's end); or CF set and AX = EIO
pfs_read_chunk:
        push bx
        push dx
        push di
        push bp
        push ax                         ; (kept, unless an error comes back in it)
        mov bp, ax                      ; DX:BP = the position
        call pfs_node_inode             ; SI = the volume, DI = the inode
        jc .error
        mov cx, [di + pfs_inode_t.size] ; what is left: size - position
        mov ax, [di + pfs_inode_t.size + 2]
        sub cx, bp
        sbb ax, dx
        jb .end                         ; past the end
        jnz .block                      ; 64 KB or more
        jcxz .end
        cmp cx, PFS_BLOCK_SIZE
        jbe .room
.block: mov cx, PFS_BLOCK_SIZE
.room:  mov ax, bp
        and ax, PFS_BLOCK_SIZE - 1      ; the offset in the block
        push ax
        neg ax
        add ax, PFS_BLOCK_SIZE          ; the bytes from there to the block's end
        cmp cx, ax
        jbe .sized
        mov cx, ax
.sized: mov ax, bp                      ; the block index: the position shifted right by 10, in two words
        shr ax, PFS_BLOCK_SHIFT
        push dx
        shl dx, 16 - PFS_BLOCK_SHIFT
        or ax, dx
        pop dx
        shr dx, PFS_BLOCK_SHIFT
        call pfs_bmap                   ; DX:AX = the block on the disk (0: a hole)
        pop bp                          ; BP = the offset in the block
        jc .error
        mov bx, ax
        or bx, dx
        jz .hole
        call pfs_block_read             ; AX:BX = the block
        jc .error
        mov si, bx
        add si, bp
        jmp .ok
.end:   xor cx, cx
.hole:  mov ax, KTAB_SEG
        mov si, pfs_zeros
        cmp cx, PFS_ZEROS
        jbe .ok
        mov cx, PFS_ZEROS
.ok:    add sp, 2                       ; (the caller's AX: the selector comes back instead)
        clc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop bp
        pop di
        pop dx
        pop bx
        ret

; pfs_dir_entry: the directory entry at a position of a directory, checked: it lies inside its block, its record
; length is even and holds at least the header, and a used entry's name (1 byte or more) fits in its record.
; Positions are 16 bits: a directory of more than 64 KB (some 3 000 names) is read to there (and, written, cannot grow
; past it: the position after its last entry there reads as EIO, so no search wraps round to the start).
;   in:  BX = the directory's node, AX = the position (bytes from the directory's start)
;   out: CF clear, AX:DI = the entry (in the block cache; AX a selector) and CX = the position of the entry after
;        it; or CF set and AX = 0 at the directory's end, or EIO
pfs_dir_entry:
        push dx
        push si
        push ax
        xor dx, dx
        call pfs_read_chunk             ; AX:SI = the bytes there, CX = to the block's end
        jc .error
        jcxz .end
        cmp ax, KTAB_SEG
        je .bad                         ; a hole: a directory has none
        mov di, si
        push es
        mov es, ax                      ; the entry is in the block cache
        mov dx, [es:di + pfs_dirent_t.reclen]
        cmp dx, pfs_dirent_t_size
        jb .bad_es
        test dl, 1
        jnz .bad_es
        cmp dx, cx
        ja .bad_es                      ; runs past its block
        cmp word [es:di + pfs_dirent_t.inode], 0
        je .fits
        mov al, [es:di + pfs_dirent_t.namelen]
        test al, al
        jz .bad_es
        xor ah, ah
        add ax, pfs_dirent_t_size
        cmp ax, dx
        ja .bad_es                      ; the name does not fit its record
.fits:  mov ax, es                      ; (the selector comes back)
        pop es
        pop cx                          ; the position
        add cx, dx                      ; the next entry's position
        jnc .next
        mov cx, PFS_DIR_POS_LAST        ; past 64 KB: no position wraps to 0 (the read there gives EIO)
.next:  clc
        jmp .done
.end:   add sp, 2
        xor ax, ax
        stc
        jmp .done
.bad_es:
        pop es
.bad:   add sp, 2
        mov ax, EIO
        stc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop si
        pop dx
        ret

; pfs_lookup: find a name in a directory. pfs compares names byte for byte: case matters, as on UNIX.
;   in:  BX = the directory's node, SI = the name (zero-terminated, at most NAME_MAX bytes)
;   out: CF clear and AX = its inode's number; or CF set and AX = ENOENT (or EIO)
pfs_lookup:
        push dx
        mov dx, si
        call pfs_name_set               ; pfs_name, pfs_name_len (kernel/storage/pfs_dir.inc)
        call pfs_dir_find               ; AX = the inode
        pop dx
        ret

; pfs_link_target: a symbolic link's target: kept in the inode's pointers when it is at most PFS_FAST_LINK_MAX
; bytes long, else in the link's one data block.
;   in:  BX = the node (a symbolic link)
;   out: CF clear, AX:SI = the target (AX a selector: of the block cache, or KTAB_SEG for a fast link's; not
;        zero-terminated; to be copied before the next read) and CX = its length; or CF set and AX = EIO
pfs_link_target:
        push dx
        push di
        push ax
        call pfs_node_inode             ; SI = the volume, DI = the inode
        jc .error
        mov cx, [di + pfs_inode_t.size]
        cmp word [di + pfs_inode_t.size + 2], 0
        jne .bad
        jcxz .bad
        cmp cx, PFS_LINK_MAX
        ja .bad
        cmp cx, PFS_FAST_LINK_MAX
        ja .slow
        lea si, [di + pfs_inode_t.direct]
        push cx                         ; copied beside the blocks, so that both kinds are in KTAB_SEG
        push di
        push es
        push KTAB_SEG
        pop es
        mov di, pfs_link_fast
        rep movsb
        pop es
        pop di
        pop cx
        mov si, pfs_link_fast
        mov ax, KTAB_SEG
        jmp .ok
.slow:  xor ax, ax
        xor dx, dx
        call pfs_read_chunk             ; AX:SI = the block, CX = the target's length (all of it is in the block)
        jc .error
        cmp ax, KTAB_SEG
        je .bad                         ; a hole
.ok:    add sp, 2                       ; (the caller's AX: the selector comes back instead)
        clc
        jmp .done
.bad:   mov ax, EIO
.error: add sp, 2
        stc
.done:  pop di
        pop dx
        ret