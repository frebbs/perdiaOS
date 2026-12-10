; boot/boot.asm: the perdiaOS boot sector.
;
; Job: load the kernel and start it. The BIOS reads the first 512-byte sector of the disk (cylinder 0, head 0,
; sector 1) to 0000:7C00, checks that its last two bytes are 55h AAh, and jumps to it. This sector then:
;   1. sets the segment registers and a stack (the BIOS promises almost nothing about them),
;   2. sets up COM1 so that what it prints also goes out of the serial port (the tests read it there),
;   3. reads the disk's root directory and finds the file KERNEL.BIN in it,
;   4. reads the File Allocation Table and follows the file's chain of clusters, loading each to 1000:0000 onwards,
;   5. jumps to the kernel with the boot drive in DL.
; The chain is checked as it is followed, since a damaged disk could make it run anywhere: every cluster must lie
; inside the volume (2 to its cluster count + 1), and the kernel must end below KERNEL_END_SEG:0000, the most the
; kernel's layout allows. Either fault stops the machine with "bad KERNEL.BIN" (tests/chain_test.py makes such disks).
; The directory entry's size is NOT compared with what was loaded: the 32-bit compare does not fit in this sector, and
; the two checks above already bound every chain, a chain with no end included.
; Nothing here knows the disk's size: every number comes from the BIOS Parameter Block below (docs/DISK.md).
;
; The CPU is in REAL MODE, as an 8086 is: 16-bit registers, and 1 MB of memory reached through SEGMENTS. An address is
; written segment:offset and means segment * 16 + offset, so 0000:7C00 and 07C0:0000 are the same byte (7C00h).
;
; Memory while this runs:
;   0000:0000  the interrupt vector table, 0000:0400 the BIOS data area (both the BIOS's)
;   0000:7C00  this sector; the stack grows DOWN from just below it
;   0000:7E00  BUFFER: first the root directory, then the FAT
;   1000:0000  the kernel, 64 KB above the bottom of memory, up to KERNEL_END_SEG:0000 at most
;
; "cpu 8086" makes NASM refuse any instruction a real 8086 lacks (push imm, pusha, shr by more than 1...).

        cpu 8086
        bits 16
        org 0x7C00                  ; the address the BIOS loads us at: labels below count from here

COM1            equ 0x3F8           ; the first serial port's base I/O port on every PC
BUFFER          equ 0x7E00          ; the 512 bytes after this sector, and on: a work area for directory and FAT
KERNEL_SEG      equ 0x1000          ; the kernel's segment: it starts at physical 10000h
; KERNEL.BIN may reach up to 30000h and no further: it is the kernel's 64 KB and its storage segment's code, and the
; kernel copies that code to STORAGE_LOAD (30000h, kernel/storage/gate.inc) before it is overwritten; the kernel.layout
; test holds the file below that line. 128 KB, well below the video memory at A0000h.
KERNEL_END_SEG  equ 0x3000
%if KERNEL_END_SEG & 0xFF
%error "KERNEL_END_SEG must be a multiple of 100h: the loop compares its high byte only"
%endif

; ---------------------------------------------------------------------------------------------------------------
; The first three bytes must be a jump over the BIOS Parameter Block (BPB) that follows: DOS-era BIOSes and every
; FAT reader expect the BPB at byte 11. "jmp short" is 2 bytes, the "nop" makes 3.
        jmp short start
        nop

; The BPB describes the disk: tools/mkimage.py reads these same bytes to lay the disk out, so the geometry is written
; down once, here. This is a 720 KB 3.5" double-density floppy: 80 cylinders * 2 heads * 9 sectors * 512 bytes.
oem_name            db "PERDIAOS"   ; 8 bytes, any text
bytes_per_sector    dw 512
sectors_per_cluster db 2            ; FAT12 hands files out in clusters of 1 KB
reserved_sectors    dw 1            ; sectors before the first FAT: just this one
fat_count           db 2            ; two copies of the File Allocation Table
root_entries        dw 112          ; 112 * 32 bytes = 7 sectors of root directory
total_sectors       dw 1440         ; 80 * 2 * 9
media_descriptor    db 0xF9         ; F9h: 3.5" 720 KB (also the first byte of each FAT)
sectors_per_fat     dw 3
sectors_per_track   dw 9
head_count          dw 2
hidden_sectors      dd 0
total_sectors_32    dd 0            ; only used when total_sectors is 0 (disks over 32 MB)
; The "extended" BPB, from DOS 4 on:
drive_number        db 0            ; the boot code stores the BIOS drive it came from here (DL)
                    db 0            ; reserved
ext_signature       db 0x29         ; 29h says the three fields below are present
volume_id           dd 0x20261207   ; a serial number; any value
volume_label        db "PERDIAOS   " ; 11 bytes, padded with spaces
fs_type             db "FAT12   "   ; 8 bytes; a label only, nothing reads it to decide

; ---------------------------------------------------------------------------------------------------------------
start:
        ; Interrupts off while the stack is moved: an interrupt between "mov ss" and "mov sp" would push onto a
        ; half-made stack.
        cli
        xor ax, ax                  ; xor a register with itself: a short way of writing 0
        mov ds, ax                  ; DS, ES, SS = segment 0, so an offset is also the physical address
        mov es, ax
        mov ss, ax
        mov sp, 0x7C00              ; the stack's top: it grows down from just below this sector
        sti

        ; Some BIOSes jump to 07C0:0000 instead of 0000:7C00. A far jump to our own next line sets CS to 0 so the
        ; offsets NASM computed from "org 0x7C00" are right whichever way we came in.
        jmp 0x0000:canonical
canonical:
        mov [drive_number], dl      ; the BIOS passes the drive it booted from in DL (00h = floppy A:)
        cld                         ; string instructions (lodsb, cmpsb) count upwards
        call uart_init
        mov si, msg_boot
        call print_string

        ; Where the disk's parts start, in sectors from its first one (an LBA, a "logical block address"):
        ;   root directory = reserved sectors + the FAT copies;  data area (cluster 2) = root directory + its size.
        mov al, [fat_count]
        cbw                         ; AX = AL (AH = 0, as AL < 128)
        mul word [sectors_per_fat]  ; AX = sectors in all the FATs (DX:AX, DX is 0)
        add ax, [reserved_sectors]
        mov bx, ax                  ; BX = the root directory's first sector
        mov ax, [root_entries]
        mov cl, 4
        shr ax, cl                  ; 16 entries of 32 bytes in a sector: AX = the root directory's sectors
        mov cx, ax
        add ax, bx
        mov [data_lba], ax          ; the data area's first sector, which holds cluster 2

        ; Read the whole root directory into BUFFER.
        mov ax, bx
        mov bx, BUFFER
        call read_sectors           ; it moves ES on past what it read: put it back
        xor ax, ax
        mov es, ax

        ; Look at each 32-byte entry for the 11-byte name "KERNEL  BIN" (8.3 names are stored padded, no dot).
        mov cx, [root_entries]
        mov di, BUFFER
.find:  push cx
        push di
        mov si, kernel_name
        mov cx, 11
        repe cmpsb                  ; compare DS:SI with ES:DI while they are equal, at most CX bytes
        pop di
        pop cx
        je .found
        add di, 32
        loop .find
        mov si, msg_no_kernel
        jmp fail
.found: push word [di + 26]         ; the entry's first cluster (bytes 26-27)

        ; Read the first copy of the FAT into BUFFER, over the directory: it says where each cluster goes next.
        mov ax, [reserved_sectors]
        mov cx, [sectors_per_fat]
        mov bx, BUFFER
        call read_sectors

        ; How many clusters the volume has: the sectors after the data area's start, in whole clusters. DI keeps it for
        ; the loop below (nothing there touches DI). The difference fits in 15 bits on any floppy, so CWD makes DX 0.
        mov ax, [total_sectors]
        sub ax, [data_lba]
        cwd
        mov cl, [sectors_per_cluster] ; CH is 0: read_sectors returns with CX = 0
        div cx
        xchg ax, di                 ; DI = the cluster count (XCHG with AX is one byte, MOV two)

        ; Load the file one cluster at a time, at KERNEL_SEG:0000 and up. read_sectors moves ES on by 512 bytes for
        ; every sector it reads, so BX stays 0 and the kernel may be bigger than 64 KB.
        mov ax, KERNEL_SEG
        mov es, ax
        xor bx, bx
        pop ax                      ; AX = the first cluster
.load:  push ax
        dec ax                      ; cluster N starts at data_lba + (N - 2) * sectors_per_cluster
        dec ax
        cmp ax, di                  ; N - 2 must be below the count. Unsigned: for N = 0 or 1, N - 2 is FFFEh or FFFFh,
        jae .bad                    ; so this one compare refuses those too
        mov dx, es
        cmp dh, KERNEL_END_SEG >> 8 ; the next cluster must start below the ceiling (ES moves on by whole clusters
        jae .bad                    ; from 1000h, so it then ends at the ceiling at the most)
        mov cl, [sectors_per_cluster] ; CH is 0: read_sectors leaves CX = 0, and so does the odd entry's shift
        mul cx                      ; AX = (N - 2) * sectors_per_cluster; CX still holds sectors_per_cluster
        add ax, [data_lba]
        call read_sectors
        pop ax

        ; The next cluster. A FAT12 entry is 12 bits, so two entries share three bytes: entry N is the word at
        ; byte N * 3 / 2, its low 12 bits when N is even and its high 12 bits when N is odd.
        mov si, ax
        shr si, 1
        add si, ax                  ; SI = N * 3 / 2 (rounded down)
        mov dx, [BUFFER + si]
        test al, 1
        jz .even
        mov cl, 4
        shr dx, cl
.even:  and dx, 0x0FFF
        mov ax, dx
        cmp ax, 0x0FF8              ; FF8h-FFFh: the end of the chain
        jb .load

        mov si, msg_jump
        call print_string
        mov dl, [drive_number]      ; the kernel is told where it came from, as we were
        jmp KERNEL_SEG:0x0000
.bad:   mov si, msg_bad_kernel
        jmp fail

; ---------------------------------------------------------------------------------------------------------------
; read_sectors: read CX sectors starting at LBA AX into ES:BX, one at a time, moving ES on by 512 bytes (20h
; paragraphs) after each. The BIOS (int 13h AH=02h) wants a cylinder, head and sector, not an LBA:
;   sector   = LBA % sectors_per_track + 1      (sectors count from 1)
;   head     = (LBA / sectors_per_track) % head_count
;   cylinder = (LBA / sectors_per_track) / head_count
; A floppy read can fail while the motor spins up, so each read is tried 3 times, with a drive reset in between.
; Clobbers AX, CX, DX; moves ES on; keeps BX.
read_sectors:
.next:  push ax
        push cx
        xor dx, dx
        div word [sectors_per_track] ; AX = LBA / sectors_per_track, DX = the remainder
        mov cl, dl
        inc cl                      ; CL bits 0-5: the sector
        xor dx, dx
        div word [head_count]       ; AX = the cylinder, DX = the head
        mov ch, al                  ; CH: the cylinder's low 8 bits
        ror ah, 1                   ; the cylinder's bits 8 and 9 go to CL's bits 6 and 7
        ror ah, 1
        and ah, 0xC0
        or cl, ah
        mov dh, dl                  ; DH: the head
        mov dl, [drive_number]      ; DL: the drive
        mov si, 3                   ; tries left
.try:   mov ax, 0x0201              ; AH = 02h read, AL = 1 sector
        int 0x13                    ; carry set on failure
        jnc .done
        xor ah, ah                  ; AH = 00h: reset the drive, then try again
        int 0x13
        dec si
        jnz .try
        mov si, msg_disk_error
        jmp fail
.done:  mov ax, es
        add ax, 0x20
        mov es, ax
        pop cx
        pop ax
        inc ax
        loop .next
        ret

; fail: print the message at SI, then stop for good.
fail:   call print_string
halt:   cli
        hlt
        jmp halt                    ; hlt can still end on a non-maskable interrupt; stop again

; uart_init: COM1 to 9600 bits per second, 8 data bits, no parity, 1 stop bit, no interrupts (kernel/console.inc
; explains each register). Clobbers AX, DX.
uart_init:
        mov dx, COM1 + 1            ; interrupts off
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF   ; DH is already 03h: only DL changes
        mov al, 0x80                ; DLAB on: ports +0 and +1 become the speed divisor
        out dx, al
        mov dl, COM1 & 0xFF
        mov al, 12                  ; 115200 / 12 = 9600
        out dx, al
        inc dx
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF
        mov al, 0x03                ; 8N1, DLAB off
        out dx, al
        ret

; print_string: the zero-terminated string at DS:SI, on screen (int 10h teletype) and on COM1. Clobbers AX, BX, DX, SI.
print_string:
.next:  lodsb
        test al, al
        jz .done
        mov ah, 0x0E
        mov bx, 0x0007
        push ax
        int 0x10
        pop ax
        mov ah, al
        mov dx, COM1 + 5            ; line status: bit 5 set when the chip can take a byte
.wait:  in al, dx
        test al, 0x20
        jz .wait
        mov dl, COM1 & 0xFF
        mov al, ah
        out dx, al
        jmp .next
.done:  ret

; ---------------------------------------------------------------------------------------------------------------
kernel_name     db "KERNEL  BIN"
msg_boot        db 13, 10, "perdiaOS boot", 13, 10, 0
msg_jump        db "kernel loaded", 13, 10, 0
msg_no_kernel   db "no KERNEL.BIN", 0
msg_bad_kernel  db "bad KERNEL.BIN", 0
msg_disk_error  db "disk error", 0
data_lba        dw 0

; Pad to 510 bytes, then the two-byte signature the BIOS checks. If the code grows past 510 bytes, "times" gets a
; negative count and NASM stops with an error: the sector cannot silently overflow.
        times 510 - ($ - $$) db 0
        dw 0xAA55                   ; stored little-endian: 55h then AAh
