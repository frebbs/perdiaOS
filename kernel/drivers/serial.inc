; kernel/drivers/serial.inc: the first serial port (COM1): bytes sent by polling, bytes received by interrupt.
;
; Job: send and receive bytes on COM1, an 8250-compatible chip (the 16450 and 16550 copied its registers) at I/O
; port 3F8h. It has eight registers at COM1+0 .. COM1+7:
;   +0  data: write to send a byte, read to take one     +0/+1 with DLAB set: the speed divisor, low and high byte
;   +1  interrupt enable                                  +3  line control (data bits, parity, stop bits; bit 7 DLAB)
;   +4  modem control (DTR, RTS)                          +5  line status (bit 0: a byte has arrived;
;                                                             bit 5: ready to take another byte to send)
; The chip's clock (1.8432 MHz) divided by 16 is 115200; the divisor (DLAB set) divides that again to give the speed.
; Decided 2026-12-07: COM1 runs at SERIAL_BAUD, 115200 bits per second (divisor 1), the fastest an 8250 goes: the
; serial link (docs/LINK.md) moves files over it. A terminal or emulator on the other end must be set to the same
; speed (86Box's virtual console takes it from the chip; QEMU ignores it).
; With no chip at all, every register reads FFh; the routines treat that as "nothing there" and never hang.
;
; Bytes are sent by polling: serial_putc waits until the chip can take the next one. Bytes RECEIVED are taken by
; IRQ 4's handler as they arrive and kept in a small ring buffer, which serial_poll reads without waiting. Taking
; them at once, rather than when something next asks for a key, is what lets Ctrl+C stop a program that is busy
; printing (kernel/console.inc): the byte is seen even though nothing is reading the terminal. For the chip to raise
; the interrupt, the interrupt enable register's bit 0 (data received) and the modem control register's OUT2 bit
; (which on a PC connects the chip's interrupt line to the bus) must be set, and IRQ 4 unmasked in the 8259
; interrupt controller (kernel/drivers/pic.inc). The handler ends by telling the 8259 the interrupt is done (EOI).
;
; The 8259 notices IRQ 4 when its line goes from low to high (an ISA interrupt is edge triggered). The chip holds the
; line high while a byte is waiting, so a byte that arrives after the handler's last look but before the line could
; drop would raise no new edge; serial_poll therefore also takes what the chip holds, and so nothing is left behind.
;
; A FILTER (serial_set_filter) sees each received byte before it is kept: the console uses it to catch the terminal's
; INTR character (Ctrl+C) the moment it arrives. When the filter says so, the bytes still in the ring are thrown
; away along with that byte, as a UNIX terminal throws away the input typed before an interrupt.
;
; When the ring is full, the next byte is left in the chip and the receive interrupt is switched off until
; serial_poll has made room: the sender then waits (QEMU holds back what a test types; a real terminal's bytes are
; lost only if the chip's own buffer overruns, as when nothing read COM1 at all). A Ctrl+C typed behind a full ring
; is seen once the bytes before it have been read.
;
; THE RING'S SIZE. The PS/2 Model 30-286's port is a 16450 (86Box emulates it so): no FIFO, one byte held, and an
; interrupt for each byte. At 115200 bits per second a byte comes every 87 microseconds, about 11 500 a second, and
; a byte not taken before the next one arrives is lost (an overrun); 86Box, like the chip, never waits for the
; reader. So the handler only moves the byte into the ring, and the ring holds SERIAL_RING_SIZE bytes, more than the
; largest block of the link's protocol (1029 bytes, docs/LINK.md): a whole block can arrive while nothing reads it.
; It is in the kernel's tables (section .ktab, KTAB_SEG), reached through ES. serial_flush throws away what it holds
; (the serial device, /dev/ttyS0, does so when it is opened and closed: kernel/fs/ttys.inc).

SERIAL_BASE         equ 0x3F8
SERIAL_DATA         equ SERIAL_BASE + 0
SERIAL_IER          equ SERIAL_BASE + 1
SERIAL_LCR          equ SERIAL_BASE + 3
SERIAL_MCR          equ SERIAL_BASE + 4
SERIAL_LSR          equ SERIAL_BASE + 5
SERIAL_LSR_DATA     equ 0x01            ; line status: a byte has arrived
SERIAL_LSR_EMPTY    equ 0x20            ; line status: the chip can take a byte to send
SERIAL_LCR_DLAB     equ 0x80
SERIAL_LCR_8N1      equ 0x03            ; 8 data bits, no parity, 1 stop bit
SERIAL_MCR_DTR_RTS  equ 0x03
SERIAL_BAUD         equ 115200          ; COM1's speed, bits per second (an 86Box or terminal setting must match)
SERIAL_CLOCK_BAUD   equ 115200          ; the chip's clock / 16: the speed with divisor 1
SERIAL_DIVISOR      equ SERIAL_CLOCK_BAUD / SERIAL_BAUD
SERIAL_IER_RX       equ 0x01            ; interrupt when a byte has arrived
SERIAL_MCR_OUT2     equ 0x08            ; connects the chip's interrupt line on a PC
SERIAL_IRQ          equ 4
SERIAL_NO_CHIP      equ 0xFF            ; what every register of a missing chip reads
SERIAL_RING_SIZE    equ 2048            ; received bytes the ring holds (a power of two, more than a block)

        section .data
serial_filter       dw 0                ; the routine that sees each received byte first, or 0 (serial_set_filter)

        section .bss
        alignb 2
serial_head         resw 1              ; the next byte serial_poll takes
serial_tail         resw 1              ; where the next received byte goes (head = tail: empty)
serial_held         resb 1              ; 1 while the ring is full and the receive interrupt is off

        section .ktab
serial_ring         resb SERIAL_RING_SIZE

        section .text

; serial_set_divisor: COM1's speed: the chip's 115200 bits per second divided by the divisor (1: 115200, 12: 9600),
; 8N1 (/dev/ttyS0's TCSETS sets it: kernel/fs/ttys.inc).
;   in:  AX = the divisor
;   out: nothing
serial_set_divisor:
        push ax
        push dx
        pushf
        cli
        push ax
        mov dx, SERIAL_LCR
        mov al, SERIAL_LCR_DLAB         ; ports +0 and +1 now reach the divisor
        out dx, al
        pop ax
        mov dx, SERIAL_DATA
        out dx, al
        mov al, ah
        mov dx, SERIAL_IER
        out dx, al
        mov dx, SERIAL_LCR
        mov al, SERIAL_LCR_8N1          ; DLAB off again
        out dx, al
        popf
        pop dx
        pop ax
        ret

; serial_init: COM1 to SERIAL_BAUD bits per second, 8N1, DTR and RTS on, and an interrupt for each byte received.
;   in:  nothing
;   out: nothing
serial_init:
        push ax
        push dx
        mov dx, SERIAL_IER
        xor al, al
        out dx, al
        mov ax, SERIAL_DIVISOR
        call serial_set_divisor
        mov dx, SERIAL_MCR
        mov al, SERIAL_MCR_DTR_RTS | SERIAL_MCR_OUT2
        out dx, al
        mov dx, SERIAL_LSR
        in al, dx
        cmp al, SERIAL_NO_CHIP
        je .done                        ; no chip: leave the interrupt alone
        push bx
        mov al, SERIAL_IRQ
        mov bx, serial_irq
        call pic_set_handler
        pop bx
        mov dx, SERIAL_IER
        mov al, SERIAL_IER_RX
        out dx, al
        mov al, SERIAL_IRQ
        call pic_unmask
.done:  pop dx
        pop ax
        ret

; serial_irq: IRQ 4's handler: take the bytes that have arrived into the ring, then tell the 8259 it is done. DS
; may be anything (the interrupt can come during a BIOS call or a program), so it sets DS and ES to the kernel's own
; segment for the routines it calls.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
serial_irq:
        push ax
        push ds
        push es
        mov ax, SEL_KDATA
        mov ds, ax
        mov es, ax
        cld
        call serial_receive
        mov al, SERIAL_IRQ
        call pic_eoi
        pop es
        pop ds
        pop ax
        iret

; serial_set_filter: name the routine that sees each received byte before it is kept. It is called with interrupts
; off, from IRQ 4's handler or serial_poll, with DS = ES = the kernel's segment and the byte in AL; it returns CF set
; to have that byte and every byte still unread thrown away, CF clear to keep it. It must keep every register.
;   in:  BX = the routine (in the kernel's code segment), or 0 for none
;   out: nothing
serial_set_filter:
        pushf
        cli
        mov [serial_filter], bx
        popf
        ret

; serial_receive: move every byte the chip holds into the ring, through the filter. When the ring is full, the byte
; stays in the chip and the receive interrupt is switched off (serial_poll switches it on again). Runs with
; interrupts off (the IRQ handler; serial_poll and the console turn them off for it).
;   in:  nothing
;   out: nothing
serial_receive:
        push ax
        push bx
        push cx
        push dx
        push si
.next:  mov dx, SERIAL_LSR
        in al, dx
        cmp al, SERIAL_NO_CHIP
        je .done
        test al, SERIAL_LSR_DATA
        jz .done
        mov bx, [serial_tail]           ; BX = where the byte goes
        mov cx, bx
        inc cx
        and cx, SERIAL_RING_SIZE - 1    ; CX = the tail after it
        cmp cx, [serial_head]
        je .full
        mov dx, SERIAL_DATA
        in al, dx
        mov si, [serial_filter]
        test si, si
        jz .keep
        call si
        jnc .keep
        mov [serial_head], bx           ; the filter says: throw the unread bytes away
        jmp .next
.keep:  push es
        push KTAB_SEG                   ; the ring is in the kernel's tables
        pop es
        mov [es:serial_ring + bx], al
        pop es
        mov [serial_tail], cx
        jmp .next
.full:  mov byte [serial_held], 1
        mov dx, SERIAL_IER
        xor al, al                      ; no interrupt while the byte waits in the chip
        out dx, al
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; serial_putc: send one byte, waiting until the chip can take it.
;   in:  AL = the byte
;   out: nothing
serial_putc:
        push ax
        push dx
        mov ah, al
        mov dx, SERIAL_LSR
.wait:  in al, dx
        test al, SERIAL_LSR_EMPTY       ; FFh (no chip) has this bit set too: no hang
        jz .wait
        mov dx, SERIAL_DATA
        mov al, ah
        out dx, al
        pop dx
        pop ax
        ret

; serial_poll: take a received byte if there is one; never waits.
;   in:  nothing
;   out: CF clear and AL = the byte, or CF set (and AL unchanged) when nothing has arrived
serial_poll:
        push bx
        push es
        pushf
        cli                             ; the ring must not change under us
        call serial_receive             ; anything an interrupt did not take (see the file's comment)
        mov bx, [serial_head]
        cmp bx, [serial_tail]
        je .none
        push KTAB_SEG
        pop es
        mov al, [es:serial_ring + bx]
        inc bx
        and bx, SERIAL_RING_SIZE - 1
        mov [serial_head], bx
        call serial_unhold
        popf
        pop es
        pop bx
        clc
        ret
.none:  popf
        pop es
        pop bx
        stc
        ret

; serial_unhold: the ring has room again: if a full ring had switched the receive interrupt off, switch it on.
;   in:  nothing (interrupts off)
;   out: nothing
serial_unhold:
        cmp byte [serial_held], 0
        je .done
        mov byte [serial_held], 0
        push ax
        push dx
        mov dx, SERIAL_IER
        mov al, SERIAL_IER_RX
        out dx, al
        pop dx
        pop ax
.done:  ret

; serial_flush: throw away every received byte not yet taken, and what the chip holds.
;   in:  nothing
;   out: nothing
serial_flush:
        push ax
        pushf
        cli
        call serial_receive
        mov ax, [serial_tail]
        mov [serial_head], ax
        call serial_unhold
        call serial_receive             ; (a byte the chip held while the ring was full)
        mov ax, [serial_tail]
        mov [serial_head], ax
        popf
        pop ax
        ret
