; boot/mbr.asm: the hard disk's master boot record: find the active partition and start its boot block.
;
; Job: the BIOS reads the first sector of the hard disk (cylinder 0, head 0, sector 1: the MBR) to 0000:7C00, checks
; its last two bytes are 55h AAh, and jumps to it with DL = the drive (80h, the first hard disk). This code:
;   1. moves itself out of the way, to 0000:0600, because the partition's boot block must be loaded where it was;
;   2. looks in the partition table (four entries of 16 bytes at byte 446; docs/PFS.md, "The partition table") for
;      the entry marked active (80h);
;   3. reads that partition's first two sectors (pfs's block 0, the boot block: boot/pfsboot.asm) to 0000:7C00, by
;      the entry's LBA turned into cylinder, head and sector with the geometry the BIOS gives (boot/bios.inc);
;   4. checks they end their first sector with 55h AAh, as any boot sector must, and jumps to them with DL = the
;      drive and DS:SI = the partition's entry (the convention of the PC's MBRs since DOS: the boot block learns
;      where its partition starts from the entry's LBA, bytes 8-11).
; When something is wrong it says what on the screen and on COM1, and stops:
;   "perdiaOS MBR: no active partition"      no entry is marked 80h (fdisk's "a" sets one: step 11e)
;   "perdiaOS MBR: disk read error"          the BIOS could not tell the geometry or read the sectors three times,
;                                            or the partition starts past cylinder 1023 (CHS cannot reach it)
;   "perdiaOS MBR: partition not bootable"   the boot block does not end its first sector with 55h AAh: the
;                                            partition has no loader (the installer has not written one)
;
; It knows nothing about pfs: any active partition with a boot block is started, as any PC's MBR does. tools/mkpfs.py
; (--mbr-code build/mbr.bin) and the installer (step 11e) put these 446 bytes before the partition table; the table
; and the 55h AAh are theirs, not this file's.
;
; Memory while this runs (real mode; DS = ES = SS = 0, so an offset is the physical address):
;   0000:0600  this code, moved here (512 bytes: the table after it, moved too)
;   0000:7C00  first this sector as the BIOS loaded it; then the partition's boot block, 1 KB, to 0000:7FFF
;   0000:0800  the MBR's few variables
;   below 7C00 the stack, growing down
;
; cpu 8086: the MBR may be started by any PC, and must get as far as saying what it found.

        cpu 8086
        bits 16
MBR_HOME            equ 0x0600          ; where the MBR moves itself: just above the BIOS's data area (0400-04FF)
BIOS_LOAD           equ 0x7C00          ; where the BIOS loaded the MBR, and where the boot block is to go
SECTOR_SIZE         equ 512
MBR_CODE_SIZE       equ 446             ; the code's room before the table
MBR_TABLE           equ MBR_HOME + MBR_CODE_SIZE
MBR_ENTRY_SIZE      equ 16
MBR_ENTRIES         equ 4
ENTRY_STATUS        equ 0               ; an entry's bytes: 80h active, 00h not
ENTRY_LBA           equ 8               ;   the first sector's LBA (32 bits)
PARTITION_ACTIVE    equ 0x80
BOOT_SIGNATURE      equ 0xAA55          ; 55h AAh, read as a little-endian word
BOOT_SIGNATURE_AT   equ BIOS_LOAD + SECTOR_SIZE - 2
BOOT_SECTORS        equ 2               ; pfs's block 0: 1 KB
READ_TRIES          equ 3
FIRST_HARD_DISK     equ 0x80
COM1                equ 0x3F8
; The variables are not in the 446 bytes, which are full: they are just past the moved sector (0800h), memory nothing
; else uses while the MBR runs.
MBR_VARS            equ MBR_HOME + SECTOR_SIZE
mbr_drive           equ MBR_VARS        ; byte: the boot drive
mbr_entry           equ MBR_VARS + 2    ; word: the active entry's address
geo_spt             equ MBR_VARS + 4    ; word: sectors per track, as the BIOS says (bios_geometry)
geo_heads           equ MBR_VARS + 6    ; word: heads

        org MBR_HOME                    ; the labels count from where the code runs after the move

; mbr_start: the BIOS jumps here (to 0000:7C00, or 07C0:0000 on some BIOSes).
;   in:  DL = the boot drive (80h); CS:IP = the sector at physical 7C00h
;   Does not return: it jumps to the partition's boot block, or stops with a message.
mbr_start:
        cli                             ; no interrupt while the stack moves
        xor ax, ax
        mov ss, ax
        mov sp, BIOS_LOAD               ; the stack grows down from below the sector
        mov ds, ax
        mov es, ax
        sti
        cld
        mov si, BIOS_LOAD               ; the sector, from where the BIOS put it to MBR_HOME: until the far jump,
        mov di, MBR_HOME                ; nothing here may use a label's address, which counts from MBR_HOME
        mov cx, SECTOR_SIZE / 2
        rep movsw
        jmp 0x0000:.moved               ; CS = 0, IP = the next line in the moved copy
.moved:
        test dl, dl                     ; a hard disk's number has bit 7 set; a BIOS that left something else in DL
        js .drive                       ; booted the first hard disk all the same
        mov dl, FIRST_HARD_DISK
.drive: mov [mbr_drive], dl
        call bios_uart_init

        mov si, MBR_TABLE               ; the first entry marked active
        mov cx, MBR_ENTRIES
.find:  cmp byte [si + ENTRY_STATUS], PARTITION_ACTIVE
        je .found
        add si, MBR_ENTRY_SIZE
        loop .find
        mov si, msg_no_active
        jmp mbr_fail
.found: mov [mbr_entry], si

        call bios_geometry              ; DL = the drive: geo_spt and geo_heads
        jc .read_error
        mov ax, [si + ENTRY_LBA]        ; DX:AX = the partition's first sector
        mov dx, [si + ENTRY_LBA + 2]
        mov bx, BIOS_LOAD
        mov cx, BOOT_SECTORS
.sector:
        call mbr_read                   ; one sector at a time: the two may be on two tracks
        jc .read_error
        add ax, 1
        adc dx, 0
        add bx, SECTOR_SIZE
        loop .sector

        mov si, msg_not_bootable
        cmp word [BOOT_SIGNATURE_AT], BOOT_SIGNATURE
        jne mbr_fail
        mov si, [mbr_entry]             ; the boot block's arguments: DS:SI = its entry, DL = the drive
        mov dl, [mbr_drive]
        jmp 0x0000:BIOS_LOAD
.read_error:
        mov si, msg_read_error
        jmp mbr_fail

; mbr_read: read one sector, trying READ_TRIES times with a reset of the controller in between.
;   in:  DX:AX = its LBA, ES:BX = where to (it must not cross a 64 KB line: the controller's DMA cannot)
;   out: CF clear; or CF set when every try failed or the sector is past CHS's reach
mbr_read:
        push ax
        push cx
        push dx
        push si
        call bios_lba_chs               ; CX, DH as int 13h wants them
        jc .done
        mov dl, [mbr_drive]             ; (int 13h keeps DL, the drive, through both calls)
        mov si, READ_TRIES
.try:   mov ax, (BIOS_DISK_READ << 8) | 1
        int BIOS_DISK
        jnc .done
        mov ah, BIOS_DISK_RESET
        int BIOS_DISK
        dec si
        jnz .try
        stc
.done:  pop si
        pop dx
        pop cx
        pop ax
        ret

; mbr_fail: say what is wrong, after "perdiaOS MBR: ", and stop.
;   in:  SI = the reason
;   Does not return.
mbr_fail:
        push si
        mov si, msg_mbr
        call bios_puts
        pop si
        call bios_puts
.halt:  cli
        hlt
        jmp .halt                       ; a non-maskable interrupt can end a hlt: stop again

%include "boot/bios.inc"

msg_mbr             db 13, 10, "perdiaOS MBR: ", 0
msg_no_active       db "no active partition", 0
msg_read_error      db "disk read error", 0
msg_not_bootable    db "partition not bootable", 0

; The code must leave the table's 64 bytes and the signature alone: past 446 bytes "times" gets a negative count and
; NASM stops with an error. The file is exactly the 446 bytes of code.
        times MBR_CODE_SIZE - ($ - $$) db 0
