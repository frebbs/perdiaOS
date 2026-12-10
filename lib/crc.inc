; lib/crc.inc: the CRC-16 of the PS/2's CMOS configuration (CRC-16/CCITT-FALSE), a byte at a time.
;
; Job: a cyclic redundancy check (CRC) is a stronger check than a sum: the bytes are treated as one long binary
; number and divided, without carries (each subtraction is an XOR), by a fixed 17-bit number, the polynomial; the
; 16-bit remainder is the CRC. A sum misses two bytes swapped, or two errors that cancel out; the CRC catches them.
; This one is the CCITT polynomial x^16 + x^12 + x^5 + 1 (1021h, its top bit left out), the remainder starting at
; FFFFh, the bits taken from the top (bit 7 of each byte first), and nothing done to the end result: the variant
; known as CRC-16/CCITT-FALSE. IBM's PS/2 BIOS checks its configuration in CMOS memory with it (docs/HARDWARE.md,
; "Real-time clock and CMOS memory"): the CRC of bytes 10h-31h is kept at 32h-33h, high byte first, so that the
; CRC run over 10h-33h, the kept CRC included, comes out 0.
; A byte at a time: the byte is XORed into the remainder's high half, then for each of its 8 bits the remainder is
; shifted left; when the bit shifted out is 1, the polynomial is XORed in (the "subtraction" of long division).
; Shared by the kernel and by programs: nothing here touches hardware or kernel state.

CRC16_CCITT_INIT    equ 0xFFFF          ; the remainder before the first byte
CRC16_CCITT_POLY    equ 0x1021          ; x^16 + x^12 + x^5 + 1, without the x^16
CRC16_BITS          equ 8               ; bits in a byte

        section .text

; crc16_ccitt_byte: add one byte to a CRC-16/CCITT-FALSE.
;   in:  DX = the CRC so far (CRC16_CCITT_INIT before the first byte), AL = the next byte
;   out: DX = the CRC with the byte
crc16_ccitt_byte:
        push cx
        xor dh, al                      ; the byte goes into the top half: its bit 7 is shifted out first
        mov cx, CRC16_BITS
.bit:   shl dx, 1
        jnc .next
        xor dx, CRC16_CCITT_POLY
.next:  loop .bit
        pop cx
        ret
