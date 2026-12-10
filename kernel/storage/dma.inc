; kernel/storage/dma.inc: the 8237 DMA controller, channels 2 (the floppy controller's) and 3 (the PS/2's XTA disk's).
;
; Job: set up a DMA transfer between a disk controller and a buffer in memory. DMA (direct memory access) lets a
; device move data to or from memory without the CPU: the device raises its DMA request line for each byte, and
; the 8237 puts the byte's address on the bus and moves it. The CPU tells the 8237, before the transfer, where the
; buffer is, how many bytes to move, and which way; when the count runs out the 8237 raises TC (terminal count),
; which tells the device the transfer is complete (the floppy controller then ends its command).
;
; An AT has two 8237s: the first (ports 00h-0Fh) does 8-bit transfers on channels 0-3; the floppy controller is
; wired to channel 2, the PS/2 Model 30-286's XTA hard disk controller to channel 3 (kernel/storage/xta.inc). Its
; registers:
;   04h  channel 2's address (16 bits, written low byte then high byte); channel n's is at 2n (3: 06h)
;   05h  channel 2's count, minus one (16 bits, low then high); channel n's at 2n + 1 (3: 07h)
;   0Ah  single mask: bits 0-1 a channel, bit 2 set = masked (the channel ignores its device), clear = unmasked
;   0Bh  mode: bits 0-1 the channel, bits 2-3 the direction (01 = WRITE: from the device into memory; 10 = READ:
;        from memory to the device), bit 4 auto-initialise, bit 5 count the address down, bits 6-7 the mode (01 =
;        single: one byte for each request)
;   0Ch  writing anything clears the flip-flop that says whether the low or the high byte comes next
;   81h  channel 2's page register: bits 16-23 of the address (a separate chip, the 74LS612, on an AT); channel 3's
;        is 82h (the page registers are not in the channels' order: dma_pages)
; The 8237 counts only the low 16 bits of the address; the page register does not count. So a transfer must not
; cross a 64 KB boundary (a physical address that is a multiple of 10000h): the address would wrap to the start of
; the same 64 KB page instead of going on. The page register's 8 bits reach 16 MB, so the buffer must be below
; 16 MB. The disks' one buffer is the TRACK BUFFER (disk_track, kernel/storage/disk.inc), in the kernel's tables
; (KTAB_SEG, kernel/pm/gdt.inc: physical 90000h on, inside the page 90000h-9FFFFh, which tests/check_layout.py
; checks): a whole run of sectors (up to a cylinder of a 1.44 MB disk, 18 KB) goes there in one transfer, and the
; block cache copies it out. dma_setup_read checks the boundary anyway and stops the kernel if it is ever crossed.
; It is in the storage segment (kernel/storage/storage.inc), with the driver that uses it.
;
; The sound card uses channel 1 of this 8237, and channel 5 of the second one (16-bit transfers), both in
; auto-initialise mode over a ring in the kernel's tables: kernel/drivers/sb16.inc sets them up itself.

DMA_SINGLE_MASK     equ 0x0A
DMA_MODE            equ 0x0B
DMA_CLEAR_FLIPFLOP  equ 0x0C
DMA_CHANNEL_FLOPPY  equ 2
DMA_CHANNEL_XTA     equ 3
DMA_CHANNEL_MASK    equ 0x03            ; the mode's and the single mask's bits 0-1: the channel
DMA_MASK_SET        equ 0x04            ; single mask: bit 2 set masks the channel in bits 0-1
DMA_MODE_SINGLE_WRITE equ 0x44          ; single mode, address counts up, no auto-initialise, device to memory
DMA_MODE_SINGLE_READ equ 0x48           ; the same, memory to device (a disk's write)

        section .storage
; Each channel's page register (channels 0-3).
dma_pages           db 0x87, 0x83, 0x81, 0x82

; dma_setup_read: make channel 2 ready to move bytes from the floppy controller into a buffer. The transfer runs
; when the controller asks for it (its READ DATA command); the channel is unmasked at the end.
;   in:  DL:AX = the buffer's physical address (24 bits), CX = the number of bytes (1 to 65536 - the buffer's offset
;        in its 64 KB page)
;   out: nothing
dma_setup_read:
        push bx
        mov bl, DMA_MODE_SINGLE_WRITE | DMA_CHANNEL_FLOPPY
        call dma_setup
        pop bx
        ret

; dma_setup_write: make channel 2 ready to move bytes from a buffer to the floppy controller (its WRITE DATA, step 11c).
;   in:  DL:AX = the buffer's physical address (24 bits), CX = the number of bytes
;   out: nothing
dma_setup_write:
        push bx
        mov bl, DMA_MODE_SINGLE_READ | DMA_CHANNEL_FLOPPY
        call dma_setup
        pop bx
        ret

; dma_setup: make a channel of the first 8237 ready for a transfer, which runs when the device asks for it; the
; channel is unmasked at the end.
;   in:  BL = the mode (DMA_MODE_SINGLE_WRITE: device to memory, or DMA_MODE_SINGLE_READ) with the channel (0-3) in
;        its bits 0-1, DL:AX = the buffer's physical address (24 bits), CX = the number of bytes (1 to 65536 - the
;        buffer's offset in its 64 KB page)
;   out: nothing
dma_setup:
        push ax
        push bx
        push cx
        push dx
        push di
        mov di, ax                      ; the last byte must be in the same 64 KB page
        dec cx                          ; the 8237 is given the count minus one
        add di, cx
        jnc .fits
        mov si, msg_dma_boundary
        KCALL kernel_panic
.fits:  mov di, ax                      ; DI = the address's low 16 bits
        mov al, bl
        and al, DMA_CHANNEL_MASK
        or al, DMA_MASK_SET
        out DMA_SINGLE_MASK, al         ; masked while it is set up
        out DMA_CLEAR_FLIPFLOP, al      ; the next byte written is a low byte
        mov al, bl
        out DMA_MODE, al
        mov al, dl                      ; the page register's byte, from the table by the channel
        and bx, DMA_CHANNEL_MASK        ; BX = the channel
        mov dl, [cs:dma_pages + bx]
        xor dh, dh
        out dx, al
        mov dx, bx                      ; DX = the channel's address port: 2n
        shl dx, 1
        mov ax, di
        out dx, al
        mov al, ah
        out dx, al
        inc dx                          ; its count port: 2n + 1
        out DMA_CLEAR_FLIPFLOP, al
        mov al, cl
        out dx, al
        mov al, ch
        out dx, al
        mov al, bl                      ; unmasked: it answers the controller's requests
        out DMA_SINGLE_MASK, al
        pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

        section .rodata
msg_dma_boundary    db "dma_setup: the buffer crosses a 64 KB boundary", 0