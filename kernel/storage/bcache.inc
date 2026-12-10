; kernel/storage/bcache.inc: the block cache: disk blocks of 1 KB kept in memory, under every block device.
;
; Job: keep what was read from the disks, so that a block read again is a copy from memory instead of a wait on the
; drive (docs/STORAGE.md, "The block cache"; PLAN.md, "Speed, memory and the hard disk", phase 1a). Every read of the
; FAT reader, of pfs and of /dev/fd0 and /dev/fd1 goes through bcache_read; the hard disks of step 11b will too.
;
; A BUFFER holds one BLOCK: two sectors (1 KB), named by its drive and the LBA of its first sector. Decided
; 2026-12-10: 1 KB, pfs's block, so a pfs block is one buffer and one look-up; the FAT reader's sectors are halves
; of buffers (an even LBA and the odd one after it). A file system always asks with the same alignment (pfs: its
; start + 2n; FAT and the raw devices: even LBAs), so no sector is ever in two buffers of one file system.
;
; MEMORY. The buffers are in a block of their own from the memory map (kernel/proc/mem.inc, owner MEM_OWNER_CACHE,
; shown by /dev/memmap), taken above 1 MB first (mem_alloc_high). How many is chosen at boot from the memory there
; is: a third of extended memory, in whole chunks of 64 buffers, at most BCACHE_MAX_KB: 1 MB (1024 buffers) on the
; PS/2's 4 MB, 320 KB on 2 MB; with no extended memory to spare (QEMU's 1 MB test machine) BCACHE_LOW_BUFFERS (32)
; in conventional memory. Decided 2026-12-10: a third, so a 2 MB machine keeps two thirds of its extended memory for
; programs; the 1 MB cap because a floppy holds 720 KB to 1.44 MB and the hard disk's working set of programs and
; libraries is about that (docs/STORAGE.md has the sizes). The block starts with the HEADERS segment (SEL_BCACHE: the hash table, then a 16-byte
; bcache_t per buffer), then the buffers, each 64 of them (64 KB) reached through a descriptor of its own:
; SEL_BCACHE_BUF + 8 * (n / 64), at offset (n % 64) * 1024 (bcache_data). A buffer's place is so a SELECTOR and an
; offset, and what bcache_read hands out is both (AX:BX), valid until the next bcache_read that misses.
;
; FINDING A BLOCK: a HASH of the drive and the LBA (bcache_hash) picks one of BCACHE_HASH chains, each a list of the
; headers whose blocks hash there (bcache_t.hnext). REPLACEMENT: every header is on one USE LIST, from the least
; recently used (bcache_oldest) to the most (bcache_newest); a block found or read moves to the newest end, and a
; miss takes the oldest buffer that is not DIRTY. The lists are kernel/storage/bcache_list.inc.
;
; READ-AHEAD. A miss reads a RUN (disk_read_run): on a floppy the rest of the cylinder from the block asked for, up
; to bcache_run sectors (the track buffer's 36, or half the cache's blocks when that is smaller: 32 sectors on 1 MB).
; The buffer for the block asked for is taken first, before the run is read: taking it may mean writing a dirty
; buffer back, through the track buffer the run is about to fill. Every block of the run is then kept, the one asked
; for last, so it is the newest; a block of the run that is cached already is left as it is (it may be dirty, newer
; than the disk), and the others take only clean buffers (when none is left, the rest of the run is not kept).
;
; WRITING (step 11c, kernel/storage/bcache_write.inc): pfs changes a block in its buffer and marks it DIRTY
; (bcache_dirty: written back later), or has it written at once (bcache_sync: the writes docs/PFS.md orders); sync,
; umount, reboot, halt and the timer's write-back write every dirty buffer (bcache_flush). A miss never takes a dirty
; buffer while a clean one is left; when none is, the oldest is written first.
;
; ONE CALLER AT A TIME. The kernel switches processes only on the way back to ring 3 or when a call sleeps, and
; nothing here sleeps (the floppy driver waits with HLT), so no lock is needed. A driver that sleeps on its interrupt
; (11b) must mark the buffer it fills busy first.

