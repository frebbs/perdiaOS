; boot/pfsboot.asm: the boot block of a pfs partition, and the second stage it loads (boot/pfsload.inc).
;
; Job: the second link of the hard disk's boot chain (docs/BOOT.md):
;   BIOS -> the MBR (boot/mbr.asm, sector 0) -> this boot block (pfs's block 0: the partition's first 1 KB)
;        -> the second stage (pfs's boot area, blocks 2.. after the superblock) -> /boot/kernel at 1000:0000.
; The MBR loads this block's two sectors to 0000:7C00 and jumps here with DL = the drive and DS:SI = the partition's
; entry in its table (bytes 8-11: the partition's first sector as an LBA). The block then:
;   1. sets the segment registers and a stack, as the floppy's boot sector does (boot/boot.asm), and COM1;
;   2. asks the BIOS for the disk's geometry (int 13h AH=08h: boot/bios.inc);
;   3. reads the second stage from the boot area (the partition's sectors 4 on: block 2 is the boot area's first) to
;      0000:8000, just after itself, checks it starts with "pfs2", and jumps to it.
; The second stage (boot/pfsload.inc) reads pfs through int 13h: the superblock, the root directory, the path
; /boot/kernel (each directory's blocks, and the file's blocks direct, indirect and double indirect), loads the
; kernel to 1000:0000 as the floppy's boot sector does, and starts it with DL = the drive (80h).
;
; WHY TWO STAGES. The MBR gives the boot block 1 KB, and the floppy's boot sector shows how much 512 bytes hold: a FAT
; reader that only finds a name in one directory. Reading pfs (inodes, directories in blocks, three levels of block
; pointers, 32-bit block numbers) takes more, so the boot block only loads the next stage, which has room (30 KB by
; default, docs/PFS.md) and so can check what it reads and say what is wrong.
;
; ONE FILE, ONE ADDRESS SPACE. This file is assembled as one flat binary from 7C00h: the boot block's 1024 bytes,
; then the second stage from 8000h. tools/mkpfs.py (--boot-code) writes its first 1024 bytes to the partition's block
; 0 and the rest to the boot area: on the disk the superblock is between them, in memory they are side by side again,
; so the second stage calls the boot block's routines (reading the disk, printing) and reads its variables directly.
;
; The block ends its first sector with 55h AAh, which the MBR checks before jumping here; the routines are in its
; second sector.
;
; Memory while the loaders run (real mode; DS = ES = SS = 0 except while reading into the kernel's place):
;   0000:0600  the MBR (boot/mbr.asm) and its partition table, which DS:SI points into at the start
;   0000:1000  the second stage's buffers: a block (1 KB), an indirect block, a double indirect block
;   0000:7C00  this boot block; the stack grows down from just below it
;   0000:8000  the second stage, at most 30 KB (to F7FF: below 64 KB, and in the first 64 KB DMA page)
;   1000:0000  the kernel, up to the top of conventional memory (int 12h)
;
; cpu 8086, as the floppy's boot sector: the kernel itself says that it needs a 286.

        cpu 8086
        bits 16

COM1                equ 0x3F8           ; the first serial port: the tests read the loaders' messages there
BIOS_LOAD           equ 0x7C00          ; where the MBR loads this block, as the BIOS loads a boot sector
SECTOR_SIZE         equ 512
BOOT_BLOCK_SIZE     equ 1024            ; pfs's block 0
STAGE2_AT           equ BIOS_LOAD + BOOT_BLOCK_SIZE   ; 8000h: the second stage, right after this block
STAGE2_LIMIT        equ 0xF800          ; the second stage's end at most: 30 KB, the default boot area
ENTRY_LBA           equ 8               ; a partition entry's first-sector LBA (32 bits), as the MBR hands it over
BOOT_AREA_SECTOR    equ 4               ; the boot area's first sector in the partition: block 2 (block 1: superblock)
SECTOR_PARAGRAPHS   equ SECTOR_SIZE / 16
BIOS_READ_LIMIT     equ 128             ; at most this many sectors in one int 13h read (a full 64 KB)
READ_TRIES          equ 3
BIOS_MEMORY         equ 0x12            ; int 12h: AX = KB of conventional memory

        org BIOS_LOAD

; ---------------------------------------------------------------------------------------------------------------
; The boot block's first sector: the start, and its messages.

; pfsboot_start: the MBR jumps here.
;   in:  DL = the drive; DS:SI = the partition's entry in the MBR's table; CS:IP = 0000:7C00 (or 07C0:0000)
;   Does not return: it jumps to the second stage, or stops with a message.
pfsboot_start:
        mov ax, [si + ENTRY_LBA]        ; the partition's start, read through the DS the MBR gave
        mov cx, [si + ENTRY_LBA + 2]
        cli                             ; no interrupt while the stack moves
        xor bx, bx
        mov ss, bx
        mov sp, BIOS_LOAD
        mov ds, bx
        mov es, bx
        sti
        cld
        jmp 0x0000:.canonical           ; CS = 0, whichever way the jump came
.canonical:
        mov [part_lba], ax
        mov [part_lba + 2], cx
        mov [boot_drive], dl
        call bios_uart_init
        mov si, msg_boot
        call bios_puts
        call bios_geometry              ; DL = the drive: geo_spt and geo_heads
        mov si, msg_geometry
        jc boot_fail
        mov ax, BOOT_AREA_SECTOR        ; DX:AX = the boot area's first sector on the disk
        xor dx, dx
        add ax, [part_lba]
        adc dx, [part_lba + 2]
        mov cx, STAGE2_SECTORS
        mov bx, STAGE2_AT
        call boot_read                  ; (ES moves on: put back below)
        xor ax, ax
        mov es, ax
        mov si, msg_no_stage2           ; an empty boot area reads as zeros
        cmp word [STAGE2_AT], STAGE2_MAGIC_LO
        jne boot_fail
        cmp word [STAGE2_AT + 2], STAGE2_MAGIC_HI
        jne boot_fail
        jmp stage2_main

; boot_fail: say what is wrong, after "perdiaOS boot: ", and stop. The second stage stops here too.
;   in:  SI = the reason
;   Does not return.
boot_fail:
        push si
        mov si, msg_fail
        call bios_puts
        pop si
        call bios_puts
.halt:  cli
        hlt
        jmp .halt                       ; a non-maskable interrupt can end a hlt: stop again

msg_boot            db 13, 10, "perdiaOS boot", 13, 10, 0
msg_fail            db 13, 10, "perdiaOS boot: ", 0
msg_geometry        db "the BIOS gives no geometry for the disk", 0
msg_no_stage2       db "no second stage in the boot area", 0
msg_read_error      db "disk read error ", 0
msg_far             db "a block past cylinder 1023", 0

        times SECTOR_SIZE - 2 - ($ - $$) db 0
        dw 0xAA55                       ; the MBR checks these two bytes before it jumps here

; ---------------------------------------------------------------------------------------------------------------
; The boot block's second sector: reading the disk, printing, and the variables the second stage shares.

; boot_read: read CX sectors from LBA DX:AX into ES:BX and on, as few int 13h calls as the disk allows. One call reads
; at most to the end of a track (a BIOS need not go on to the next head), and never across a 64 KB line of physical
; memory: the PS/2's disk controller moves the data by DMA, whose address counter has 16 bits (with a page register
; above them, which does not count up), so a transfer that crossed the line would wrap round inside its page
; (int 13h then refuses it with error 09h). Each read is tried READ_TRIES times, with a reset of the controller
; between tries. ES is moved on past what was read (32 paragraphs a sector) and BX kept, so a read may fill more than
; 64 KB.
;   in:  DX:AX = the first sector's LBA, CX = the sectors (0 reads nothing), ES:BX = where to (on a 512-byte boundary)
;   out: ES moved on past the sectors. A read that fails every try, or a sector past cylinder 1023, does not
;        return: it says so and stops
boot_read:
        push ax
        push cx
        push dx
        push si
        mov [rd_lba], ax
        mov [rd_lba + 2], dx
        mov [rd_left], cx
.next:  cmp word [rd_left], 0
        je .done
        call boot_dma_room              ; AX = sectors before the 64 KB line
        mov [rd_count], ax
        mov ax, [rd_lba]
        mov dx, [rd_lba + 2]
        call bios_lba_chs               ; CX, DH for int 13h; AX = sectors to the track's end
        mov si, msg_far
        jc boot_fail
        cmp ax, [rd_count]
        jae .track
        mov [rd_count], ax
.track: mov ax, [rd_left]
        cmp ax, [rd_count]
        jae .count
        mov [rd_count], ax              ; rd_count = the smallest of the three
.count: mov dl, [boot_drive]            ; (int 13h keeps CX and DX through both calls)
        mov si, READ_TRIES
.try:   mov al, [rd_count]
        mov ah, BIOS_DISK_READ
        int BIOS_DISK
        jnc .read
        mov [rd_error], ah              ; the BIOS's status: 01h bad command, 04h sector not found, 09h DMA line...
        mov ah, BIOS_DISK_RESET
        int BIOS_DISK
        dec si
        jnz .try
        jmp boot_read_error
.read:  mov ax, [rd_count]
        add [rd_lba], ax
        adc word [rd_lba + 2], 0
        sub [rd_left], ax
        mov cl, 5                       ; 32 paragraphs (512 bytes) a sector
        shl ax, cl
        mov cx, es
        add cx, ax
        mov es, cx
        jmp .next
.done:  pop si
        pop dx
        pop cx
        pop ax
        ret

; boot_dma_room: how many sectors fit at ES:BX before the next 64 KB line of physical memory (boot_read).
;   in:  ES:BX = the buffer (on a 512-byte boundary)
;   out: AX = the sectors, 1 to BIOS_READ_LIMIT
boot_dma_room:
        push cx
        mov ax, es
        mov cl, 4
        shl ax, cl                      ; the low 16 bits of ES * 16 (the bits above are the DMA page)
        add ax, bx                      ; the low 16 bits of the physical address
        neg ax                          ; bytes to the line; 0 when the buffer starts on it
        jz .whole
        mov cl, 9
        shr ax, cl                      ; in sectors (the buffer is on a sector boundary: no part sector)
        jmp .done
.whole: mov ax, BIOS_READ_LIMIT
.done:  pop cx
        ret

; boot_read_error: say "disk read error" and the BIOS's status byte in hex, and stop.
;   in:  rd_error = the status
;   Does not return.
boot_read_error:
        mov si, msg_fail
        call bios_puts
        mov si, msg_read_error
        call bios_puts
        mov al, [rd_error]
        call boot_hex8
        mov si, msg_hex
        call bios_puts
        jmp boot_fail.halt

; boot_hex8: a byte as two hex digits, on the screen and COM1.
;   in:  AL = the byte
;   out: nothing
boot_hex8:
        push ax
        push cx
        mov ah, al
        mov cl, 4
        shr al, cl
        call .digit
        mov al, ah
        and al, 0x0F
        call .digit
        pop cx
        pop ax
        ret
.digit: add al, '0'
        cmp al, '9'
        jbe .put
        add al, 'A' - '9' - 1
.put:   jmp bios_putc

%include "boot/bios.inc"

msg_hex             db "h", 0

; The variables the second stage shares (initial values in the file: the MBR loaded this whole block).
part_lba            dd 0                ; the partition's first sector
boot_drive          db 0                ; the BIOS drive: 80h
rd_error            db 0                ; boot_read's last BIOS status
rd_lba              dd 0                ; boot_read: the next sector
rd_left             dw 0                ;   sectors still to read
rd_count            dw 0                ;   sectors in this call
geo_spt             dw 0                ; the BIOS's geometry (bios_geometry)
geo_heads           dw 0

        times BOOT_BLOCK_SIZE - ($ - $$) db 0   ; past 1 KB "times" goes negative: NASM stops with an error

; ---------------------------------------------------------------------------------------------------------------
%include "boot/pfsload.inc"
