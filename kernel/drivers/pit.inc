; kernel/drivers/pit.inc: the 8253/8254 programmable interval timer (PIT), and the kernel's clock.
;
; Job: count time. The PIT is fed a clock of 1 193 182 Hz (a third of the original PC's 3.58 MHz colour-burst
; crystal) and has three counters; counter 0 counts down from a DIVISOR and raises IRQ 0 each time it passes zero,
; so it interrupts the CPU 1 193 182 / divisor times a second. (Counter 1 refreshed memory on the first PCs;
; counter 2 drives the speaker: kernel/drivers/speaker.inc.) Ports: 40h counter 0, 43h the mode/command register.
;
; The BIOS leaves counter 0 at its largest divisor (65536, written as 0): 18.2 interrupts a second, and its IRQ 0
; handler adds one to the tick count at 0040:006C and counts down the floppy motor's switch-off delay. The kernel
; sets the divisor to give HZ = 100 interrupts a second (the counter is 1 193 182 / 11932 = 99.998 Hz) and installs
; its own handler, which adds one to JIFFIES (the ticks since the kernel started, as Linux calls them) and then:
;   - most of the time sends the EOI itself and returns;
;   - when the BIOS is due a tick, jumps on to the BIOS's own handler instead, which counts, runs the motor
;     timeout and sends the EOI. The BIOS is due a tick each time another 65536 counts of the 1.19 MHz clock have
;     passed: pit_bios_count adds the divisor at every interrupt, and the carry out of its 16 bits is that moment.
;     So the BIOS still sees 18.2 ticks a second on average (a tick every 5 or 6 of ours), for its time of day
;     and its hard disk code (int 13h for drive 80h, until the XTA driver of step 11).
; Before either, the handler calls the TICK HOOKS, routines that drivers have added (pit_add_tick_hook), in the
; order they were added: the floppy driver switches its motor off from there after a few idle seconds
; (kernel/storage/fdc.inc), the terminal blinks its cursor (kernel/vt.inc), and the speaker's tone ends when its
; time is up (kernel/drivers/speaker.inc). Decided 2026-12-07: the hooks are
; a small table of PIT_HOOKS_MAX routines, filled once at start-up and never emptied, rather than a chain in which
; each hook calls the one before it: a table is read by one loop, and a hook cannot forget to pass the tick on.
; After the EOI, when the tick interrupted a program at ring 3, the handler calls the USER HOOK (pit_set_user_hook):
; the process layer's chance to switch to another process when the running one's quantum is used up, or to end it
; for a signal (kernel/syscall/sys_signal.inc, proc_user_return). The kernel itself is never switched away from by
; the timer: the hook is called only when the interrupted code was a program's.
; Decided 2026-12-07: HZ is 100, as in Linux of the 286's day, so a jiffy is 10 ms: fine enough for sleeps and for
; waiting on a serial escape sequence, and cheap even on the 286 (a hundred short interrupts a second).
;
; Decided 2026-12-10: counter 0 runs in MODE 2 (the rate generator: command byte 34h, counter 0, low byte then high
; byte, binary), not the BIOS's mode 3 (a square wave), as Linux has it. Both raise IRQ 0 at the same rate, but in
; mode 3 the count runs down by 2 from the divisor to 0 TWICE in each period (once with the output high, once low),
; so a count read back cannot tell which half it is in; in mode 2 it runs down by 1 from the divisor to 1 once, and
; the interrupt comes as it starts again.
;
; THE FINE CLOCK (pit_fine; the system call clock_gettime, kernel/syscall/sys_clock.inc). A jiffy is 10 ms, too
; coarse to time a key's way to the screen. The counter itself ticks at 1 193 182 Hz (838 ns): latched (command 00h:
; counter 0's count is frozen until its two bytes are read) it says how far the jiffy under way has gone, and the
; jiffies and that make a time to about a microsecond. One trap: the counter may have started its next period while
; interrupts are off, before IRQ 0 has added the jiffy. Then the count is near the divisor (little has gone by) and
; IRQ 0 waits in the interrupt controller's request register (IRR, read through OCW3): the jiffy is added here. A
; count read just BEFORE the period ended has much gone by, and the waiting interrupt is not yet ours. Last, the
; answer is never less than the one before (an interrupt held off for more than a jiffy could make it so).

