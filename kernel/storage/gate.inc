; kernel/storage/gate.inc: the kernel's side of the storage segment: where it is put, and the doors both ways.
;
; Job: the storage segment (kernel/storage/storage.inc: the disk drivers, the block cache, FAT and pfs) is code that
; runs in a code segment of its own, SEL_STORAGE, beside the kernel's 64 KB (docs/STORAGE.md). This file is the part
; of it that must be in the kernel's own segment, assembled into the kernel's .text:
;   kernel_move_storage  in real mode, before anything else: the segment's bytes come in KERNEL.BIN after the
;                        kernel's (section .storage), where .bss and the stack are about to be; they are moved out of
;                        the way to STORAGE_LOAD (conventional memory, free at that point)
;   storage_init         in protected mode, once the memory map exists: a block for the segment (extended memory
;                        first: mem_alloc_high, owner MEM_OWNER_STORAGE), the bytes copied there, SEL_STORAGE's
;                        descriptor written over it; the floppy's interrupt and timer tick; then the segment's own
;                        start (disk_init: the floppy controller and the block cache)
;   fdc_irq, storage_tick  the floppy controller's IRQ 6 handler, and the storage segment's timer tick (the floppy
;                        motor's switch-off, and the time since the disks were used and since something was changed):
;                        the IDT and the timer's hook table hold offsets in the kernel's code, so these two stay here;
;                        they only set and count the segment's variables, which are in the kernel's data
;   hd_irq               the hard disk's IRQ 14 handler (the PS/2's XTA controller, kernel/storage/xta.inc): it only
;                        answers the interrupt, whose job is to end the driver's HLT
;   storage_step         the TIMER'S WRITE-BACK (step 11c): run by the kernel's step (kernel/syscall/tty_session.inc),
;                        outside any interrupt, it has pfs write everything changed (STORAGE pfs_sync) once
;                        storage_tick has found it due: a change at least STORAGE_SYNC_TICKS old and the disks idle for
;                        STORAGE_IDLE_TICKS. Decided 2026-12-10: the tick only counts, since writing a disk takes
;                        interrupts and waits that cannot happen inside IRQ 0; the step runs at the next return to a
;                        program or in the idle loop, where no system call is half done
;   kgate_*              the doors the other way: a far entry for each kernel routine the segment calls
; CALLS. The kernel calls into the segment with "STORAGE name" (call SEL_STORAGE:se_name): a far call to the
; segment's entry table (storage.inc), where each entry calls its routine and returns with RETF. The segment calls
; the kernel with "KCALL name" (call SEL_KCODE:kgate_name), each gate below calling the routine and returning with
; RETF. Both sides keep docs/CONVENTIONS.md's convention as it is: arguments and results in registers, every other
; register kept, CF for errors, and DS = ES = the kernel's data on entry and exit, so the segment reaches the kernel's
; variables (its own included: they are in the kernel's .data and .bss) as every kernel routine does, and the stack
; stays the caller's. Only code and the segment's constant tables (read with a CS: prefix) are in the segment.
; tests/check_asm.py checks that no near call or jump crosses between the two segments, and that the segment's
; tables are read through CS.

STORAGE_LOAD        equ 0x30000         ; where kernel_move_storage puts the segment's bytes until storage_init
STORAGE_SIZE        equ storage_end - storage_start
STORAGE_UNITS       equ (STORAGE_SIZE + MEM_UNIT - 1) >> MEM_UNIT_SHIFT
STORAGE_PARA_SHIFT  equ 4               ; a real-mode segment is a physical address >> 4
STORAGE_SYNC_TICKS  equ 5 * HZ          ; a change waits about this long before the timer has it written ...
STORAGE_IDLE_TICKS  equ HZ / 2          ; ... once the disks have had no command for this long (tuned, not measured)
STORAGE_TICKS_MAX   equ 0xFFFF          ; the counts stop here

        section .bss
        alignb 2
storage_idle        resw 1              ; ticks since a disk was last read or written (kernel/storage/disk.inc)
storage_age         resw 1              ; ticks since something changed and was not written (storage_unsynced)
storage_sync_due    resb 1              ; 1: the next kernel step has pfs write everything (storage_step)

        section .text

        cpu 8086
; kernel_move_storage: move the storage segment's bytes from the end of KERNEL.BIN (section .storage, loaded by the
; boot sector just after the kernel's .data and the font) to STORAGE_LOAD, before .bss is cleared and the stack is
; used over them. Real mode, on the boot sector's stack. The bytes start at a paragraph and an offset worked out at
; run time, so the segment may run past the kernel's first 64 KB of the file.
;   in:  DS = CS = the kernel's segment
;   out: nothing
kernel_move_storage:
        push ax
        push cx
        push si
        push di
        push ds
        push es
        mov si, section..storage.start  ; the bytes' place in the file (below 64 KB: the kernel's .data ends there)
        mov ax, si
        mov cl, STORAGE_PARA_SHIFT
        shr ax, cl
        mov cx, cs
        add ax, cx
        mov ds, ax                      ; DS:SI = the first byte, SI below 16
        and si, (1 << STORAGE_PARA_SHIFT) - 1
        mov ax, STORAGE_LOAD >> STORAGE_PARA_SHIFT
        mov es, ax
        xor di, di
        mov cx, STORAGE_SIZE
        cld
        rep movsb
        pop es
        pop ds
        pop di
        pop si
        pop cx
        pop ax
        ret
        cpu 286

