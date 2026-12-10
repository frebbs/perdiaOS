; kernel/proc/fpu.inc: the floating-point unit (the 80287 beside a 286): finding it, and giving each process its own.
;
; Job: the FPU (a "maths coprocessor": a second chip, the 80287, in a socket beside the 286; inside the CPU from the
; 486DX on) does arithmetic on real numbers. It has eight 80-bit registers used as a stack (ST0-ST7), a CONTROL WORD
; (rounding, precision, which errors are MASKED: answered with a default result such as infinity, instead of
; reported), a STATUS WORD (the errors seen, the stack's top) and a TAG WORD (which registers hold a number): 94
; bytes in all, as FNSAVE writes them. There is one FPU and many processes, so the kernel must make each process
; believe the FPU is its own.
;
; FINDING IT (fpu_init). FNINIT, then FNSTSW into a word that held 5A5Ah: a coprocessor writes a status of 0 over
; its low byte, an empty socket leaves the word alone. Then FNSTCW: after FNINIT the control word's low six bits (the
; masks) are all set, 3Fh. The "N" forms do not wait for the coprocessor, so they cannot hang on an empty socket.
; The line "fpu: present" or "fpu: none" follows the kernel's banner; programs read the answer in sysinfo's fpu
; byte (kernel/syscall/calls.inc). A kernel assembled with -DPERDIA_NO_FPU does not look and behaves as on a machine
; without one, so the tests can run that case on QEMU, whose CPU always has an FPU.
;
; THE MACHINE STATUS WORD has three bits about the FPU, set here with LMSW:
;   MP (bit 1) "monitor processor": with it, WAIT traps as the FPU's instructions do while TS is set
;   EM (bit 2) "emulate": every FPU instruction traps with #NM (interrupt 7) instead of running
;   TS (bit 3) "task switched": the next FPU instruction traps with #NM; CLTS clears it
; With an FPU: MP set, EM clear. Without one: EM set, MP clear: a program that uses the FPU then ends at its first
; FPU instruction ("no coprocessor (#NM)", SIGILL: kernel/pm/idt.inc) instead of computing rubbish or hanging.
; There is no emulator (TECH_DEBT.md).
;
; LAZY SWITCHING. Saving and loading 94 bytes at every switch would make every process pay for the few that
; compute. Instead fpu_owner names the process whose numbers are in the FPU now, and each switch only sets TS
; (fpu_switch, from sched_load), unless the process switched to is that owner. The first FPU instruction a process
; then executes traps (fpu_nm): the handler clears TS, saves the owner's state into the owner's save area (FNSAVE),
; loads the running process's (FRSTOR), or gives it a fresh FPU (FNINIT) when it never used one, makes it the
; owner, and returns to the same instruction, which now runs. A process that never touches the FPU costs nothing.
; The save areas (FPU_STATE_SIZE bytes a process) are in the process area (SEL_PROC, PROC_FPU after the process's
; LDT: kernel/proc/proc.inc), outside the kernel's 64 KB. fork gives the child a copy of the parent's state
; (fpu_fork); exit and execve drop it (fpu_drop): a new program starts with a fresh FPU.
;
; ERRORS. An error that is not masked (a division by zero with its mask cleared, say) must end the program with
; SIGFPE. A 486 can report it as exception 16 (#MF: kernel/pm/idt.inc), but the 286 has no such pin on an AT-class
; board: the 287's ERROR line is wired to IRQ 13, through a latch that a write to port F0h clears. (A 486 keeps the
; AT's way while CR0's NE bit is clear, which LMSW cannot reach: QEMU's errors come through IRQ 13 too.) The 287
; computes while the CPU goes on, so the interrupt may arrive a few instructions late, or after a switch: it is the
; FPU's OWNER that made the error, whoever is running. fpu_irq clears the latch and the error's flags, and ends
; the owner: at once, as a fault, when it was interrupted at ring 3 and SIGFPE's action is the default one; else by
; posting SIGFPE to it: a process that ignores it goes on (its error flags cleared), and one with a handler runs it
; at its next return to ring 3, with the FPU's status word (TD-242, paid: kernel/syscall/sig_deliver.inc). One case
; is left:
; the owner made an error, and another process took the FPU before the error was reported (the 287 was still
; computing at the switch; or the CPU is a 486, which reports an error only at the owner's NEXT FPU instruction).
; fpu_nm sees it in the state it has just saved (the status word's ES bit) and posts SIGFPE to the old owner
; there; the interrupt, if it still comes, then finds no error in the FPU and blames no one.

MSW_MP              equ 0x0002
MSW_EM              equ 0x0004
MSW_TS              equ 0x0008
FPU_STATE_SIZE      equ 94              ; what FNSAVE writes: 14 bytes of control, status, tags and pointers, 8 x 10 of numbers
FPU_ENV_SIZE        equ 14              ; what FNSTENV writes: the first 14 bytes of FNSAVE's
FPU_ENV_STATUS      equ 2               ; in it: the status word, whose low byte holds the error flags
FPU_STATUS_ES       equ 0x80            ; of them: "error summary", set while an error that is not masked waits
FPU_IRQ             equ 13
FPU_LATCH_PORT      equ 0xF0            ; any write clears the board's latch of the 287's ERROR line
FPU_PROBE           equ 0x5A5A          ; written over by FNSTSW only when a coprocessor answers
FPU_CONTROL_MASK    equ 0x103F          ; FNINIT's control word, masked: 003Fh on an 8087, 287 or 387
FPU_CONTROL_INIT    equ 0x003F
VECTOR_NM           equ 7

        section .rodata
msg_fpu             db "fpu: ", 0
msg_fpu_present     db "present", 13, 10, 0
msg_fpu_none        db "none", 13, 10, 0

        section .bss
        alignb 2
fpu_owner           resw 1              ; the entry of the process whose state is in the FPU, or 0
fpu_present         resb 1              ; 1 when fpu_init found an FPU

        section .text

; fpu_init: look for the FPU, set the machine status word for what was found, take interrupt 7 and IRQ 13 when
; there is one, and say which on the console.
;   in:  nothing (the console is ready; no process yet)
;   out: nothing
fpu_init:
        pusha
        mov si, msg_fpu
        call console_puts
        mov si, msg_fpu_none
        smsw ax
        and al, ~(MSW_EM | MSW_TS) & 0xFF
        or al, MSW_MP
        lmsw ax                         ; the FPU's instructions run, for the look
%ifndef PERDIA_NO_FPU
        fninit
        mov word [fpu_owner], FPU_PROBE ; (the word is free until the first process: the probe's scratch)
        fnstsw [fpu_owner]
        cmp byte [fpu_owner], 0
        jne .none
        fnstcw [fpu_owner]
        mov bx, [fpu_owner]
        and bx, FPU_CONTROL_MASK
        cmp bx, FPU_CONTROL_INIT
        jne .none
        fsetpm                          ; a 287 is told the CPU is in protected mode (later ones ignore it)
        inc byte [fpu_present]
        push ax
        mov al, VECTOR_NM
        mov dx, fpu_nm
        mov cl, GATE_INT286
        call idt_set_gate
        mov al, FPU_IRQ
        mov bx, fpu_irq
        call pic_set_handler
        call pic_unmask
        pop ax
        mov si, msg_fpu_present
        jmp .say
%endif
.none:  xor al, MSW_MP | MSW_EM         ; no FPU: its instructions trap (EM), WAIT does not (MP clear)
        lmsw ax
.say:   mov word [fpu_owner], 0
        call console_puts
        popa
        ret

; fpu_switch: a process is about to run: the FPU is its own only if it is the owner; if not, its next FPU
; instruction must trap (TS).
;   in:  BX = the entry of the process that runs next
;   out: nothing
fpu_switch:
        push ax
        smsw ax
        or al, MSW_TS
        lmsw ax
        cmp bx, [fpu_owner]
        jne .done
        clts
.done:  pop ax
        ret

; fpu_nm: interrupt 7 (#NM) where there is an FPU: the running process executed an FPU instruction (or WAIT) with
; TS set. Give it the FPU: the owner's state out to the owner's save area, this process's in (or a fresh FPU for its
; first use). Returns to the instruction, which then runs. The kernel itself never uses the FPU, so this comes from
; ring 3, on the process's kernel stack: SS is the process area, where the save areas are.
;   in:  nothing (an exception; interrupts off)
;   out: nothing; every register kept
fpu_nm:
        push bx
        push di
        push ds
        push SEL_KDATA
        pop ds
        clts
        mov bx, [proc_current]
        mov di, [fpu_owner]
        cmp di, bx
        je .done
        test di, di
        jz .load
        push bx
        mov bx, [di + proc_t.ctx]
        fnsave [ss:bx + PROC_FPU]       ; (FNSAVE leaves the FPU as FNINIT does)
        fwait                           ; a 287 writes while the CPU goes on: wait until the area is whole
        test byte [ss:bx + PROC_FPU + FPU_ENV_STATUS], FPU_STATUS_ES
        jz .saved
        push ax
        mov ax, [ss:bx + PROC_FPU + FPU_ENV_STATUS]
        mov [ss:bx + PROC_SIG_INFO], ax ; (for its handler: kernel/syscall/sig_deliver.inc)
        pop ax
        mov byte [ss:bx + PROC_FPU + FPU_ENV_STATUS], 0 ; the owner left an error not yet reported: it is
        mov bx, di                      ; reported now, to the owner (fpu_irq will find no error in the FPU)
        push ax
        mov al, SIGFPE
        call proc_signal_post
        pop ax
.saved: pop bx
.load:  mov [fpu_owner], bx
        mov di, [bx + proc_t.ctx]
        cmp byte [bx + proc_t.fpu], 0
        mov byte [bx + proc_t.fpu], 1
        je .fresh
        frstor [ss:di + PROC_FPU]
        jmp .done
.fresh: fninit
.done:  pop ds
        pop di
        pop bx
        iret

; fpu_irq: IRQ 13: the FPU reports an error that is not masked. Clear the board's latch and the FPU's error, and
; end the FPU's owner with SIGFPE: as a fault (pm_fault, with its line on the console) when the owner is the running
; process and was interrupted in its own code; else by a signal, taken on its way back to ring 3.
;   in:  nothing (an interrupt)
;   out: nothing; every register kept (when it returns)
fpu_irq:
        push ax
        push bx
        push dx
        push bp
        push ds
        push SEL_KDATA
        pop ds
        mov bp, sp
        xor al, al
        out FPU_LATCH_PORT, al
        mov al, FPU_IRQ
        call pic_eoi
        clts
        sub sp, FPU_ENV_SIZE            ; clear the FPU's error flags: its environment out, the flags' byte
        mov bx, sp                      ; zeroed, and in again. (FNCLEX would do on a real board; QEMU drops the
        fnstenv [ss:bx]                 ; latch only when a status word with no error is loaded.)
        fwait
        mov dx, [ss:bx + FPU_ENV_STATUS]        ; DX = the status, for a handler
        mov al, FPU_STATUS_ES
        and al, [ss:bx + FPU_ENV_STATUS]        ; AL: was there an error in the FPU?
        mov byte [ss:bx + FPU_ENV_STATUS], 0
        fldenv [ss:bx]
        add sp, FPU_ENV_SIZE
        mov bx, [proc_current]
        call fpu_switch                 ; TS as it was
        test al, al
        jz .done                        ; none: fpu_nm reported it when it saved the state that held it
        mov ax, bx
        mov bx, [fpu_owner]
        test bx, bx
        jz .done
        push bx
        mov bx, [bx + proc_t.ctx]
        mov [ss:bx + PROC_SIG_INFO], dx ; the status, for its handler (kernel/syscall/sig_deliver.inc)
        pop bx
        cmp ax, bx
        jne .post
        test byte [bp + 10 + 2], RPL3   ; the interrupted CS, above the five registers pushed here
        jz .post
        push cx
        push si
        mov al, SIGFPE
        call proc_signal_handler        ; CX = its action
        pop si
        test cx, cx
        pop cx
        jnz .post                       ; a handler, or SIG_IGN (the signal is thrown away; the error is cleared)
        pop ds
        pop bp
        pop dx
        pop bx
        pop ax
        push 0                          ; the frame of an exception with no error code (kernel/pm/idt.inc)
        push VECTOR_MF
        jmp pm_fault
.post:  mov al, SIGFPE
        call proc_signal_post
.done:  pop ds
        pop bp
        pop dx
        pop bx
        pop ax
        iret

; fpu_fork: a child starts with a copy of its parent's FPU state. The parent's state is first brought from the FPU
; to its save area if it is the owner (the FPU then belongs to no one: the parent loads it again at its next use).
;   in:  BX = the child's entry, SI = the parent's (the running process)
;   out: nothing
fpu_fork:
        pusha
        mov al, [si + proc_t.fpu]
        mov [bx + proc_t.fpu], al
        test al, al
        jz .done                        ; the parent never used the FPU
        mov di, [si + proc_t.ctx]
        cmp si, [fpu_owner]
        jne .copy
        clts
        fnsave [ss:di + PROC_FPU]
        fwait
        mov word [fpu_owner], 0
        call fpu_switch                 ; (BX is not the owner: TS set)
.copy:  lea si, [di + PROC_FPU]
        mov di, [bx + proc_t.ctx]
        add di, PROC_FPU
        push ds
        push es
        push ss                         ; both areas are in the process area, which SS names in a system call
        pop ds
        push ss
        pop es
        mov cx, FPU_STATE_SIZE / 2
        rep movsw
        pop es
        pop ds
.done:  popa
        ret

; fpu_drop: a process ends, or becomes another program (execve): its FPU state is forgotten, and the FPU is no
; one's if it was the owner.
;   in:  BX = its entry
;   out: nothing; the flags changed
fpu_drop:
        mov byte [bx + proc_t.fpu], 0
        cmp bx, [fpu_owner]
        jne .done
        mov word [fpu_owner], 0
        call fpu_switch                 ; TS: a new program's first FPU instruction gets a fresh FPU
.done:  ret
