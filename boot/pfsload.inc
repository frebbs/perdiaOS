; boot/pfsload.inc: the second stage of the hard disk's boot: find /boot/kernel in pfs and start it.
;
; Job: the boot block (boot/pfsboot.asm, which includes this file) loads these bytes from the partition's boot area to
; 0000:8000 and jumps to stage2_main. They read the perdia file system through int 13h, by the format of docs/PFS.md:
;   1. the superblock (block 1): the magic "PFS" 1Ah, version 1, 1 KB blocks, 64-byte inodes, no features; where the
;      inode table and the data area are, and how many blocks and inodes there are;
;   2. the path KERNEL_PATH, a name at a time from the root directory (inode 1): each directory's blocks are read in
;      turn and their entries compared with the name, byte for byte (case matters, as in the kernel's pfs);
;   3. the file's blocks, in order, to 1000:0000 and up: block i of a file is pointer i of its inode while i < 7,
;      entry i - 7 of its indirect block while i < 263, and else entry (i - 263) / 256 of its double indirect block
;      names an indirect block whose entry (i - 263) % 256 is the block. Blocks side by side on the disk are read
;      in one run (boot_read splits it at tracks and at 64 KB lines); a hole (pointer 0) is zeros;
;   4. it jumps to 1000:0000 with DL = the drive, as the floppy's boot sector hands over (boot/boot.asm): DS = ES =
;      SS = 0, the stack below 7C00h, interrupts on. The kernel's banner then says "boot drive 80h".
; Every block number it follows must be 0 (a hole) or lie in the data area, every directory entry inside its block
; with an even length that holds its header, and an inode number inside the table: a damaged disk gives a message,
; never a jump into whatever was read.
;
; Decided 2026-12-10 (PLAN.md): the kernel's path on a pfs disk is /boot/kernel, as UNIX systems keep the kernel in
; /boot; the floppy's KERNEL.BIN is a FAT 8.3 name. Symbolic links are not followed here: /boot and /boot/kernel must
; be a directory and a regular file.
;
; DS = ES = 0 throughout (the buffers and variables are in the first 64 KB); only the kernel's runs are read with ES
; at the kernel's place.

STAGE2_MAGIC_LO     equ "pf"            ; the boot area's first four bytes, "pfs2": the boot block checks them
STAGE2_MAGIC_HI     equ "s2"
STAGE2_SECTORS      equ (stage2_end - stage2_start + SECTOR_SIZE - 1) / SECTOR_SIZE
%define KERNEL_PATH "/boot/kernel"
KERNEL_SEG          equ 0x1000          ; the kernel's segment, as the floppy's boot sector loads it
KERNEL_KB           equ 64              ; KB below the kernel (KERNEL_SEG * 16 / 1024)

; Buffers below the boot block (0000:1000 - 0000:1BFF): far above the MBR and its table, far below the stack.
BLOCK_BUF           equ 0x1000          ; a block: the superblock, an inode table block, a directory block
IND_BUF             equ 0x1400          ; an indirect block (the last one read)
DIND_BUF            equ 0x1800          ; a double indirect block (the last one read)

; pfs (docs/PFS.md; tools/pfs.py)
PFS_BLOCK           equ 1024
PFS_BLOCK_SHIFT     equ 10              ; a size in bytes >> 10 = in blocks
SECTORS_PER_BLOCK   equ PFS_BLOCK / SECTOR_SIZE
BLOCK_PARAGRAPHS    equ PFS_BLOCK / 16
PFS_SUPERBLOCK      equ 1
PFS_VERSION         equ 1
PFS_INODE_SIZE      equ 64
INODES_PER_BLOCK    equ PFS_BLOCK / PFS_INODE_SIZE
INODE_SHIFT         equ 6               ; * 64: an inode's offset in its block
INODES_PER_BLOCK_SHIFT equ 4            ; / 16: an inode's block in the table
PFS_DIRECT          equ 7               ; direct pointers in an inode
PFS_PTRS            equ PFS_BLOCK / 4   ; 256 block numbers in an indirect block
; the superblock's fields
SB_MAGIC            equ 0
SB_VERSION          equ 4
SB_BLOCK_SIZE       equ 8
SB_INODE_SIZE       equ 10
SB_BLOCKS           equ 12
SB_INODES           equ 16
SB_ROOT             equ 30
SB_INODE_TABLE      equ 44
SB_FIRST_DATA       equ 52
SB_FEATURES         equ 76
; an inode's fields
INODE_MODE          equ 0
INODE_SIZE_FIELD    equ 8
INODE_DIRECT        equ 28
INODE_INDIRECT      equ 56
INODE_DOUBLE        equ 60
S_IFMT              equ 0xF000          ; the mode's type bits
S_IFDIR             equ 0x4000
S_IFREG             equ 0x8000
; a directory entry's fields
DIRENT_INODE        equ 0
DIRENT_LENGTH       equ 2               ; bytes to the next entry
DIRENT_NAME_LENGTH  equ 4
DIRENT_NAME         equ 6
DIRENT_HEADER       equ 6

; ---------------------------------------------------------------------------------------------------------------
stage2_start:
        db "pfs2"                       ; STAGE2_MAGIC_LO, STAGE2_MAGIC_HI

; stage2_main: the second stage's start: from the superblock to the kernel.
;   in:  DS = ES = SS = 0; the boot block's variables set (part_lba, boot_drive, the geometry)
;   Does not return: it jumps to the kernel, or stops with a message.
stage2_main:
        mov ax, PFS_SUPERBLOCK
        xor dx, dx
        mov bx, BLOCK_BUF
        call load_block
        call load_super
        mov ax, [sb_root]
        call load_inode                 ; the walk starts at the root
        mov si, kernel_path
.slash: cmp byte [si], '/'              ; "/" and "//" separate names
        jne .name
        inc si
        jmp .slash
.name:  cmp byte [si], 0
        je .file
        mov ax, [the_inode + INODE_MODE]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        jne .not_found                  ; a name under a file
        call load_lookup                ; AX = the name's inode, SI past the name
        jc .not_found
        call load_inode
        jmp .slash
.file:  mov ax, [the_inode + INODE_MODE]
        and ax, S_IFMT
        cmp ax, S_IFREG
        mov si, msg_not_file
        jne .fail
        call load_kernel
        mov si, msg_jump
        call bios_puts
        mov dl, [boot_drive]            ; the kernel is told where it came from: 80h, the first hard disk
        xor ax, ax
        mov ds, ax
        mov es, ax
        jmp KERNEL_SEG:0x0000
.not_found:
        mov si, msg_not_found
.fail:  jmp boot_fail

; load_super: check the superblock in BLOCK_BUF and keep the numbers the walk needs.
;   in:  BLOCK_BUF = block 1
;   out: sb_blocks, sb_inodes, sb_inode_table, sb_first_data, sb_root set. A superblock this stage cannot read does
;        not return: "not a pfs volume"
load_super:
        push ax
        push si
        mov si, msg_not_pfs
        cmp word [BLOCK_BUF + SB_MAGIC], "PF"
        jne .fail
        cmp word [BLOCK_BUF + SB_MAGIC + 2], "S" | (0x1A << 8)
        jne .fail
        cmp word [BLOCK_BUF + SB_VERSION], PFS_VERSION
        jne .fail
        cmp word [BLOCK_BUF + SB_BLOCK_SIZE], PFS_BLOCK
        jne .fail
        cmp word [BLOCK_BUF + SB_INODE_SIZE], PFS_INODE_SIZE
        jne .fail
        mov ax, [BLOCK_BUF + SB_FEATURES]       ; a feature this stage does not know may change what it reads
        or ax, [BLOCK_BUF + SB_FEATURES + 2]
        jnz .fail
        mov ax, [BLOCK_BUF + SB_BLOCKS]
        mov [sb_blocks], ax
        mov ax, [BLOCK_BUF + SB_BLOCKS + 2]
        mov [sb_blocks + 2], ax
        mov ax, [BLOCK_BUF + SB_INODES]
        mov [sb_inodes], ax
        mov ax, [BLOCK_BUF + SB_INODES + 2]
        mov [sb_inodes + 2], ax
        mov ax, [BLOCK_BUF + SB_INODE_TABLE]
        mov [sb_inode_table], ax
        mov ax, [BLOCK_BUF + SB_INODE_TABLE + 2]
        mov [sb_inode_table + 2], ax
        mov ax, [BLOCK_BUF + SB_FIRST_DATA]
        mov [sb_first_data], ax
        mov ax, [BLOCK_BUF + SB_FIRST_DATA + 2]
        mov [sb_first_data + 2], ax
        mov ax, [BLOCK_BUF + SB_ROOT]
        mov [sb_root], ax
        pop si
        pop ax
        ret
.fail:  jmp boot_fail

; load_block: read one block of the file system.
;   in:  DX:AX = the block's number, ES:BX = where to (1 KB)
;   out: nothing (ES as it was). A read that fails does not return (boot_read)
load_block:
        push ax
        push cx
        push dx
        push es
        call load_block_lba             ; DX:AX = its first sector
        mov cx, SECTORS_PER_BLOCK
        call boot_read
        pop es
        pop dx
        pop cx
        pop ax
        ret

; load_block_lba: where a block starts on the disk: the partition's start + 2 * the block (32 bits: SHL then RCL
; doubles a number in DX:AX).
;   in:  DX:AX = the block's number
;   out: DX:AX = its first sector's LBA
load_block_lba:
        shl ax, 1
        rcl dx, 1
        add ax, [part_lba]
        adc dx, [part_lba + 2]
        ret

