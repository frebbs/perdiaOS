; kernel/drivers/machine.inc: what the machine itself offers: memory sizes, and restarting it.
;
; Job: tell which CPU this is, ask the BIOS how much memory there is, and reboot the PC.
; The CPU is told by the top four bits (12-15) of the FLAGS register, which mean nothing to the program but behave
; differently on each chip: an 8086 (and 8088, V20, V30) always reads them as 1; a 286 in real mode always as 0; a
; 386 or later keeps what was written.
;   int 12h       conventional memory (below 640 KB) in KB, in AX: every PC BIOS has it.
;   int 15h 88h   extended memory (above 1 MB) in KB, in AX: AT-class BIOSes (286 and later). An 8086 PC's BIOS
;                 has no such function and returns with the carry flag set.
; A reboot is WARM when the BIOS finds 1234h in the word at 0040:0072 as it starts: it then skips the memory test.
; In protected mode the CPU cannot jump back into the BIOS: where there is no 8042 the kernel resets the CPU by a
; triple fault instead (kernel/pm/idt.inc's pm_idt_reset).
; The reset itself: on AT-class machines the keyboard controller (the 8042, port 64h) can pull the CPU's reset
; line when sent command FEh; where there is no 8042 (an 8086 PC), a far jump to FFFF:0000, where the CPU starts
; after a reset, runs the BIOS from its beginning.

BDA_SEGMENT         equ SEL_BDA         ; the BIOS data area (physical 400h; kernel/pm/gdt.inc)
BDA_RESET_FLAG      equ 0x0072
RESET_FLAG_WARM     equ 0x1234
KBC_COMMAND         equ 0x64
KBC_STATUS          equ 0x64
KBC_STATUS_BUSY     equ 0x02            ; the controller has not yet taken the last byte written to it
KBC_PULSE_RESET     equ 0xFE
CPU_8086            equ 0
CPU_286             equ 2
CPU_386             equ 3               ; or later
FLAGS_TOP_BITS      equ 0xF000

        section .text

        section .bss
machine_cpu         resb 1              ; what machine_detect found: CPU_8086, CPU_286 or CPU_386
machine_has_ext     resb 1              ; 1 when the BIOS could say how much extended memory there is
machine_conv_kb     resw 1
machine_ext_kb      resw 1

        section .text
        cpu 8086

; machine_detect: find the CPU and ask the BIOS for the memory sizes, once, in real mode before the switch to
; protected mode: there, the BIOS cannot be called, and FLAGS bits 12-14 (IOPL, NT) can be set at ring 0 even on a
; 286, so the CPU test below would take a 286 for a 386.
;   in:  nothing (real mode)
;   out: nothing (machine_cpu, machine_conv_kb, machine_ext_kb, machine_has_ext)
machine_detect:
        push ax
        call machine_flags_cpu
        mov [machine_cpu], al
        int 0x12                        ; conventional memory, KB
        mov [machine_conv_kb], ax
        mov byte [machine_has_ext], 0
        cmp byte [machine_cpu], CPU_286
        jb .done                        ; an 8086-class BIOS has no int 15h AH=88h
        clc
        mov ah, 0x88                    ; extended memory, KB
        int 0x15
        jc .done
        mov [machine_ext_kb], ax
        mov byte [machine_has_ext], 1
.done:  pop ax
        ret

; machine_bios_puts: print a string through the BIOS (int 10h teletype), for the one message the kernel gives before
; it has a console: that it needs a 286. Real mode only.
;   in:  DS:SI = the string
;   out: nothing
machine_bios_puts:
        push ax
        push bx
        push si
.next:  lodsb
        test al, al
        jz .done
        mov ah, 0x0E
        mov bx, 0x0007
        int 0x10
        jmp .next
.done:  pop si
        pop bx
        pop ax
        ret

; machine_flags_cpu: which CPU this is, from how it treats FLAGS bits 12-15 (real mode only: see machine_detect).
;   in:  nothing
;   out: AL = CPU_8086, CPU_286 or CPU_386
machine_flags_cpu:
        push bx
        pushf                           ; the flags as they were, put back at the end
        pushf
        pop bx
        and bx, ~FLAGS_TOP_BITS & 0xFFFF ; try to clear the top bits
        push bx
        popf
        pushf
        pop bx
        and bx, FLAGS_TOP_BITS
        cmp bx, FLAGS_TOP_BITS
        je .i8086                       ; they stayed set: an 8086
        pushf
        pop bx
        or bx, FLAGS_TOP_BITS           ; try to set them
        push bx
        popf
        pushf
        pop bx
        test bx, FLAGS_TOP_BITS
        jz .i286                        ; they stayed clear: a 286
        mov al, CPU_386
        jmp .done
.i286:  mov al, CPU_286
        jmp .done
.i8086: mov al, CPU_8086
.done:  popf
        pop bx
        ret

        cpu 286

; machine_cpu_type: which CPU this is (found by machine_detect before protected mode).
;   in:  nothing
;   out: AL = CPU_8086, CPU_286 or CPU_386
machine_cpu_type:
        mov al, [machine_cpu]
        ret

; machine_conventional_kb: conventional memory, as the BIOS counted it (asked by machine_detect).
;   in:  nothing
;   out: AX = KB (at most 640)
machine_conventional_kb:
        mov ax, [machine_conv_kb]
        ret

; machine_extended_kb: memory above 1 MB, as the BIOS counted it (asked by machine_detect).
;   in:  nothing
;   out: CF clear and AX = KB; or CF set when the BIOS could not say
machine_extended_kb:
        cmp byte [machine_has_ext], 1
        jne .unknown
        mov ax, [machine_ext_kb]
        clc
        ret
.unknown:
        stc
        ret

; machine_reboot: restart the PC, warm (skipping the BIOS memory test). Does not return.
;   in:  nothing
machine_reboot:
        cli
        mov ax, BDA_SEGMENT
        mov ds, ax
        mov word [BDA_RESET_FLAG], RESET_FLAG_WARM
        mov cx, 0xFFFF                  ; wait (a while, not for ever) for the 8042 to be free
.wait:  in al, KBC_STATUS
        cmp al, 0xFF                    ; no controller at all: go straight to the jump
        je .jump
        test al, KBC_STATUS_BUSY
        loopnz .wait
        mov al, KBC_PULSE_RESET
        out KBC_COMMAND, al
        mov cx, 0xFFFF                  ; give the reset time to happen
.settle:
        loop .settle
.jump:  lidt [pm_idt_reset]              ; no 8042: an IDT of size 0, then an interrupt: the CPU cannot even report
        int 3                           ; the fault, shuts down (a triple fault), and the board resets it
