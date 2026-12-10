; boot/bios.inc: the BIOS routines the hard disk's loaders share (boot/mbr.asm, boot/pfsboot.asm).
;
; Job: what the MBR, the partition's boot block and the second stage all need before the kernel runs: COM1 set up
; and text written to the screen and to COM1 (the tests read COM1), the disk's geometry asked of the BIOS, and an LBA
; turned into the cylinder, head and sector that int 13h wants. Real mode, cpu 8086: nothing here may use a 286's
; instructions, so that an 8086 PC gets as far as the kernel's "needs an 80286" (CLAUDE.md, "Working rules").
;
; The including file defines COM1, and two words, geo_spt and geo_heads, which bios_geometry fills in and
; bios_lba_chs reads. DS = 0 in every caller, so a variable's offset is its address.
;
; Why the geometry is asked and not taken from the partition table: the CHS fields of a partition entry are written
; for one geometry (tools/pfs.py writes the PS/2's 900 x 15 x 17), but a BIOS may show the same disk with another one
; (QEMU's SeaBIOS translates a 112 MB disk to 16 heads and 63 sectors a track). The LBA fields mean the same on every
; machine, so the loaders read the LBA and work the CHS out from what this BIOS says. The PS/2's BIOS has no int 13h
; extensions (AH=42h, reads by LBA): CHS is the only way it reads, which limits a disk to 1024 cylinders.

BIOS_DISK           equ 0x13            ; int 13h: the BIOS's disk services
BIOS_DISK_RESET     equ 0x00            ;   AH=00h: reset the drive's controller
BIOS_DISK_READ      equ 0x02            ;   AH=02h: read AL sectors from CH/CL/DH to ES:BX
BIOS_DISK_PARAMS    equ 0x08            ;   AH=08h: the drive's geometry
BIOS_VIDEO          equ 0x10            ; int 10h: the BIOS's video services
BIOS_TELETYPE       equ 0x0E            ;   AH=0Eh: write AL at the cursor and move it on
CHS_SECTOR_MASK     equ 0x3F            ; CL bits 0-5: the sector (1-63)
CHS_CYLINDERS       equ 1024            ; a CHS address has 10 bits of cylinder
UART_LSR            equ 5               ; COM1 + 5: the line status register
UART_LSR_THRE       equ 0x20            ;   bit 5: the transmitter can take a byte

; bios_geometry: ask the BIOS for the drive's geometry (int 13h AH=08h) and keep the sectors per track and the
; heads in geo_spt and geo_heads. AH=08h gives DH = the last head (heads - 1) and CL bits 0-5 = the last sector
; (sectors count from 1, so that is the sectors per track); CH and CL bits 6-7 hold the last cylinder, not needed
; here. Some BIOSes set ES:DI to a floppy's parameter table on this call: both are kept.
;   in:  DL = the drive
;   out: CF clear; or CF set when the BIOS does not know the drive (or says it has no sectors)
bios_geometry:
        push ax
        push bx
        push cx
        push dx
        push di
        push es
        mov ah, BIOS_DISK_PARAMS
        int BIOS_DISK
        jc .done
        and cx, CHS_SECTOR_MASK
        stc
        jz .done                        ; 0 sectors a track: not a disk the loaders can read
        mov [geo_spt], cx
        mov al, dh
        xor ah, ah
        inc ax                          ; 1 to 256 heads
        mov [geo_heads], ax
        clc
.done:  pop es
        pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; bios_lba_chs: where sector LBA is as int 13h addresses it, from geo_spt and geo_heads:
;   sector   = LBA % spt + 1            (sectors count from 1)
;   head     = (LBA / spt) % heads
;   cylinder = (LBA / spt) / heads
; The LBA is 32 bits, more than one DIV takes: an 8086 divides DX:AX by a word only when the quotient fits a word.
; So each division is done in two, high word first, as by hand: the high word's remainder goes in front of the low
; word, and both quotients together make the 32-bit result.
;   in:  DX:AX = the LBA
;   out: CF clear, CH = the cylinder's low 8 bits, CL = the sector (bits 0-5) and the cylinder's bits 8-9 (bits 6-7),
;        DH = the head, AX = the sectors from this one to the end of its track (it included); DL is lost.
;        Or CF set when the cylinder is 1024 or more, out of a CHS address's reach
bios_lba_chs:
        push bx
        mov bx, ax
        mov ax, dx
        xor dx, dx
        div word [geo_spt]              ; AX = the track's high word, DX = the remainder so far
        mov cx, ax
        mov ax, bx
        div word [geo_spt]              ; AX = the track's low word, DX = sector - 1
        push dx
        mov bx, ax                      ; CX:BX = the track
        mov ax, cx
        xor dx, dx
        div word [geo_heads]            ; AX = the cylinder's high word: must be 0
        test ax, ax
        jnz .far
        mov ax, bx
        div word [geo_heads]            ; AX = the cylinder, DX = the head
        cmp ax, CHS_CYLINDERS
        jae .far
        pop cx                          ; CX = sector - 1
        mov bx, [geo_spt]
        sub bx, cx                      ; BX = the sectors left on the track, this one included
        inc cx                          ; CL = the sector
        mov dh, dl                      ; DH = the head
        mov ch, al                      ; CH = the cylinder's low 8 bits
        ror ah, 1                       ; its bits 8 and 9 go to CL's bits 6 and 7
        ror ah, 1
        and ah, 0xC0
        or cl, ah
        mov ax, bx
        pop bx
        clc
        ret
.far:   pop cx
        pop bx
        stc
        ret

; bios_uart_init: COM1 to 9600 bits per second, 8 data bits, no parity, 1 stop bit, no interrupts, as the floppy's
; boot sector sets it (boot/boot.asm; kernel/console.inc explains each register). The loader before may have done
; it already: doing it again changes nothing.
;   in:  nothing
;   out: nothing
bios_uart_init:
        push ax
        push dx
        mov dx, COM1 + 1                ; interrupts off
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF       ; DH is already 03h: only DL changes
        mov al, 0x80                    ; DLAB on: ports +0 and +1 become the speed divisor
        out dx, al
        mov dl, COM1 & 0xFF
        mov al, 12                      ; 115200 / 12 = 9600
        out dx, al
        inc dx
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF
        mov al, 0x03                    ; 8N1, DLAB off
        out dx, al
        pop dx
        pop ax
        ret

; bios_putc: one character on the screen (int 10h teletype) and on COM1.
;   in:  AL = the character
;   out: nothing
bios_putc:
        push ax
        push bx
        push dx
        push ax
        mov ah, BIOS_TELETYPE
        mov bx, 0x0007                  ; page 0, grey (used in graphics modes only)
        int BIOS_VIDEO
        mov dx, COM1 + UART_LSR
.wait:  in al, dx
        test al, UART_LSR_THRE
        jz .wait
        mov dl, COM1 & 0xFF
        pop ax
        out dx, al
        pop dx
        pop bx
        pop ax
        ret

; bios_puts: a zero-terminated string on the screen and on COM1.
;   in:  DS:SI = the string
;   out: nothing
bios_puts:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call bios_putc
        jmp .next
.done:  pop si
        pop ax
        ret