; load_check: stop unless a block number is 0 (a hole) or in the data area (first_data_block to blocks - 1): a
; damaged pointer must not send the reads into the inode table, or past the partition.
;   in:  DX:AX = the block's number
;   out: nothing. A number outside does not return: "a block number out of range"
load_check:
        push si
        mov si, ax
        or si, dx
        jz .ok
        mov si, msg_bad_block
        cmp dx, [sb_first_data + 2]     ; 32-bit compares: the high words first, the low ones only when those are equal
        jb .fail
        ja .low_ok
        cmp ax, [sb_first_data]
        jb .fail
.low_ok:
        cmp dx, [sb_blocks + 2]
        ja .fail
        jb .ok
        cmp ax, [sb_blocks]
        jae .fail
.ok:    pop si
        ret
.fail:  jmp boot_fail

; load_inode: read inode n into the_inode. Inode n is entry n - 1 of the table: block inode_table + (n - 1) / 16, byte
; ((n - 1) % 16) * 64.
;   in:  AX = the inode's number
;   out: the_inode = its 64 bytes. A number of 0 or past the table does not return: "an inode number out of range"
load_inode:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov si, msg_bad_inode
        test ax, ax
        jz .fail
        cmp word [sb_inodes + 2], 0     ; a table of 65 536 inodes or more holds any 16-bit number
        jne .in
        cmp ax, [sb_inodes]
        ja .fail