; storage_init: put the storage segment in its own block and start it: the block (extended memory first), the
; bytes copied there from STORAGE_LOAD, SEL_STORAGE's descriptor (a readable code segment just the segment's size),
; the floppy's IRQ 6 and timer tick; then disk_init in the segment (the floppy controller and the block cache).
;   in:  nothing (the memory map exists: mem_init; the timer and the interrupt controllers run)
;   out: nothing
storage_init:
        pusha
        push es
        mov cx, STORAGE_UNITS
        mov dx, MEM_OWNER_STORAGE
        call mem_alloc_high             ; AX = the block's first unit
        jnc .placed
        mov si, msg_storage_memory
        call kernel_panic
.placed:
        mov dx, ax
        mov ax, STORAGE_LOAD >> MEM_UNIT_SHIFT
        call mem_copy                   ; (on a 1 MB machine the block may be where the bytes are: a copy onto itself)
        mov ax, dx                      ; the descriptor: base = the unit << 8 (DL:AX), limit = the size less one
        shr dx, 16 - MEM_UNIT_SHIFT
        shl ax, MEM_UNIT_SHIFT
        mov cx, STORAGE_SIZE - 1
        mov bl, ACC_KCODE
        mov di, pm_gdt + SEL_STORAGE
        call gdt_write_descriptor       ; (ES = the kernel's data: the GDT is in it)
        mov al, FDC_IRQ
        mov bx, fdc_irq
        call pic_set_handler
        mov bx, storage_tick            ; (the motor does nothing until disk_init starts its count)
        call pit_add_tick_hook
        mov al, FDC_IRQ
        call pic_unmask
        mov al, HD_IRQ                  ; (the ATA driver polls with its interrupt off; the XTA driver uses it)
        mov bx, hd_irq
        call pic_set_handler
        mov al, HD_IRQ
        call pic_unmask
        STORAGE disk_init
        pop es
        popa
        ret

; fdc_irq: IRQ 6's handler: the controller has finished a command (or a reset). Says so in fdc_irq_seen, which
; the driver waits on (kernel/storage/fdc.inc). DS may be anything (a program's), so the kernel's is loaded.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
fdc_irq:
        push ds
        push ax
        mov ax, SEL_KDATA
        mov ds, ax
        mov byte [fdc_irq_seen], 1
        mov al, FDC_IRQ
        call pic_eoi
        pop ax
        pop ds
        iret

; hd_irq: IRQ 14's handler: the XTA controller has finished a command. It is answered and nothing more: the driver
; reads the controller's status after the HLT the interrupt ended (kernel/storage/xta.inc, xta_wait_done). DS may
; be anything (a program's); nothing here reads memory.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
hd_irq:
        push ax
        mov al, HD_IRQ
        call pic_eoi
        pop ax
        iret

; storage_tick: called at every timer tick, in IRQ 0 with interrupts off and DS the kernel's data: counts the ticks
; since the disks were used and since a change was made, and says when the write-back is due (this file's header);
; switches the floppy motors off when the idle count (fdc_motor_ticks, kernel/storage/fdc.inc) runs out.
;   in:  nothing
;   out: nothing; every register kept
storage_tick:
        push ax
        push dx
        cmp word [storage_idle], STORAGE_TICKS_MAX
        je .idle
        inc word [storage_idle]
.idle:  cmp byte [storage_unsynced], 0
        jne .changed
        mov word [storage_age], 0
        jmp .motor
.changed:
        cmp word [storage_age], STORAGE_TICKS_MAX
        je .old
        inc word [storage_age]
.old:   cmp word [storage_age], STORAGE_SYNC_TICKS
        jb .motor
        cmp word [storage_idle], STORAGE_IDLE_TICKS
        jb .motor
        mov byte [storage_sync_due], 1
.motor: cmp word [fdc_motor_ticks], 0
        je .done
        dec word [fdc_motor_ticks]
        jnz .done
        mov al, [fdc_dor_value]
        and al, ~FDC_DOR_MOTORS & 0xFF
        mov [fdc_dor_value], al
        mov dx, FDC_DOR
        out dx, al
.done:  pop dx
        pop ax
        ret

; storage_step: the timer's write-back, from the kernel's step (this file's header): when storage_tick has found it
; due, pfs writes everything changed on its volumes. Its errors are not reported here: the change stays, and is
; tried again a write-back later.
;   in:  nothing (DS = ES = the kernel's data)
;   out: nothing; every register kept, the flags too
storage_step:
        cmp byte [storage_sync_due], 0
        je .done
        mov byte [storage_sync_due], 0
        pushf
        push ax
        mov word [storage_age], 0       ; (the next try, after a failure, waits again)
        mov ax, PFS_SYNC_ALL
        STORAGE pfs_sync
        pop ax
        popf
.done:  ret

; vfs_sync_all: write everything changed on the pfs volumes (the sync system call); with AH = PFS_SYNC_CLEAN, mark
; them clean too (reboot and halt, kernel/syscall/sys_info.inc).
;   in:  AH = 0 or PFS_SYNC_CLEAN
;   out: CF clear; or CF set and AX = the first error
vfs_sync_all:
        mov al, PFS_SYNC_ALL
        STORAGE pfs_sync
        ret

; The kernel's routines the storage segment calls (KCALL), each a far entry: "call routine", then RETF. Their
; arguments, results and errors are the routines' own (their comment blocks).
        KGATE pit_wait
        KGATE pit_jiffies
        KGATE kernel_panic
        KGATE math_div32
        KGATE str_len
        KGATE str_equal_nocase
        KGATE char_lower
        KGATE time_from_civil
        KGATE mem_alloc_high
        KGATE machine_extended_kb
        KGATE gdt_write_descriptor
        KGATE clock_read
        KGATE cmos_read

        section .rodata
msg_storage_memory  db "storage_init: no memory for the storage segment", 0