BCACHE_MAX_KB       equ 1024            ; at most 1 MB of buffers
BCACHE_SHARE        equ 3               ; a third of extended memory
BCACHE_LOW_BUFFERS  equ 32              ; with no extended memory: 32 KB in conventional memory
BCACHE_BLOCK        equ 1024            ; a buffer: two sectors
BCACHE_BLOCK_SHIFT  equ 10
BCACHE_BLOCK_WORDS  equ BCACHE_BLOCK / 2
BCACHE_CHUNK_BUFFERS equ 64             ; the buffers one descriptor reaches (64 KB)
BCACHE_CHUNK_SHIFT  equ 6
BCACHE_HASH         equ 256             ; hash chains: their heads are the headers segment's first 512 bytes
BCACHE_HASH_MASK    equ BCACHE_HASH - 1
BCACHE_HEADERS      equ BCACHE_HASH * 2 ; the first header's offset in SEL_BCACHE
BCACHE_HEADER_SHIFT equ 4               ; 16 bytes a header
BCACHE_NONE         equ 0               ; "no header": offset 0 is the hash table, never a header
BCACHE_VALID        equ 0x01            ; bcache_t.flags: it holds its block
BCACHE_DIRTY        equ 0x02            ; changed in memory, not yet written (bcache_write.inc)
BCACHE_BUSY         equ 0x04            ; taken for the block a miss is reading: not to be taken again meanwhile
BCACHE_ALL_DRIVES   equ 0xFF            ; bcache_flush: every drive
BCACHE_SEL_SHIFT    equ 3               ; a descriptor is 8 bytes

; A buffer's header, in SEL_BCACHE; handed round as its offset there.
struc bcache_t
    .lba        resd 1                  ; the block's first sector
    .drive      resb 1
    .flags      resb 1                  ; BCACHE_VALID, BCACHE_DIRTY, BCACHE_BUSY
    .hnext      resw 1                  ; the next header on its hash chain (BCACHE_NONE: the last)
    .older      resw 1                  ; the use list: the header used just before it ...
    .newer      resw 1                  ; ... and just after it
    .dev        resw 1                  ; the blockdev_t that last read or changed it (its geometry, for writing it)
    .pad        resw 1
endstruc

        section .storage
; The header must be the size BCACHE_HEADER_SHIFT says: NASM refuses a negative TIMES count, so either line fails the
; build when it is not (and each adds nothing when it is).
        times (1 << BCACHE_HEADER_SHIFT) - bcache_t_size db 0
        times bcache_t_size - (1 << BCACHE_HEADER_SHIFT) db 0

        section .bss
        alignb 2
bcache_count        resw 1              ; buffers in the cache
bcache_run          resw 1              ; the most sectors a miss reads (the read-ahead)
bcache_oldest       resw 1              ; the use list's ends (header offsets)
bcache_newest       resw 1
bcache_last         resw 1              ; the header of the block bcache_read or bcache_new last handed out

        section .storage

; bcache_init: size the cache from the memory there is, take its block, write its descriptors (the headers and each
; 64 KB of buffers) and make every buffer empty, on the use list in order.
;   in:  nothing (the memory map exists)
;   out: nothing
bcache_init:
        pusha
        push es
        KCALL machine_extended_kb       ; AX = the KB above 1 MB
        jnc .share
        xor ax, ax
.share: xor dx, dx
        mov bx, BCACHE_SHARE
        div bx                          ; AX = a third of it, in KB: one buffer each
        cmp ax, BCACHE_MAX_KB
        jbe .whole
        mov ax, BCACHE_MAX_KB
.whole: and ax, ~(BCACHE_CHUNK_BUFFERS - 1) ; whole descriptors' worth
        jnz .count
        mov ax, BCACHE_LOW_BUFFERS
.count: mov [bcache_count], ax
        mov cx, ax                      ; CX = the headers' KB: the hash table and the headers, rounded up
        shl cx, BCACHE_HEADER_SHIFT
        add cx, BCACHE_HEADERS + BCACHE_BLOCK - 1
        shr cx, BCACHE_BLOCK_SHIFT
        push cx
        add cx, ax                      ; and the buffers' KB
        shl cx, MEM_KB_SHIFT            ; in units
        mov dx, MEM_OWNER_CACHE
        KCALL mem_alloc_high            ; AX = the block's first unit
        pop cx
        jnc .placed
        mov si, msg_bcache_memory
        KCALL kernel_panic
.placed:
        mov bp, ax                      ; SEL_BCACHE: the headers, from the block's start
        call bcache_unit_base           ; DL:AX
        push cx
        mov cx, [bcache_count]
        shl cx, BCACHE_HEADER_SHIFT
        add cx, BCACHE_HEADERS - 1
        mov bl, ACC_KDATA
        mov di, pm_gdt + SEL_BCACHE
        KCALL gdt_write_descriptor
        pop cx
        shl cx, MEM_KB_SHIFT
        add bp, cx                      ; BP = the buffers' first unit
        mov si, [bcache_count]          ; SI = the buffers not yet given a descriptor
        mov di, pm_gdt + SEL_BCACHE_BUF
.chunk: mov ax, bp
        call bcache_unit_base
        mov cx, si
        cmp cx, BCACHE_CHUNK_BUFFERS
        jbe .last
        mov cx, BCACHE_CHUNK_BUFFERS
