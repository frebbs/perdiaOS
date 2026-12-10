; kernel/drivers/pic.inc: the two 8259 programmable interrupt controllers (PICs).
;
; Job: let the drivers turn their hardware interrupt (IRQ) on and off, tell the PIC when one is handled, and put
; their handler in the CPU's interrupt vector table.
;
; A PC/AT has two 8259 chips. Each takes eight interrupt request lines (IRQs) from the hardware and, when one is
; raised, interrupts the CPU and hands it a VECTOR number: the CPU then runs the handler whose address is at
; 0000:vector*4 in the real-mode vector table (four bytes a vector: offset, then segment). The second chip (the
; SLAVE, IRQ 8-15) passes its requests through the first one's (the MASTER's) IRQ 2, the CASCADE line.
;   master: command port 20h, data port 21h      slave: command port A0h, data port A1h
; Reading or writing a chip's data port reads or writes its MASK: one bit per IRQ (bit n for IRQ n, or IRQ n + 8 on
; the slave), 1 = ignored. A handler must end by sending the chip END OF INTERRUPT (EOI, 20h to its command port);
; until then the chip holds back that IRQ and every one of lower priority. An IRQ from the slave needs an EOI to
; both chips, the slave first.
;
; The vectors are the BIOS's mapping, which the BIOS set up at power-on: IRQ 0-7 at vectors 08h-0Fh, IRQ 8-15 at
; 70h-77h. On a 286 in protected mode vectors 08h-0Fh are the CPU's own exceptions (08h double fault, 0Dh general
; protection), so step 8 reprograms (remaps) both chips to send other vectors when it leaves real mode; the
; routines here then change only in where they put the handler.
;
; IRQs on the PS/2 Model 30-286 and in QEMU: 0 the timer (kernel/drivers/pit.inc), 1 the keyboard
; (kernel/drivers/kbd.inc), 2 the cascade, 4 COM1 (kernel/drivers/serial.inc), 6 the floppy, 8 the clock (CMOS),
; 12 the mouse, 13 the FPU, 14 the hard disk.
; 5 is the Sound Blaster 16's, when the card is fitted (kernel/drivers/sb16.inc).

PIC1_COMMAND        equ 0x20            ; the master
PIC1_DATA           equ 0x21            ; reading or writing it: the master's mask
PIC2_COMMAND        equ 0xA0            ; the slave
PIC2_DATA           equ 0xA1
PIC_EOI             equ 0x20            ; "end of interrupt", written to a command port
PIC_IRQS_PER_CHIP   equ 8
PIC_CASCADE_IRQ     equ 2               ; the master's line the slave is connected to
PIC_IRQ0_VECTOR     equ 0x20            ; perdiaOS's mapping (kernel/pm/switch.inc): IRQ 0-7 at vectors 20h-27h
PIC_IRQ8_VECTOR     equ 0x28            ;                                             IRQ 8-15 at vectors 28h-2Fh
PIC_MASTER_COMMAND  equ PIC1_COMMAND
PIC_MASTER_DATA     equ PIC1_DATA
PIC_SLAVE_COMMAND   equ PIC2_COMMAND
PIC_SLAVE_DATA      equ PIC2_DATA
PIC_IRQ_LAST        equ 15

        section .text

; pic_mask: stop an IRQ reaching the CPU (set its bit in the mask).
;   in:  AL = the IRQ (0-15)
;   out: nothing
pic_mask:
        push ax
        push cx
        push dx
        pushf
        cli                             ; read, change, write the mask with no interrupt in between
        call pic_mask_bit               ; DX = the mask's port, AH = the IRQ's bit
        in al, dx
        or al, ah
        out dx, al
        popf
        pop dx
        pop cx
        pop ax
        ret

; pic_unmask: let an IRQ reach the CPU (clear its bit in the mask). An IRQ of the slave also needs the cascade line
; open on the master.
;   in:  AL = the IRQ (0-15)
;   out: nothing
pic_unmask:
        push ax
        push cx
        push dx
        pushf
        cli
        push ax
        call pic_mask_bit
        in al, dx
        not ah
        and al, ah
        out dx, al
        pop ax
        cmp al, PIC_IRQS_PER_CHIP
        jb .done
        mov al, PIC_CASCADE_IRQ
        call pic_unmask
.done:  popf
        pop dx
        pop cx
        pop ax
        ret

; pic_mask_bit: where an IRQ's mask bit is.
;   in:  AL = the IRQ (0-15)
;   out: DX = the data port of its chip, AH = its bit; CL changed
pic_mask_bit:
        mov cl, al
        and cl, PIC_IRQS_PER_CHIP - 1
        mov ah, 1
        shl ah, cl                      ; (the 8086 shifts by more than one only through CL)
        mov dx, PIC1_DATA
        cmp al, PIC_IRQS_PER_CHIP
        jb .done
        mov dx, PIC2_DATA
.done:  ret

; pic_eoi: tell the PICs an IRQ has been handled: EOI to the slave as well for IRQ 8-15. Every handler that does not
; pass the interrupt on to another handler (which then sends the EOI itself) ends with this.
;   in:  AL = the IRQ (0-15)
;   out: nothing
pic_eoi:
        push ax
        cmp al, PIC_IRQS_PER_CHIP
        mov al, PIC_EOI
        jb .master
        out PIC2_COMMAND, al
.master:
        out PIC1_COMMAND, al
        pop ax
        ret

; pic_set_handler: point an IRQ's gate in the IDT at a handler in the kernel (kernel/pm/idt.inc). The BIOS's
; handlers are gone: the CPU is in protected mode, where they cannot run.
;   in:  AL = the IRQ (0-15), BX = the handler's offset in the kernel's code
;   out: nothing
pic_set_handler:
        push ax
        push cx
        push dx
        push si
        cmp al, PIC_IRQ_LAST
        jbe .valid
        mov si, msg_bad_irq
        call kernel_panic
.valid: add al, PIC_IRQ0_VECTOR         ; the two chips' vectors follow each other: 20h-2Fh
        mov dx, bx
        mov cl, GATE_INT286
        call idt_set_gate
        pop si
        pop dx
        pop cx
        pop ax
        ret

        section .rodata
msg_bad_irq         db "pic_set_handler: no such IRQ", 0
