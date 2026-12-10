; lib/crc16.inc: the CRC-16 that XMODEM and YMODEM put after each block (CRC-16/XMODEM: polynomial 1021h, start 0).
;
; Job: a check value over a block of bytes, so that the receiver of a file over the serial link sees when a byte
; was changed or lost on the way (docs/LINK.md). A CRC is the remainder of dividing the block, read as one long binary
; number, by a fixed polynomial (here x^16 + x^12 + x^5 + 1, written 1021h), in arithmetic where adding is XOR. Any
; change of one, two or an odd number of bits, and any burst of up to 16 changed bits, changes the remainder.
; Bit by bit that is eight shifts a byte; this file divides a whole byte at a time with a TABLE of the remainders of
; the 256 possible bytes (crc16_table), which NASM works out while it assembles, so nothing is counted by hand:
;   crc = (crc << 8) XOR table[(crc >> 8) XOR byte]
; The check value of the nine bytes "123456789" is 31C3h (the test of every CRC-16/XMODEM). Shared by programs
; (/bin/rx, /bin/tx); nothing here touches hardware or kernel state.

CRC16_POLY          equ 0x1021

        section .rodata
        align 2
crc16_table:
%assign crc16_byte 0
%rep 256
%assign crc16_value crc16_byte << 8
%rep 8
%if crc16_value & 0x8000
%assign crc16_value ((crc16_value << 1) ^ CRC16_POLY) & 0xFFFF
%else
%assign crc16_value (crc16_value << 1) & 0xFFFF
%endif
%endrep
        dw crc16_value
%assign crc16_byte crc16_byte + 1
%endrep

        section .text

; crc16_update: carry a CRC on over more bytes (start with AX = 0 for a new block).
;   in:  AX = the CRC so far, DS:SI = the bytes, CX = how many
;   out: AX = the CRC with them
crc16_update:
        push bx
        push cx
        push si
        jcxz .done
.next:  mov bl, ah                      ; the top byte of the CRC, XOR the next byte, picks the table's entry
        xor bl, [si]
        inc si
        xor bh, bh
        shl bx, 1
        mov ah, al                      ; the CRC shifted left by 8
        xor al, al
        xor ax, [crc16_table + bx]
        loop .next
.done:  pop si
        pop cx
        pop bx
        ret