.last:  sub si, cx
        shl cx, BCACHE_BLOCK_SHIFT      ; (64 KB wraps to 0, and the limit to FFFFh)
        dec cx
        KCALL gdt_write_descriptor
        add di, 1 << BCACHE_SEL_SHIFT
        add bp, MEM_SEGMENT_UNITS
        test si, si
        jnz .chunk
        mov ax, [bcache_count]          ; the run a miss reads, in sectors: the track buffer, or half the cache's
        cmp ax, DISK_TRACK_SECTORS      ; blocks if that is smaller (N sectors are N / 2 blocks)
        jbe .run
        mov ax, DISK_TRACK_SECTORS
.run:   and ax, ~1
        mov [bcache_run], ax
        push SEL_BCACHE
        pop es
        xor di, di                      ; every chain empty, every header zero
        mov cx, [bcache_count]
        shl cx, BCACHE_HEADER_SHIFT - 1
        add cx, BCACHE_HASH
        xor ax, ax
        rep stosw
        mov bx, BCACHE_HEADERS          ; the use list: header 0 the oldest, the last the newest
        mov [bcache_oldest], bx
        mov cx, [bcache_count]
.link:  mov [es:bx + bcache_t.older], ax
        lea dx, [bx + bcache_t_size]
        mov [es:bx + bcache_t.newer], dx
        mov ax, bx
        mov bx, dx
        loop .link
        mov bx, ax
        mov word [es:bx + bcache_t.newer], BCACHE_NONE
        mov [bcache_newest], bx
        pop es
        popa
        ret

; bcache_unit_base: a unit of memory as a physical address, for a descriptor.
;   in:  AX = the unit
;   out: DL:AX = its physical address (DH = 0)
bcache_unit_base:
        mov dx, ax
        shr dx, 16 - MEM_UNIT_SHIFT
        shl ax, MEM_UNIT_SHIFT
        ret

; bcache_read: a block, from the cache or from the drive: found by its drive and first sector, or read with the
; rest of its run (bcache_fill). It becomes the most recently used, and bcache_last (for bcache_dirty). Counted in
; blk_counts (hits, misses).
;   in:  SI = the blockdev_t, DX:AX = the LBA of the block's first sector
;   out: CF clear and AX:BX = the block's 1 KB (AX a selector: the caller loads it into a segment register and puts
;        its own back), valid until the next bcache_read that misses; or CF set and AX = EIO
bcache_read:
        push cx
        push di
        push es
        push SEL_BCACHE
        pop es
        mov cl, [si + blockdev_t.drive]
        call bcache_find                ; BX = the header
        jc .miss
        add word [blk_counts + blkstat_t.hits], 1
        adc word [blk_counts + blkstat_t.hits + 2], 0
        jmp .found
.miss:  add word [blk_counts + blkstat_t.misses], 1
        adc word [blk_counts + blkstat_t.misses + 2], 0
        call bcache_fill
        jc .done
.found: call bcache_touch
        mov [bcache_last], bx
        call bcache_data                ; AX:DI = the block
        mov bx, di
        clc
.done:  pop es
        pop di
        pop cx
        ret

; bcache_fill: a block that is not in the cache: its buffer is taken first (a dirty one is written back then, while
; the track buffer is free), its run is read from the drive into the track buffer, and each block of the run is kept
; in a buffer, the one asked for last; the run's other blocks take clean buffers only (bcache_take_clean).
;   in:  SI = the blockdev_t, CL = its drive, DX:AX = the block's first sector; ES = SEL_BCACHE
;   out: CF clear and BX = the block's header; or CF set and AX = EIO (or a write's error)
bcache_fill:
        push cx
        push dx
        push di
        push bp
        push ax
        call bcache_take                ; BX = the buffer for the block asked for
        jc .error
        mov bp, bx                      ; BP = it, busy while the run is kept
        mov byte [es:bx + bcache_t.flags], BCACHE_BUSY
        mov cx, [bcache_run]
        call disk_read_run              ; CX = the sectors read, at KTAB_SEG:disk_track
        jc .release
        shr cx, 1                       ; CX = the whole blocks in it
        jz .short
.block: dec cx                          ; block CX of the run: from the last to the first
        pop ax
        push ax
        push dx
        mov di, cx                      ; its first sector: the run's + 2 * CX
        shl di, 1
        add ax, di
        adc dx, 0
        push cx
        mov bx, bp
        jcxz .asked                     ; the block asked for: into its own buffer
        mov cl, [si + blockdev_t.drive]
        call bcache_find
        jnc .cached                     ; kept as it is (BX = it)
        call bcache_take_clean          ; BX = an empty buffer
        jc .skip                        ; none clean: this block is not kept
        call bcache_keep
.cached:
        call bcache_touch