PIT_COUNTER0        equ 0x40
PIT_COMMAND         equ 0x43
PIT_CMD_COUNTER0_MODE2 equ 0x34         ; counter 0, low byte then high byte, mode 2 (rate generator), binary
PIT_CMD_LATCH0      equ 0x00            ; counter 0: latch the count, to be read low byte then high byte
PIC_OCW3_READ_IRR   equ 0x0A            ; the interrupt controller's next read of its command port gives the IRR
PIT_INPUT_HZ        equ 1193182
HZ                  equ 100             ; jiffies a second
PIT_DIVISOR         equ (PIT_INPUT_HZ + HZ / 2) / HZ    ; 11932
PIT_IRQ             equ 0
PIT_HOOKS_MAX       equ 6               ; tick hooks the table holds
PIT_FRAME_CS        equ 8               ; the interrupted CS, from SP once the handler has pushed DS, AX, BX (and IP)
PIT_CS_RPL          equ 3               ; a selector's privilege bits: 3 when the tick interrupted a program

        section .rodata
pit_msg_hooks_full  db "pit: more tick hooks than PIT_HOOKS_MAX", 0

        section .bss
pit_jiffy_count     resd 1              ; the ticks since pit_init (a 32-bit count: it wraps after 497 days)
pit_tick_hooks      resw PIT_HOOKS_MAX  ; routines called at every tick; the first 0 ends the list
pit_user_hook       resw 1              ; called after a tick that interrupted ring 3, or 0
pit_fine_last       resw 3              ; pit_fine's last answer: the jiffies (2 words), the counts

        section .text

; pit_init: start the kernel's clock: our IRQ 0 handler, then counter 0 at HZ.
;   in:  nothing
;   out: nothing
pit_init:
        push ax
        push bx
        push dx
        pushf
        cli
        mov al, PIT_IRQ
        mov bx, pit_irq
        call pic_set_handler
        mov al, PIT_CMD_COUNTER0_MODE2
        out PIT_COMMAND, al
        mov al, PIT_DIVISOR & 0xFF
        out PIT_COUNTER0, al
        mov al, PIT_DIVISOR >> 8
        out PIT_COUNTER0, al
        mov al, PIT_IRQ
        call pic_unmask
        popf
        pop dx
        pop bx
        pop ax
        ret

; pit_irq: IRQ 0's handler: one more jiffy, then the tick hooks, then the EOI, then (when a program was interrupted)
; the user hook. The interrupt can come while a program runs, with its DS: the kernel's DS is loaded for the hooks.
; (Until protected mode this handler also handed the BIOS its own 18.2 Hz tick; the BIOS is gone now.)
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
pit_irq:
        push ds
        push ax
        push bx
        mov ax, SEL_KDATA
        mov ds, ax
        add word [pit_jiffy_count], 1
        adc word [pit_jiffy_count + 2], 0
        xor bx, bx
.hook:  cmp word [pit_tick_hooks + bx], 0
        je .hooked
        call [pit_tick_hooks + bx]
        add bx, 2
        cmp bx, PIT_HOOKS_MAX * 2
        jb .hook
.hooked:
        mov al, PIT_IRQ
        call pic_eoi
        mov bx, sp
        test byte [ss:bx + PIT_FRAME_CS], PIT_CS_RPL
        jz .kernel                      ; the kernel was interrupted: it is never switched away from here
        cmp word [pit_user_hook], 0
        je .kernel
        call [pit_user_hook]            ; may run other processes before it returns, or never return
.kernel:
        pop bx
        pop ax
        pop ds
        iret

