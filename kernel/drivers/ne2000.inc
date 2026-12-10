; kernel/drivers/ne2000.inc: the NE2000 network card: a DP8390 Ethernet controller on the ISA bus.
;
; Job: find the card, read its address, and move whole Ethernet frames between its memory and a buffer the caller
; gives. Nothing here knows what is in a frame: the network stack is a program (docs/NETWORK.md).
;
; THE CARD. Novell's NE2000 is National Semiconductor's DP8390 controller with 16 KB of memory of its own and a small
; PROM holding its address. It answers on 32 I/O ports from NE_BASE (300h) and raises NE_IRQ (IRQ 9: the AT's "IRQ
; 2" pin, which the second interrupt controller takes). The controller's registers are ports +00h to +0Fh, in PAGES:
; the command register (CR, +00h) is always there, and its top bits choose which set the other fifteen ports show
; (page 0: the working registers; page 1: the station address and CURR). Port +10h is the DATA port and reading and
; then writing port +1Fh resets the card.
;
; ITS MEMORY is not in the PC's address space. The card's 16 KB (addresses 4000h-7FFFh, in 256-byte pages 40h-7Fh)
; are reached through "remote DMA": the driver writes an address (RSAR) and a count (RBCR), gives the read or write
; command, and then reads or writes the data port once per word; the card steps the address. The memory is cut in
; two: pages 40h-45h hold the one frame being SENT, pages 46h-7Fh are the RECEIVE RING.
;
; RECEIVING. The controller stores each frame that arrives at page CURR, with four bytes before it (a status, the
; page of the next frame, and the length with those four bytes), going round the ring. The driver keeps the page of
; the next frame to read (ne_next) and tells the controller, in BNRY, the last page it has finished with: the
; controller never writes past it. The ring is empty when ne_next equals CURR. The frame goes from the card straight
; into the caller's buffer (REP INSW): the kernel keeps no copy.
;
; SENDING. The frame is written into pages 40h-45h (zeros added up to the 60 bytes Ethernet wants), its length goes
; in TBCR and the transmit command (TXP) starts it; the bit stays set until the frame is out.
;
; THE INTERRUPT says a frame arrived or went out, or that the ring OVERFLOWED: a frame came and there was no room.
; The handler only acknowledges (writing a 1 to a bit of ISR clears it), counts, and calls the routine named in
; ne_notify, which wakes whoever sleeps; frames are moved outside it. After an overflow the controller must be taken
; through the steps its datasheet prescribes (stop, wait 1.6 ms, loopback, start, take a frame out, back to normal:
; ne_overflow_stop and ne_overflow_end), or it may stop receiving for good.
;
; With no card at NE_BASE, ne_init leaves ne_present 0 and nothing else here is called (/dev/eth0 gives ENODEV).

NE_BASE             equ 0x300
NE_IRQ              equ 9
NE_CR               equ 0x00            ; the command register, in every page
NE_PSTART           equ 0x01            ; page 0, written: the receive ring's first page,
NE_PSTOP            equ 0x02            ;   the page after its last,
NE_BNRY             equ 0x03            ;   the last page the driver has read
NE_TPSR             equ 0x04            ;   the page a frame to send starts at
NE_TBCR0            equ 0x05            ;   its length (low, then high byte)
NE_ISR              equ 0x07            ;   what has happened (NE_ISR_*): write a 1 to clear a bit
NE_RSAR0            equ 0x08            ;   remote DMA: the address in the card's memory (low, high)
NE_RBCR0            equ 0x0A            ;   and the count of bytes (low, high)
NE_RCR              equ 0x0C            ;   which frames are received
NE_TCR              equ 0x0D            ;   transmit set-up: 0 normal, 2 loopback
NE_DCR              equ 0x0E            ;   data set-up
NE_IMR              equ 0x0F            ;   which ISR bits raise the IRQ
NE_CNTR0            equ 0x0D            ; page 0, read: counts of alignment errors, then CRC errors (+0Eh), then
                                        ;   missed frames (+0Fh); reading one clears it
NE_PAR0             equ 0x01            ; page 1: the station address, six bytes
NE_CURR             equ 0x07            ;   the page the next frame to arrive will be stored at
NE_MAR0             equ 0x08            ;   the multicast filter, eight bytes
NE_DATA             equ 0x10            ; the data port (a word at a time)
NE_RESET            equ 0x1F
NE_CR_STOP          equ 0x21            ; CR: stopped, no remote DMA, page 0
NE_CR_START         equ 0x22            ;   running
NE_CR_TXP           equ 0x04            ;   (the bit: a transmission is under way)
NE_CR_SEND          equ 0x26            ;   running, and transmit the frame at TPSR
NE_CR_READ          equ 0x0A            ;   running, remote DMA: read the card's memory
NE_CR_WRITE         equ 0x12            ;   running, remote DMA: write it
NE_CR_PAGE1         equ 0x62            ;   running, page 1
NE_CR_PAGE1_STOP    equ 0x61
NE_ISR_PRX          equ 0x01            ; ISR: a frame was received
NE_ISR_PTX          equ 0x02            ;   a frame was sent
NE_ISR_RXE          equ 0x04            ;   a frame arrived damaged
NE_ISR_TXE          equ 0x08            ;   a transmission was given up
NE_ISR_OVW          equ 0x10            ;   the receive ring overflowed
NE_ISR_RDC          equ 0x40            ;   a remote DMA transfer is complete
NE_ISR_EVENTS       equ 0x3F            ; the bits the handler acknowledges (RDC is left for ne_write to see)
NE_IMR_ON           equ 0x1F            ; PRX, PTX, RXE, TXE, OVW raise the IRQ
NE_DCR_WORD         equ 0x49            ; DCR: word-wide transfers, normal operation, FIFO threshold 8 bytes
NE_RCR_NORMAL       equ 0x04            ; RCR: frames to the station address, and broadcasts
NE_RCR_MONITOR      equ 0x20            ;   nothing is stored
NE_TCR_LOOPBACK     equ 0x02
NE_RSR_OK           equ 0x01            ; a stored frame's status byte: received intact
NE_TX_PAGE          equ 0x40            ; the card's memory: the frame to send,
NE_RX_FIRST         equ 0x46            ;   the receive ring's first page
NE_RX_END           equ 0x80            ;   and the page after its last
NE_RX_MAX           equ 1518            ; the longest frame, with its CRC (a real card stores the CRC too)
NE_PROM_BYTES       equ 12              ; the PROM holds each address byte twice
NE_IRQ_ROUNDS       equ 8               ; the handler's looks at ISR at most
NE_RDC_LOOKS        equ 1000            ; ne_write's looks for the end of the remote write at most
NE_SETTLE_TICKS     equ 2               ; after a stop: at least 1.6 ms (a tick is 10 ms; the first may be short)
NE_END              equ 0xFF            ; ends a table of (register, value) pairs

; INC32 counter: one more in a 32-bit count.
%macro INC32 1
        add word [%1], 1
        adc word [%1 + 2], 0
%endmacro

        section .rodata
; The controller's set-up, in the order its datasheet gives: stopped; then (ne_table_start) running.
ne_table_stop:
        db NE_CR, NE_CR_STOP,  NE_DCR, NE_DCR_WORD,  NE_RBCR0, 0,  NE_RBCR0 + 1, 0
        db NE_RCR, NE_RCR_MONITOR,  NE_TCR, NE_TCR_LOOPBACK
        db NE_PSTART, NE_RX_FIRST,  NE_PSTOP, NE_RX_END,  NE_BNRY, NE_RX_FIRST,  NE_TPSR, NE_TX_PAGE
        db NE_ISR, 0xFF,  NE_IMR, 0,  NE_END
ne_table_start:
        db NE_CURR, NE_RX_FIRST + 1     ; (page 1 is selected: the multicast filter takes nothing)
        db NE_MAR0, 0,  NE_MAR0 + 1, 0,  NE_MAR0 + 2, 0,  NE_MAR0 + 3, 0
        db NE_MAR0 + 4, 0,  NE_MAR0 + 5, 0,  NE_MAR0 + 6, 0,  NE_MAR0 + 7, 0
        db NE_CR, NE_CR_STOP,  NE_ISR, 0xFF,  NE_IMR, NE_IMR_ON,  NE_RCR, NE_RCR_NORMAL,  NE_TCR, 0
        db NE_CR, NE_CR_START,  NE_END
ne_table_overflow:                      ; after the stop and the wait: no remote DMA, loopback, running
        db NE_RBCR0, 0,  NE_RBCR0 + 1, 0,  NE_TCR, NE_TCR_LOOPBACK,  NE_CR, NE_CR_START,  NE_END
ne_table_recovered:                     ; a frame is out of the ring: the overflow is over, back on the wire
        db NE_ISR, NE_ISR_OVW,  NE_TCR, 0,  NE_END

        section .bss
        alignb 2
ne_stats            resb eth_stats_t_size   ; the counters (ETH_GETSTATS reads them: kernel/fs/eth.inc)
ne_notify           resw 1              ; called by the handler after an event (interrupts off), or 0
ne_header           resb 4              ; a stored frame's four bytes: status, next page, length (low, high)
ne_mac              resb ETH_ALEN       ; the station address, from the PROM
ne_present          resb 1              ; 1 once ne_init has found the card
ne_next             resb 1              ; the page of the next frame to read
ne_overflow         resb 1              ; 1 from an overflow until ne_read has taken the controller through it
ne_resend           resb 1              ; overflow: a transmission was under way when the controller was stopped
ne_tx_seen          resb 1              ; 1 once the handler has seen the last transmission end

        section .text

; ne_init: look for the card: reset it, check that a controller answers, read the station address from the PROM, set
; the controller up and take its interrupt.
;   in:  nothing (interrupts on)
;   out: nothing (ne_present says whether a card was found)
ne_init:
        pusha
        mov dx, NE_BASE + NE_RESET
        in al, dx                       ; reading the port starts a reset, writing it ends it
        out dx, al
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_STOP
        out dx, al
        in al, dx                       ; an empty slot reads FFh; a controller reads its command back
        cmp al, NE_CR_STOP
        jne .done
        mov si, ne_table_stop
        call ne_run_table
        xor ax, ax                      ; the PROM is at address 0 of the card's memory
        mov cx, NE_PROM_BYTES
        mov bl, NE_CR_READ
        call ne_remote
        mov dx, NE_BASE + NE_DATA
        mov di, ne_mac
        mov cx, ETH_ALEN
.byte:  in ax, dx                       ; each byte twice: one word a byte
        stosb
        loop .byte
        call ne_setup
        mov al, NE_IRQ
        mov bx, ne_irq
        call pic_set_handler
        call pic_unmask
        mov byte [ne_present], 1
.done:  popa
        ret

; ne_run_table: write a table of register values to the controller.
;   in:  SI = the table: pairs of (register, value), ended by NE_END
;   out: SI = past the table; AX, DX changed
ne_run_table:
.next:  lodsw                           ; AL = the register, AH = the value
        cmp al, NE_END
        je .done
        mov dx, NE_BASE
        add dl, al
        mov al, ah
        out dx, al
        jmp .next
.done:  dec si                          ; (NE_END is one byte)
        ret

; ne_setup: set the controller up from nothing and start it: the ring empty, the station address ne_mac. Also the
; way out when the ring's contents make no sense.
;   in:  nothing
;   out: nothing
ne_setup:
        pusha
        pushf
        cli
        mov si, ne_table_stop
        call ne_run_table
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_PAGE1_STOP
        out dx, al
        mov si, ne_mac
        mov cx, ETH_ALEN
        mov dx, NE_BASE + NE_PAR0
.mac:   lodsb
        out dx, al
        inc dx
        loop .mac
        mov si, ne_table_start
        call ne_run_table
        mov byte [ne_next], NE_RX_FIRST + 1
        mov byte [ne_overflow], 0
        popf
        popa
        ret

; ne_remote: start a remote DMA transfer: tell the controller where in the card's memory and how many bytes; the
; caller then reads or writes the data port.
;   in:  AX = the address in the card's memory, CX = the bytes (even), BL = NE_CR_READ or NE_CR_WRITE
;   out: nothing
ne_remote:
        push ax
        push dx
        push ax
        mov dx, NE_BASE + NE_RBCR0
        mov al, cl
        out dx, al
        inc dx
        mov al, ch
        out dx, al
        pop ax
        mov dx, NE_BASE + NE_RSAR0
        out dx, al
        inc dx
        mov al, ah
        out dx, al
        mov dx, NE_BASE + NE_CR
        mov al, bl
        out dx, al
        pop dx
        pop ax
        ret

; ne_block_in: read bytes of the card's memory into a buffer.
;   in:  AX = the address in the card's memory (even), CX = the bytes, ES:DI = the buffer
;   out: DI = past the bytes
ne_block_in:
        push ax
        push bx
        push cx
        push dx
        push cx
        inc cx                          ; whole words are asked of the card,
        and cl, 0xFE
        mov bl, NE_CR_READ
        call ne_remote
        pop cx
        mov dx, NE_BASE + NE_DATA
        shr cx, 1                       ; (CF: an odd byte is left; REP INSW keeps the flags)
        rep insw
        jnc .done
        in ax, dx                       ; but an odd last byte is stored alone: the buffer may end with it
        stosb
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; ne_ring_in: read bytes of the receive ring, going on at its first page when they pass its end.
;   in:  AX = the address in the card's memory, CX = the bytes, ES:DI = the buffer
;   out: DI = past the bytes; AX, BX, CX changed
ne_ring_in:
        mov bx, NE_RX_END << 8
        sub bx, ax                      ; BX = the bytes up to the ring's end (even: a frame starts on a page)
        cmp cx, bx
        jbe .one
        push cx
        mov cx, bx
        call ne_block_in
        pop cx
        sub cx, bx
        mov ax, NE_RX_FIRST << 8
.one:   jmp ne_block_in

; ne_rx_pending: is there a frame in the receive ring?
;   in:  nothing
;   out: CF clear when there is; CF set when the ring is empty (or there is no card)
ne_rx_pending:
        cmp byte [ne_present], 0
        je .none
        push ax
        push dx
        pushf
        cli                             ; page 1 for a moment: the handler must find page 0
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_PAGE1
        out dx, al
        mov dx, NE_BASE + NE_CURR
        in al, dx
        mov ah, al
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_START
        out dx, al
        popf
        cmp ah, [ne_next]
        pop dx
        pop ax
        je .none
        clc
        ret
.none:  stc
        ret

; ne_read: take the next frame out of the receive ring, into the caller's buffer; a frame longer than the buffer is
; cut. After an overflow, the datasheet's steps are taken around it.
;   in:  ES:DI = the buffer, CX = its size (interrupts on)
;   out: CF clear and CX = the frame's bytes stored; or CF set when there is no frame
ne_read:
        call ne_rx_pending
        jc .ret
        push ax
        push bx
        push dx
        push si
        push di
        cmp byte [ne_overflow], 0
        je .head
        call ne_overflow_stop
.head:  mov ah, [ne_next]
        xor al, al                      ; AX = where the frame's four bytes are
        push cx
        push di
        push es
        push ds
        pop es
        mov di, ne_header
        mov cx, 4
        call ne_block_in
        pop es
        pop di
        pop cx
        mov bx, [ne_header + 2]
        sub bx, 4                       ; BX = the frame's length
        cmp bx, NE_RX_MAX
        ja .bad
        cmp bx, ETH_HEADER
        jb .bad
        mov dl, [ne_header + 1]         ; DL = the next frame's page
        cmp dl, NE_RX_FIRST
        jb .bad
        cmp dl, NE_RX_END
        jae .bad
        test byte [ne_header], NE_RSR_OK
        jz .bad
        cmp bx, cx
        jbe .fits
        mov bx, cx
.fits:  mov cx, bx
        add ax, 4
        push cx
        call ne_ring_in
        pop cx
        mov [ne_next], dl
        mov al, dl                      ; BNRY: the page before the next frame's
        dec al
        cmp al, NE_RX_FIRST
        jae .bnry
        mov al, NE_RX_END - 1
.bnry:  mov dx, NE_BASE + NE_BNRY
        out dx, al
        INC32 ne_stats + eth_stats_t.rx_packets
        cmp byte [ne_overflow], 0
        je .ok
        call ne_overflow_end
.ok:    clc
.out:   pop di
        pop si
        pop dx
        pop bx
        pop ax
.ret:   ret
.bad:   INC32 ne_stats + eth_stats_t.rx_errors
        call ne_setup                   ; the ring cannot be followed: start it again, empty
        stc
        jmp .out

; ne_overflow_stop: the first steps after a ring overflow, as the DP8390's datasheet prescribes: note whether a
; transmission is under way, stop, wait 1.6 ms, clear the remote count, loopback, start. A frame can then be read.
;   in:  nothing (interrupts on)
;   out: nothing; AX, DX, SI changed
ne_overflow_stop:
        mov dx, NE_BASE + NE_CR
        in al, dx
        and al, NE_CR_TXP
        mov [ne_resend], al
        mov al, NE_CR_STOP
        out dx, al
        mov ax, NE_SETTLE_TICKS
        xor dx, dx
        call pit_wait
        mov si, ne_table_overflow
        jmp ne_run_table

; ne_overflow_end: the last steps, once a frame has been taken out: acknowledge the overflow, leave loopback, and
; start the interrupted transmission again unless it ended meanwhile.
;   in:  nothing
;   out: nothing; AX, DX, SI changed
ne_overflow_end:
        mov si, ne_table_recovered
        call ne_run_table
        mov byte [ne_overflow], 0
        cmp byte [ne_resend], 0
        je .done
        cmp byte [ne_tx_seen], 0
        jne .done
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_SEND
        out dx, al
.done:  ret

; ne_tx_busy: is a transmission still under way?
;   in:  nothing
;   out: CF set when it is; CF clear when a frame can be sent
ne_tx_busy:
        push ax
        push dx
        mov dx, NE_BASE + NE_CR
        in al, dx
        test al, NE_CR_TXP              ; (TEST clears CF)
        jz .done
        stc
.done:  pop dx
        pop ax
        ret

; ne_write: send a frame: write it into the card's memory, with zeros up to the shortest frame Ethernet allows, and
; start the transmission. The caller has seen that none is under way (ne_tx_busy).
;   in:  ES:SI = the frame, CX = its length (ETH_HEADER to ETH_FRAME_MAX)
;   out: nothing
ne_write:
        pusha
        mov dx, NE_BASE + NE_ISR
        mov al, NE_ISR_RDC
        out dx, al                      ; (so that the end of this transfer can be seen)
        mov bx, cx                      ; BX = the frame's length
        cmp cx, ETH_FRAME_MIN
        jae .wire
        mov cx, ETH_FRAME_MIN
.wire:  push cx                         ; the length on the wire
        inc cx
        and cl, 0xFE
        mov ax, NE_TX_PAGE << 8
        push bx
        mov bl, NE_CR_WRITE
        call ne_remote
        pop bx
        mov dx, NE_BASE + NE_DATA
        shr cx, 1                       ; CX = the words to write in all
        mov ax, bx
        shr ax, 1                       ; AX = the whole words the frame has
        sub cx, ax
        push cx                         ; the words after those
        mov cx, ax
        push ds
        push es
        pop ds
        rep outsw
        test bl, 1
        jz .even
        lodsb                           ; the frame's odd last byte, and a zero (never a byte past the frame)
        xor ah, ah
        out dx, ax
.even:  pop ds
        pop cx
        test bl, 1
        jz .zeros
        dec cx
.zeros: jcxz .sent
        xor ax, ax
.zero:  out dx, ax
        loop .zero
.sent:  mov dx, NE_BASE + NE_ISR
        mov cx, NE_RDC_LOOKS
.rdc:   in al, dx
        test al, NE_ISR_RDC
        jnz .go
        loop .rdc
.go:    pop cx
        mov dx, NE_BASE + NE_TBCR0
        mov al, cl
        out dx, al
        inc dx
        mov al, ch
        out dx, al
        mov byte [ne_tx_seen], 0
        mov dx, NE_BASE + NE_CR
        mov al, NE_CR_SEND
        out dx, al
        popa
        ret

; ne_tally: add the controller's own error counts (alignment and CRC errors, missed frames) to the counters; reading
; them clears them.
;   in:  nothing
;   out: nothing
ne_tally:
        push ax
        push bx
        push dx
        mov dx, NE_BASE + NE_CNTR0
        mov bx, ne_stats + eth_stats_t.rx_errors
        call .add
        inc dx
        call .add
        inc dx
        mov bx, ne_stats + eth_stats_t.rx_dropped
        call .add
        pop dx
        pop bx
        pop ax
        ret
.add:   in al, dx
        xor ah, ah
        add [bx], ax
        adc word [bx + 2], 0
        ret

; ne_irq: the card's interrupt: acknowledge what happened, count it, and call ne_notify. Frames are not moved here.
; ISR is looked at again until nothing is left, so the line falls and the next event raises it again (the 8259 sees
; edges).
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
ne_irq:
        push ax
        push cx
        push dx
        push ds
        mov ax, SEL_KDATA
        mov ds, ax
        mov cx, NE_IRQ_ROUNDS
        mov dx, NE_BASE + NE_ISR
.again: in al, dx
        and al, NE_ISR_EVENTS
        jz .done
        out dx, al
        test al, NE_ISR_PTX | NE_ISR_TXE
        jz .rx
        mov byte [ne_tx_seen], 1
        test al, NE_ISR_PTX
        jz .txe
        INC32 ne_stats + eth_stats_t.tx_packets
.txe:   test al, NE_ISR_TXE
        jz .rx
        INC32 ne_stats + eth_stats_t.tx_errors
.rx:    test al, NE_ISR_RXE
        jz .ovw
        INC32 ne_stats + eth_stats_t.rx_errors
.ovw:   test al, NE_ISR_OVW
        jz .tell
        mov byte [ne_overflow], 1
        INC32 ne_stats + eth_stats_t.rx_dropped
.tell:  cmp word [ne_notify], 0
        je .next
        call [ne_notify]
.next:  loop .again
.done:  mov al, NE_IRQ
        call pic_eoi
        pop ds
        pop dx
        pop cx
        pop ax
        iret