.skip:  pop cx
        pop dx
        jmp .block
.asked: mov cl, [si + blockdev_t.drive]
        call bcache_keep                ; (its flags become BCACHE_VALID: no longer busy)
        call bcache_touch
        pop cx
        pop dx
        pop ax
        clc
        jmp .done
.short: mov ax, EIO                     ; a run of one sector cannot fill a block
.release:
        mov byte [es:bp + bcache_t.flags], 0    ; the buffer is empty again
.error: add sp, 2                       ; the LBA: the error comes back in AX
        stc
.done:  pop bp
        pop di
        pop dx
        pop cx
        ret

; bcache_keep: put one block of the run just read into an empty buffer: its name, its bytes, its hash chain.
;   in:  BX = the buffer's header (empty), CL = the drive, DX:AX = the block's first sector, DI = 2 * its place in the
;        run, SI = the blockdev_t; ES = SEL_BCACHE
;   out: nothing
bcache_keep:
        push ax
        push cx
        push si
        push di
        mov [es:bx + bcache_t.lba], ax
        mov [es:bx + bcache_t.lba + 2], dx
        mov [es:bx + bcache_t.drive], cl
        mov byte [es:bx + bcache_t.flags], BCACHE_VALID
        mov [es:bx + bcache_t.dev], si
        call bcache_rehash
        shl di, BCACHE_BLOCK_SHIFT - 1  ; the block's bytes in the track buffer
        lea si, [disk_track + di]
        call bcache_data                ; AX:DI = the buffer
        push ds
        push es
        mov es, ax
        push KTAB_SEG
        pop ds
        mov cx, BCACHE_BLOCK_WORDS
        rep movsw
        pop es
        pop ds
        pop di
        pop si
        pop cx
        pop ax
        ret

; bcache_data: where a buffer's bytes are.
;   in:  BX = its header
;   out: AX = the selector of its 64 KB of buffers, DI = its offset there
bcache_data:
        mov di, bx
        sub di, BCACHE_HEADERS
        shr di, BCACHE_HEADER_SHIFT     ; DI = its number
        mov ax, di
        shr ax, BCACHE_CHUNK_SHIFT
        shl ax, BCACHE_SEL_SHIFT
        add ax, SEL_BCACHE_BUF
        and di, BCACHE_CHUNK_BUFFERS - 1
        shl di, BCACHE_BLOCK_SHIFT
        ret

; bcache_drop: forget every block of a drive (a disk was probed, mounted or unmounted: it may be another disk). Its
; buffers go to the oldest end of the use list, to be taken first. Dirty ones are forgotten too: pfs flushes its
; drive before it lets it go (pfs_unmount), so only a write that failed is lost.
;   in:  AL = the drive
;   out: nothing
bcache_drop:
        pusha
        push es
        push SEL_BCACHE
        pop es
        mov bx, BCACHE_HEADERS
        mov cx, [bcache_count]
.next:  test byte [es:bx + bcache_t.flags], BCACHE_VALID
        jz .skip
        cmp [es:bx + bcache_t.drive], al
        jne .skip
        call bcache_unhash              ; (a dirty one is lost: its file system flushed the drive first)
        mov byte [es:bx + bcache_t.flags], 0
        call bcache_unlink
        call bcache_link_oldest
.skip:  add bx, bcache_t_size
        loop .next
        pop es
        popa
        ret

; bcache_stat: the counts for /dev/blkstat: blk_counts, the buffers, how many hold a block and how many are dirty.
;   in:  DI = a blkstat_t to fill (in the kernel's data)
;   out: CX = its size
bcache_stat:
        push ax
        push bx
        push dx
        push si
        push di
        push es
        mov si, blk_counts
        mov cx, blkstat_t_size / 2
        rep movsw
        pop es
        pop di
        push es
        mov ax, [bcache_count]
        mov [di + blkstat_t.buffers], ax
        mov word [di + blkstat_t.block_size], BCACHE_BLOCK
        push SEL_BCACHE
        pop es
        xor ax, ax                      ; AX = valid, DX = dirty
        xor dx, dx
        mov bx, BCACHE_HEADERS
        mov cx, [bcache_count]
.count: test byte [es:bx + bcache_t.flags], BCACHE_VALID
        jz .next
        inc ax
        test byte [es:bx + bcache_t.flags], BCACHE_DIRTY
        jz .next
        inc dx
.next:  add bx, bcache_t_size
        loop .count
        mov [di + blkstat_t.used], ax
        mov [di + blkstat_t.dirty], dx
        mov cx, blkstat_t_size
        pop es
        pop si
        pop dx
        pop bx
        pop ax
        ret

        section .rodata
msg_bcache_memory   db "bcache_init: no memory for the block cache", 0
