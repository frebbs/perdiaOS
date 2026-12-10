; kernel/pm/idt.inc: the interrupt descriptor table, and what happens on a CPU fault.
;
; Job: in protected mode the CPU finds interrupt handlers in the IDT instead of the real-mode vector table at
; 0000:0000. Each of its 256 entries is an 8-byte GATE: the handler's offset (bytes 0-1), its code selector (2-3), a
; zero byte, an access byte (present, the DPL that may call it with INT, and type 6, a 286 interrupt gate, which
; clears IF on entry), and two zero bytes. Vectors 0-31 are the CPU's own exceptions (faults): divide error (#DE),
; invalid opcode (#UD), general protection (#GP) and the rest. The interrupt controllers are moved to 20h-2Fh
; (kernel/pm/switch.inc) so their IRQs are not taken for faults; INT 80h is the system call, the one gate with DPL 3.
; A vector with no handler is marked not present: using it faults.
;
; A FAULT in a program (its CS has RPL 3) ends the program as Linux ends one on a signal: #GP, #SS, #NP and the
; rest are SIGSEGV (11), #UD is SIGILL (4), #DE is SIGFPE (8); #NM, an FPU instruction on a machine with no FPU, is
; SIGILL, and #MF, an FPU error, SIGFPE (with an FPU, interrupt 7 and IRQ 13 are kernel/proc/fpu.inc's, which sends
; the 287's errors here as #MF). When the program has a handler for that signal and does not block it, the handler
; runs (proc_signal_caught; kernel/syscall/sig_deliver.inc makes its frame) and the program goes on as it returns;
; otherwise the kernel prints a line about it, as Linux's dmesg does, and the process ends through the same path as
; exit (proc_exit); its parent (the shell) carries on. A
; fault in the kernel itself is a panic that names the fault and where it happened.
;
; The CPU pushes FLAGS, CS and IP (and, coming from ring 3, SS and SP first); for #DF, #TS, #NP, #SS and #GP it then
; pushes an error code (for a selector fault: the selector). Each vector's stub pushes 0 where there is no error
; code, then the vector's number, so pm_fault always finds the same frame.
;
; WHERE THE TABLE IS. The IDT is one of the kernel's tables (section .ktab, KTAB_SEG: kernel/pm/gdt.inc), outside the
; kernel's 64 KB; its physical address is known when the kernel is assembled (KTAB_BASE + its offset), so LIDT's
; operand is a constant. pm_enter loads it before the switch; idt_init fills it in at the start of pm_main, once the
; tables' segment can be reached and has been zeroed (every vector not present). Between the two, with interrupts
; off, a CPU fault would find no gate and reset the machine (a triple fault) rather than print a panic.

IDT_ENTRIES         equ 256
GATE_INT286         equ 0x86            ; present, DPL 0, 286 interrupt gate
GATE_INT286_DPL3    equ 0xE6            ; the same, callable from ring 3 (INT 80h)
FAULTS              equ 32
VECTOR_DE           equ 0
VECTOR_UD           equ 6
VECTOR_MF           equ 16              ; (the signals' numbers: kernel/syscall/calls.inc)

; The stack as pm_fault finds it, after its own pushes (lowest address first).
struc fault_frame_t
    .es         resw 1
    .ds         resw 1
    .di         resw 1                  ; PUSHA's order: DI, SI, BP, SP, BX, DX, CX, AX from the bottom
    .si         resw 1
    .bp         resw 1
    .sp         resw 1
    .bx         resw 1
    .dx         resw 1
    .cx         resw 1
    .ax         resw 1
    .vector     resw 1
    .error      resw 1
    .ip         resw 1
    .cs         resw 1
    .flags      resw 1
endstruc

; FAULT_STUB n: the entry for exception n.
%macro FAULT_STUB 1
pm_fault_%1:
%if (%1 = 8) || ((%1 >= 10) && (%1 <= 14)) || (%1 = 17)
%else
        push 0                          ; no error code from the CPU: push one, so every frame is alike
%endif
        push %1
        jmp pm_fault
%endmacro

        section .ktab
        alignb 8
pm_idt              resb IDT_ENTRIES * 8

PM_IDT_PHYSICAL     equ KTAB_BASE + (pm_idt - ktab_start)

        section .data
; LIDT's operand: the table's limit and its physical base (24 bits, and a byte the 286 ignores).
pm_idt_ptr          dw IDT_ENTRIES * 8 - 1
                    dw PM_IDT_PHYSICAL & 0xFFFF, PM_IDT_PHYSICAL >> 16
; An IDT of size 0: loading it and then interrupting makes the CPU shut down (a triple fault), which resets it.
pm_idt_reset        dw 0, 0, 0

        section .rodata
pm_fault_stubs:
%assign vector 0
%rep FAULTS
        dw pm_fault_%[vector]
%assign vector vector + 1
%endrep
pm_fault_names:
        dw fault_de, fault_db, fault_nmi, fault_bp, fault_of, fault_br, fault_ud, fault_nm
        dw fault_df, fault_cso, fault_ts, fault_np, fault_ss, fault_gp, fault_other, fault_other
        dw fault_mf
        times FAULTS - 17 dw fault_other
fault_de            db "divide error (#DE)", 0
fault_db            db "debug (#DB)", 0
fault_nmi           db "non-maskable interrupt", 0
fault_bp            db "breakpoint (#BP)", 0
fault_of            db "overflow (#OF)", 0
fault_br            db "bound range (#BR)", 0
fault_ud            db "invalid opcode (#UD)", 0
fault_nm            db "no coprocessor (#NM)", 0
fault_df            db "double fault (#DF)", 0
fault_cso           db "coprocessor segment overrun", 0
fault_ts            db "invalid TSS (#TS)", 0
fault_np            db "segment not present (#NP)", 0
fault_ss            db "stack fault (#SS)", 0
fault_gp            db "general protection fault (#GP)", 0
fault_mf            db "coprocessor error (#MF)", 0
fault_other         db "CPU exception", 0
msg_fault_pid       db "[pid ", 0
msg_fault_killed    db "] killed: ", 0
msg_fault_at        db " at ", 0
msg_fault_error     db ", error ", 0
msg_fault_kernel    db "kernel: ", 0

        section .text

%assign vector 0
%rep FAULTS
        FAULT_STUB vector
%assign vector vector + 1
%endrep

; idt_init: fill the IDT: exceptions to their stubs, the interrupt controllers' vectors to idt_irq_default (the
; rest stay not present: kernel_clear_ktab has zeroed them). Runs in protected mode, at the start of pm_main.
;   in:  nothing (interrupts off)
;   out: nothing
idt_init:
        push ax
        push bx
        push cx
        push dx
        xor bx, bx                      ; the exceptions
.fault: mov dx, [pm_fault_stubs + bx]
        mov ax, bx
        shr ax, 1
        mov cl, GATE_INT286
        call idt_set_gate
        add bx, 2
        cmp bx, FAULTS * 2
        jb .fault
        mov ax, PIC_IRQ0_VECTOR         ; the sixteen IRQs, until their drivers take them
.irq:   mov dx, idt_irq_default
        mov cl, GATE_INT286
        call idt_set_gate
        inc ax
        cmp ax, PIC_IRQ0_VECTOR + 16
        jb .irq
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; idt_set_gate: point an IDT entry at a handler in the kernel's code.
;   in:  AL = the vector, DX = the handler's offset, CL = the access byte (GATE_INT286 or GATE_INT286_DPL3)
;   out: nothing
idt_set_gate:
        push ax
        push bx
        pushf
        cli
        xor ah, ah
        mov bx, ax
        shl bx, 1
        shl bx, 1
        shl bx, 1                       ; 8 bytes a gate
        push es
        push KTAB_SEG                   ; the IDT is in the kernel's tables
        pop es
        mov [es:pm_idt + bx], dx
        mov word [es:pm_idt + bx + 2], SEL_KCODE
        mov byte [es:pm_idt + bx + 4], 0
        mov [es:pm_idt + bx + 5], cl
        mov word [es:pm_idt + bx + 6], 0
        pop es
        popf
        pop bx
        pop ax
        ret

; idt_irq_default: an IRQ no driver has taken: acknowledge it to the interrupt controller(s) and go on.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
idt_irq_default:
        push ax
        mov al, PIC_EOI
        out PIC_SLAVE_COMMAND, al       ; harmless when it was the master's: a stray EOI there is ignored
        out PIC_MASTER_COMMAND, al
        pop ax
        iret

; pm_fault: what every exception's stub jumps to, with the vector and an error code pushed (see the file's comment).
; Does not return: a program is ended (the shell goes on); a fault in the kernel is a panic.
;   in:  the fault frame on the stack (on the process's kernel stack, for a fault at ring 3)
pm_fault:
        pusha
        push ds
        push es
        mov ax, SEL_KDATA
        mov ds, ax
        mov es, ax
        cld
        mov bp, sp
        test byte [bp + fault_frame_t.cs], RPL3
        jz .kernel
        mov ax, [bp + fault_frame_t.vector]
        mov dx, SIGSEGV
        cmp ax, VECTOR_UD
        je .ill
        cmp ax, VECTOR_NM               ; an FPU instruction on a machine with no FPU (kernel/proc/fpu.inc)
        jne .not_ud
.ill:   mov dx, SIGILL
.not_ud:
        cmp ax, VECTOR_DE
        je .fpe
        cmp ax, VECTOR_MF
        jne .signal
.fpe:   mov dx, SIGFPE
.signal:
        mov al, dl
        call proc_signal_caught         ; a handler that does not block it takes it (kernel/syscall/sys_signal.inc)
        jc .kill
        call proc_user_return           ; its frame (kernel/syscall/sig_deliver.inc)
        pop es
        pop ds
        popa
        add sp, 4                       ; the vector and the error code
        iret
.kill:  mov si, msg_fault_pid           ; "[pid 2] killed: general protection fault (#GP) at 0043:0012, error 0000"
        call console_puts
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        call console_put_dec
        mov si, msg_fault_killed
        call console_puts
        call .describe
        mov ax, dx                      ; the wait status: the signal's number
        jmp proc_exit
.kernel:
        mov si, msg_fault_kernel
        call console_puts
        call .describe
        mov si, msg_fault_kernel_end
        jmp kernel_panic
.describe:                              ; the fault's name, CS:IP and error code
        mov bx, [bp + fault_frame_t.vector]
        and bx, FAULTS - 1
        shl bx, 1
        mov si, [pm_fault_names + bx]
        call console_puts
        mov si, msg_fault_at
        call console_puts
        mov ax, [bp + fault_frame_t.cs]
        call console_put_hex16
        mov al, ':'
        call console_putc
        mov ax, [bp + fault_frame_t.ip]
        call console_put_hex16
        mov si, msg_fault_error
        call console_puts
        mov ax, [bp + fault_frame_t.error]
        call console_put_hex16
        call console_newline
        ret

        section .rodata
msg_fault_kernel_end db "a CPU fault in the kernel", 0
