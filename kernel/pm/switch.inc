; kernel/pm/switch.inc: from real mode into the 286's 16-bit protected mode.
;
; Job: the steps of docs/PROTECTED_MODE.md, "The switch", once, early in kernel_start: open the A20 line, move the
; interrupt controllers' vectors, load the GDT and the IDT, set the PE bit, and jump to pm_main with a protected-mode
; code selector. Everything before the jump runs in real mode and is 8086 code (an 8086 never gets here: kernel_start
; stops it first); pm_main and everything after run in protected mode.
;
; THE A20 LINE. The 8086 had 20 address lines, so FFFF:0010 wrapped round to 0000:0000, and some programs relied on
; it; the AT therefore gates the 21st line (A20) through a spare output of the keyboard controller, off at boot.
; Command D1h to the 8042 says the next byte written to port 60h goes to its output port: bit 1 is A20, bit 0 must
; stay 1 (it is the CPU's reset line). Whether it worked is seen by writing a byte below 1 MB and reading the same
; offset 1 MB higher: if the two always agree, the address wraps and A20 is off.

KBC_CMD_WRITE_OUTPUT equ 0xD1
KBC_OUTPUT_A20_ON   equ 0xDF            ; A20 on, the reset line high, the keyboard's lines as usual
KBC_STATUS_INPUT_FULL equ 0x02
A20_TEST_OFFSET     equ 0x0500          ; a free byte below 1 MB (just past the BIOS data area)
A20_TEST_SEGMENT    equ 0xFFFF          ; FFFF:0510 is 1 MB above 0000:0500 (FFFF0h + 510h = 100500h)
PIC_ICW1_INIT       equ 0x11            ; initialise, cascaded, ICW4 follows
PIC_ICW4_8086       equ 0x01
PIC_SLAVE_ON_IRQ2   equ 0x04            ; the master's ICW3: the slave hangs on its line 2
PIC_SLAVE_ID        equ 0x02            ; the slave's ICW3: it is number 2
PIC_ALL_MASKED      equ 0xFF
MSW_PE              equ 0x0001          ; the machine status word's "protection enable" bit

        section .bss
pm_a20_on           resb 1              ; 1 when the A20 check passed

        section .text
        cpu 8086

; pm_enter: switch to protected mode and continue at pm_main. Does not return.
;   in:  nothing (real mode, DS = the kernel's segment, interrupts off or on)
pm_enter:
        cli
        call pm_a20_enable
        call pm_remap_pics
        call gdt_init                   ; (the IDT is filled in by pm_main: it is in the kernel's tables)
        cpu 286
        lgdt [pm_gdt_ptr]
        lidt [pm_idt_ptr]
        smsw ax
        or ax, MSW_PE
        lmsw ax
        jmp SEL_KCODE:pm_main           ; a far jump: CS gets a protected-mode descriptor, and the queue empties
        cpu 8086

; pm_kbc_wait: wait until the 8042 can take a byte (its status bit 1 clear), for a while, not for ever.
;   in:  nothing
;   out: nothing
pm_kbc_wait:
        push ax
        push cx
        mov cx, 0xFFFF
.wait:  in al, KBC_STATUS
        test al, KBC_STATUS_INPUT_FULL
        loopnz .wait
        pop cx
        pop ax
        ret

; pm_a20_enable: open the A20 line through the 8042, and check that it is open (pm_a20_on).
;   in:  nothing
;   out: nothing
pm_a20_enable:
        push ax
        push es
        call pm_kbc_wait
        mov al, KBC_CMD_WRITE_OUTPUT
        out KBC_COMMAND, al
        call pm_kbc_wait
        mov al, KBC_OUTPUT_A20_ON
        out KBC_DATA, al
        call pm_kbc_wait
        xor ax, ax                      ; does 0000:0500 show at FFFF:0510? change it and look
        mov es, ax
        mov ah, [es:A20_TEST_OFFSET]
        push ax
        not byte [es:A20_TEST_OFFSET]
        mov al, [es:A20_TEST_OFFSET]
        mov bx, A20_TEST_SEGMENT
        mov es, bx
        cmp al, [es:A20_TEST_OFFSET + 0x10]
        pop ax
        mov bx, 0
        mov es, bx
        mov [es:A20_TEST_OFFSET], ah    ; put the byte back
        mov byte [pm_a20_on], 0
        je .done                        ; they agreed: the address wrapped
        mov byte [pm_a20_on], 1
.done:  pop es
        pop ax
        ret

; pm_remap_pics: program both 8259s again (ICW1-ICW4) with IRQ 0-7 at vectors 20h-27h and IRQ 8-15 at 28h-2Fh,
; every IRQ masked: each driver unmasks its own when its handler is in place.
;   in:  nothing
;   out: nothing
pm_remap_pics:
        push ax
        mov al, PIC_ICW1_INIT
        out PIC_MASTER_COMMAND, al
        out PIC_SLAVE_COMMAND, al
        mov al, PIC_IRQ0_VECTOR
        out PIC_MASTER_DATA, al
        mov al, PIC_IRQ8_VECTOR
        out PIC_SLAVE_DATA, al
        mov al, PIC_SLAVE_ON_IRQ2
        out PIC_MASTER_DATA, al
        mov al, PIC_SLAVE_ID
        out PIC_SLAVE_DATA, al
        mov al, PIC_ICW4_8086
        out PIC_MASTER_DATA, al
        out PIC_SLAVE_DATA, al
        mov al, PIC_ALL_MASKED
        out PIC_MASTER_DATA, al
        out PIC_SLAVE_DATA, al
        pop ax
        ret

        cpu 286