.in:    dec ax
        mov bx, ax
        and bx, INODES_PER_BLOCK - 1
        mov cl, INODE_SHIFT
        shl bx, cl                      ; BX = the inode's offset in its block
        mov cl, INODES_PER_BLOCK_SHIFT
        shr ax, cl
        xor dx, dx
        add ax, [sb_inode_table]
        adc dx, [sb_inode_table + 2]    ; DX:AX = its block
        push bx
        mov bx, BLOCK_BUF
        call load_block
        pop si
        add si, BLOCK_BUF
        mov di, the_inode
        mov cx, PFS_INODE_SIZE / 2
        rep movsw
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.fail:  jmp boot_fail

; load_bmap: the disk block holding block i of the_inode's file (docs/PFS.md, "Inodes"), checked by load_check.
;   in:  AX = i (the file's block index)
;   out: DX:AX = the block's number; 0 for a hole
load_bmap:
        push bx
        push si
        cmp ax, PFS_DIRECT
        jae .indirect
        mov bx, ax                      ; a direct pointer: 4 bytes each
        shl bx, 1
        shl bx, 1
        mov ax, [the_inode + INODE_DIRECT + bx]
        mov dx, [the_inode + INODE_DIRECT + 2 + bx]
        jmp .check
.indirect:
        sub ax, PFS_DIRECT
        cmp ax, PFS_PTRS
        jae .double
        mov bx, ax                      ; BX = the entry in the indirect block
        mov ax, [the_inode + INODE_INDIRECT]
        mov dx, [the_inode + INODE_INDIRECT + 2]
        mov si, ind_table
        call load_table
        jc .hole
        call load_entry
        jmp .check
.double:
        sub ax, PFS_PTRS
        mov bx, ax                      ; BH = the entry in the double indirect block, BL = in the indirect one
        push bx
        mov ax, [the_inode + INODE_DOUBLE]
        mov dx, [the_inode + INODE_DOUBLE + 2]
        mov si, dind_table
        call load_table
        pop bx
        jc .hole
        push bx
        mov bl, bh
        xor bh, bh
        call load_entry                 ; DX:AX = the indirect block
        pop bx
        mov si, ind_table
        call load_table
        jc .hole
        xor bh, bh
        call load_entry
.check: call load_check
        jmp .done
.hole:  xor ax, ax
        xor dx, dx
.done:  pop si
        pop bx
        ret

; load_table: have a table of block numbers (an indirect or double indirect block) in its buffer. The table record
; keeps the number of the block its buffer holds, so the 256 blocks a table maps cost one read, not 256.
;   in:  DX:AX = the table's block number (0: there is none: the blocks it would map are holes), SI = the table record
;        (ind_table, dind_table)
;   out: CF clear; or CF set when DX:AX is 0
load_table:
        push ax
        push bx
        push es
        mov bx, ax
        or bx, dx
        stc
        jz .done
        call load_check
        cmp ax, [si + table_t.block]
        jne .read
        cmp dx, [si + table_t.block + 2]
        je .done                        ; (CF clear: the compare found them equal)
.read:  mov [si + table_t.block], ax
        mov [si + table_t.block + 2], dx
        xor bx, bx
        mov es, bx                      ; the buffers are in segment 0, whatever is being loaded
        mov bx, [si + table_t.buffer]
        call load_block
        clc
.done:  pop es
        pop bx
        pop ax
        ret

; load_entry: entry n of a table in its buffer.
;   in:  SI = the table record, BX = n (0-255)
;   out: DX:AX = the entry
load_entry:
        push bx
        shl bx, 1
        shl bx, 1
        add bx, [si + table_t.buffer]
        mov ax, [bx]
        mov dx, [bx + 2]
        pop bx
        ret

; load_lookup: find a name in the directory the_inode, entry by entry, block by block.
;   in:  SI = the name, ended by "/" or a zero byte; the_inode = a directory
;   out: CF clear, AX = the name's inode and SI just past the name; or CF set when the directory has no such name.
;        A broken entry or a hole in the directory does not return: "a directory is damaged"
load_lookup:
        push bx
        push cx
        push dx
        push di
        mov di, si
.end:   mov al, [di]
        test al, al
        jz .ended
        cmp al, '/'
        je .ended
        inc di
        jmp .end
.ended: mov [lk_name], si
        mov [lk_end], di
        sub di, si
        mov [lk_length], di
        mov ax, [the_inode + INODE_SIZE_FIELD]  ; the directory's blocks: its size >> 10, from DX:AX
        mov dx, [the_inode + INODE_SIZE_FIELD + 2]
        mov cl, PFS_BLOCK_SHIFT
        shr ax, cl
        mov cl, 16 - PFS_BLOCK_SHIFT
        shl dx, cl
        or ax, dx
        mov [lk_blocks], ax
        mov word [lk_index], 0
.block: mov ax, [lk_index]
        cmp ax, [lk_blocks]
        jae .none
        call load_bmap
        mov bx, ax
        or bx, dx
        jz .broken                      ; a directory has no holes
        mov bx, BLOCK_BUF
        call load_block
.entry: cmp bx, BLOCK_BUF + PFS_BLOCK
        jae .next_block
        mov cx, [bx + DIRENT_LENGTH]
        cmp cx, DIRENT_HEADER
        jb .broken
        test cl, 1                      ; entries start on even bytes
        jnz .broken
        mov ax, BLOCK_BUF + PFS_BLOCK
        sub ax, bx                      ; AX = the bytes left in the block
        cmp cx, ax
        ja .broken
        cmp word [bx + DIRENT_INODE], 0 ; an empty entry
        je .skip
        mov al, [bx + DIRENT_NAME_LENGTH]
        xor ah, ah
        cmp ax, [lk_length]
        jne .skip
        push cx
        mov si, [lk_name]
        lea di, [bx + DIRENT_NAME]
        mov cx, ax
        repe cmpsb                      ; DS:SI with ES:DI, both in segment 0
        pop cx
        je .found
.skip:  add bx, cx
        jmp .entry
.next_block:
        inc word [lk_index]
        jmp .block
.found: mov ax, [bx + DIRENT_INODE]
        mov si, [lk_end]
        clc
        jmp .done
.none:  mov si, [lk_name]
        stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret
.broken:
        mov si, msg_bad_dir
        jmp boot_fail

; load_kernel: read the_inode's file to KERNEL_SEG:0000 and up, block by block in the file's order. Blocks that are
; side by side on the disk make one run, read by one boot_read (which splits it where it must); a hole flushes the
; run and is zeroed. The last block is read whole: up to 1023 bytes past the file's end are written, inside the room
; checked first.
;   in:  the_inode = a regular file
;   out: nothing. A file larger than the memory from 1000:0000 to the top of conventional memory (int 12h) does not
;        return: "too large"
load_kernel:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push es
        mov si, msg_too_large
        mov ax, [the_inode + INODE_SIZE_FIELD]
        mov dx, [the_inode + INODE_SIZE_FIELD + 2]
        add ax, PFS_BLOCK - 1           ; round up to whole blocks
        adc dx, 0
        test dx, 0xFC00                 ; 64 MB or more: past any 286's memory, and past 16 bits of blocks
        jnz .fail
        mov cl, PFS_BLOCK_SHIFT
        shr ax, cl
        mov cl, 16 - PFS_BLOCK_SHIFT
        shl dx, cl
        or ax, dx
        mov [ld_blocks], ax             ; the file's blocks
        int BIOS_MEMORY                 ; AX = KB of conventional memory (639 or 640; less with an extended BIOS area)
        sub ax, KERNEL_KB
        cmp [ld_blocks], ax
        ja .fail
        mov ax, KERNEL_SEG
        mov es, ax
        xor bx, bx                      ; ES:BX = where the next block goes; only ES moves
        mov word [ld_run], 0
        xor di, di                      ; DI = the file's block index
.block: cmp di, [ld_blocks]
        jae .last
        mov ax, di
        call load_bmap                  ; DX:AX = the block
        mov cx, ax
        or cx, dx
        jz .hole
        call load_block_lba             ; DX:AX = its first sector
        push bx
        mov cx, [ld_run_lba]            ; does it follow the run on the disk? BX:CX = the run's end
        mov bx, [ld_run_lba + 2]
        add cx, [ld_run]
        adc bx, 0
        cmp cx, ax
        jne .differs
        cmp bx, dx
.differs:
        pop bx                          ; (POP keeps the flags)
        jne .new_run
        add word [ld_run], SECTORS_PER_BLOCK
        jmp .next
.new_run:
        call load_flush
        mov [ld_run_lba], ax
        mov [ld_run_lba + 2], dx
        mov word [ld_run], SECTORS_PER_BLOCK
        jmp .next
.hole:  call load_flush
        push di
        mov cx, PFS_BLOCK / 2
        xor ax, ax
        xor di, di
        rep stosw                       ; ES:0000, 1 KB of zeros
        pop di
        mov ax, es
        add ax, BLOCK_PARAGRAPHS
        mov es, ax
.next:  inc di
        jmp .block
.last:  call load_flush
        pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.fail:  jmp boot_fail

; load_flush: read the run load_kernel has gathered (ld_run sectors from ld_run_lba) to ES:BX, and start none.
;   in:  ES:BX = where the run goes
;   out: ES moved on past it
load_flush:
        push ax
        push cx
        push dx
        mov cx, [ld_run]
        mov ax, [ld_run_lba]
        mov dx, [ld_run_lba + 2]
        call boot_read                  ; (0 sectors: nothing)
        mov word [ld_run], 0
        pop dx
        pop cx
        pop ax
        ret

; ---------------------------------------------------------------------------------------------------------------
struc table_t                           ; a buffer for a table of block numbers
    .block      resd 1                  ; the block it holds (0: none yet; block 0 is never a table)
    .buffer     resw 1                  ; its address in segment 0
endstruc

kernel_path         db KERNEL_PATH, 0
msg_jump            db "kernel loaded", 13, 10, 0
msg_not_pfs         db "not a pfs volume", 0
msg_not_found       db KERNEL_PATH, ": not found", 0
msg_not_file        db KERNEL_PATH, ": not a regular file", 0
msg_too_large       db KERNEL_PATH, ": too large for the memory", 0
msg_bad_block       db "a block number out of range", 0
msg_bad_inode       db "an inode number out of range", 0
msg_bad_dir         db "a directory is damaged", 0

ind_table           istruc table_t
                        at table_t.block,  dd 0
                        at table_t.buffer, dw IND_BUF
                    iend
dind_table          istruc table_t
                        at table_t.block,  dd 0
                        at table_t.buffer, dw DIND_BUF
                    iend
sb_blocks           dd 0                ; from the superblock
sb_inodes           dd 0
sb_inode_table      dd 0
sb_first_data       dd 0
sb_root             dw 0
the_inode           times PFS_INODE_SIZE db 0   ; the inode the walk is at: a directory, then the kernel
lk_name             dw 0                ; load_lookup: the name
lk_end              dw 0                ;   just past it
lk_length           dw 0                ;   its length
lk_blocks           dw 0                ;   the directory's blocks
lk_index            dw 0                ;   the block being read
ld_blocks           dw 0                ; load_kernel: the file's blocks
ld_run              dw 0                ;   sectors in the run gathered so far
ld_run_lba          dd 0                ;   its first sector
stage2_end:

%if STAGE2_AT + 30 * 1024 != STAGE2_LIMIT
%error "STAGE2_LIMIT must be the default boot area's end"
%endif
