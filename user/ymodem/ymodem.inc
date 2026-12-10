; user/ymodem/ymodem.inc: YMODEM over /dev/ttyS0: what /bin/rx (receive a file) and /bin/tx (send one) share.
;
; Job: the protocol's constants and its small steps: opening the serial device, reading a byte with a timeout,
; writing bytes, and the CRC of a block (lib/crc16.inc). docs/LINK.md describes the protocol in full; in short:
; Decided 2026-12-07: files move over the serial link by YMODEM (Chuck Forsberg, 1985), as BBSes and Kermit-era
; machines moved them: XMODEM's blocks with a CRC-16, 1024-byte blocks, and a first block (number 0) that carries
; the file's name and its true LENGTH, so the receiver cuts the padding (1Ah) of the last block off. One file a
; transfer ("batch" of one). The receiver drives it: it sends "C" to ask for CRC blocks, and answers each block with
; ACK (good) or NAK (send it again); two CANs from either side cancel.
;   block:  SOH (128 bytes) or STX (1024), its number (mod 256), 255 - its number, the bytes, the CRC (high byte first)
;   flow:   receiver C; sender block 0 (name, 0, length in decimal, 0, zeros); receiver ACK, C; blocks 1, 2, ... each
;           answered ACK or NAK; sender EOT; receiver ACK, C; sender an empty block 0 (no more files); receiver ACK.
; /dev/ttyS0 gives the timeout: a read that waits one second for nothing returns 0 (kernel/fs/ttys.inc). The
; host's side is tools/perdia_link.py; standard YMODEM programs (lrzsz's sb and rb) speak it too.
; Needs lib/crc16.inc, included by the program after the C library.

YM_SOH              equ 0x01            ; a block of 128 bytes follows
YM_STX              equ 0x02            ; a block of 1024 bytes follows
YM_EOT              equ 0x04            ; the end of the file
YM_ACK              equ 0x06
YM_NAK              equ 0x15
YM_CAN              equ 0x18            ; two in a row: cancelled
YM_CRC              equ 'C'             ; the receiver asks for blocks with a CRC
YM_PAD              equ 0x1A            ; what fills the last block (CP/M's end-of-file mark)
YM_BLOCK            equ 128
YM_BLOCK_1K         equ 1024
YM_HEAD             equ 3               ; SOH/STX, the number, its complement
YM_TAIL             equ 2               ; the CRC
YM_RETRIES          equ 10              ; tries of one step (or one-second silences) before giving up
YM_CAN_COUNT        equ 5               ; CANs sent to cancel (two are needed; more survive a lost byte)

        section .rodata
ym_device           db "/dev/ttyS0", 0

        section .bss
ym_fd               resw 1              ; /dev/ttyS0's descriptor
ym_byte             resb 1
ym_block            resb YM_HEAD + YM_BLOCK_1K + YM_TAIL    ; a block as it goes on the line

        section .text

; ym_open: open the serial device (the console then leaves COM1 alone until it is closed).
;   in:  nothing
;   out: CF clear; or CF set and AX = -errno (EBUSY when another program has it)
ym_open:
        push bx
        push cx
        mov bx, ym_device
        mov cx, O_RDWR
        call open
        jc .done
        mov [ym_fd], ax
.done:  pop cx
        pop bx
        ret

; ym_close: close the serial device: COM1 is the console's again.
;   in:  nothing
;   out: nothing
ym_close:
        push ax
        push bx
        mov bx, [ym_fd]
        call close
        pop bx
        pop ax
        ret

; ym_getc: the next byte from the line, waiting at most a second (the device's timeout).
;   in:  nothing
;   out: CF clear and AL = the byte; or CF set when none came (or the read failed)
ym_getc:
        push bx
        push cx
        push dx
        mov bx, [ym_fd]
        mov cx, ym_byte
        mov dx, 1
        call read
        jc .none
        test ax, ax
        jz .none
        mov al, [ym_byte]
        clc
        jmp .done
.none:  stc
.done:  pop dx
        pop cx
        pop bx
        ret

; ym_read: exactly CX bytes from the line, with no silence of a second between them.
;   in:  DI = where they go, CX = how many
;   out: CF clear; or CF set when the line fell silent first
ym_read:
        push ax
        push bx
        push cx
        push dx
        push di
        mov bx, [ym_fd]
.more:  jcxz .done
        mov dx, cx
        push cx
        mov cx, di
        call read
        pop cx
        jc .short
        test ax, ax
        jz .short
        add di, ax
        sub cx, ax
        jmp .more
.short: stc
        jmp .out
.done:  clc
.out:   pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ym_putc: send one byte.
;   in:  AL = the byte
;   out: nothing
ym_putc:
        push ax
        push bx
        push cx
        push dx
        mov [ym_byte], al
        mov bx, [ym_fd]
        mov cx, ym_byte
        mov dx, 1
        call write
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ym_cancel: tell the other side the transfer is over: YM_CAN_COUNT CANs.
;   in:  nothing
;   out: nothing
ym_cancel:
        push ax
        push cx
        mov cx, YM_CAN_COUNT
        mov al, YM_CAN
.next:  call ym_putc
        loop .next
        pop cx
        pop ax
        ret

; ym_is_cancel: a CAN has been read: is the next byte another (the other side cancelled)?
;   in:  nothing
;   out: CF set when it is; else CF clear
ym_is_cancel:
        push ax
        call ym_getc
        jc .no
        cmp al, YM_CAN
        jne .no
        stc
        jmp .done
.no:    clc
.done:  pop ax
        ret

; ym_crc: the CRC of a block's bytes.
;   in:  CX = the block's size (YM_BLOCK or YM_BLOCK_1K); its bytes at ym_block + YM_HEAD
;   out: AX = their CRC
ym_crc:
        push si
        xor ax, ax
        mov si, ym_block + YM_HEAD
        call crc16_update
        pop si
        ret