; pit_set_user_hook: name the routine called after each tick that interrupted a program at ring 3 (after the EOI,
; with interrupts off and DS the kernel's data; it must keep every register, and may switch processes).
;   in:  BX = the routine, or 0 for none
;   out: nothing
pit_set_user_hook:
        mov [pit_user_hook], bx
        ret

; pit_add_tick_hook: have a routine called at every tick, from IRQ 0's handler, after the hooks added before it:
; with interrupts off and DS the kernel's data, every register to be kept. It
; must be short. The table is full only if a driver was added without making it bigger: that is a panic.
;   in:  BX = the routine (in the kernel's code segment)
;   out: nothing
pit_add_tick_hook:
        push si
        pushf
        cli
        mov si, pit_tick_hooks
.slot:  cmp word [si], 0
        je .found
        add si, 2
        cmp si, pit_tick_hooks + PIT_HOOKS_MAX * 2
        jb .slot
        mov si, pit_msg_hooks_full
        call kernel_panic
.found: mov [si], bx
        popf
        pop si
        ret

; pit_jiffies: the ticks since the kernel started (HZ a second), read with interrupts off so both words match.
;   in:  nothing
;   out: DX:AX = the count
pit_jiffies:
        pushf
        cli
        mov ax, [pit_jiffy_count]
        mov dx, [pit_jiffy_count + 2]
        popf
        ret

; pit_wait: wait for a number of ticks, resting the CPU with HLT between interrupts. Interrupts must be on.
;   in:  DX:AX = the ticks to wait
;   out: nothing
pit_wait:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, ax                      ; CX:BX = how many
        mov cx, dx
        call pit_jiffies
        mov si, ax                      ; DI:SI = when it started
        mov di, dx
.rest:  hlt
        call pit_jiffies
        sub ax, si                      ; DX:AX = the ticks gone by (right across a wrap of the count)
        sbb dx, di
        cmp dx, cx
        jb .rest
        ja .done
        cmp ax, bx
        jb .rest
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; pit_fine: the fine clock (the file's header, "THE FINE CLOCK"): the jiffies since the kernel started, and the
; counts of the 1 193 182 Hz clock gone by in the jiffy under way; never less than the last answer.
;   in:  nothing
;   out: DX:AX = the jiffies, CX = the counts (0 to PIT_DIVISOR - 1)
pit_fine:
        push bx
        pushf
        cli
        mov al, PIT_CMD_LATCH0
        out PIT_COMMAND, al
        in al, PIT_COUNTER0
        mov ah, al
        in al, PIT_COUNTER0
        xchg al, ah                     ; AX = the count latched: PIT_DIVISOR down to 1
        mov cx, PIT_DIVISOR
        sub cx, ax                      ; CX = the counts gone by
        cmp cx, PIT_DIVISOR
        jb .counted
        mov cx, PIT_DIVISOR - 1         ; (a count of 0, read as the counter starts again: the period's end)
.counted:
        mov al, PIC_OCW3_READ_IRR
        out PIC1_COMMAND, al
        in al, PIC1_COMMAND
        mov bl, al                      ; BL = the interrupts waiting
        mov ax, [pit_jiffy_count]
        mov dx, [pit_jiffy_count + 2]
        test bl, 1 << PIT_IRQ
        jz .order
        cmp cx, PIT_DIVISOR / 2
        jae .order                      ; latched before the period ended: the waiting tick is not in the count
        add ax, 1                       ; a new period, and its tick not yet counted: count it
        adc dx, 0
.order: cmp dx, [pit_fine_last + 2]     ; never less than the last answer (unsigned, high word first)
        jne .compared
        cmp ax, [pit_fine_last]
        jne .compared
        cmp cx, [pit_fine_last + 4]
.compared:
        jae .new
        mov ax, [pit_fine_last]
        mov dx, [pit_fine_last + 2]
        mov cx, [pit_fine_last + 4]
.new:   mov [pit_fine_last], ax
        mov [pit_fine_last + 2], dx
        mov [pit_fine_last + 4], cx
        popf
        pop bx
        ret
