; kernel/syscall/syscall.inc: the system call entry, int 80h.
;
; Job: the one door from a program into the kernel (docs/CONVENTIONS.md, "System calls"). A program puts the call's
; number in AX and its arguments in BX, CX, DX, SI, DI, and executes INT 80h. The CPU then pushes the flags, CS and
; IP and jumps to the address in entry 80h of the interrupt vector table (0000:0200; syscall_init puts
; syscall_entry there). syscall_entry saves the caller's registers, remembers the caller's data segment (a pointer
; argument is an offset in it), switches to the kernel's data segment and to the kernel's own stack, looks the
; number up in the table and calls the handler. The handler returns CF clear and its result in AX, or CF set and a
; positive errno in AX; the entry turns the latter into -errno. It then goes back to the caller's stack, pops the
; registers and IRETs: IRET pops IP, CS and the flags, and the program continues after its INT 80h.
;
; THE USER FRAME. What the entry pushes (the registers), with what INT pushed above it (IP, CS, FLAGS, SP, SS), is a
; user_frame_t, at the top of the process's kernel stack, named by syscall_user_ss:syscall_user_sp. It is the
; caller's whole state but AX, so the calls that change what runs work by changing it: fork copies it onto the
; child's kernel stack (kernel/proc/proc.inc), execve writes a new one that starts the new program
; (sys_exec.inc). syscall_user_ds, syscall_user_ss, syscall_user_sp and syscall_faulted belong to the call under
; way: a call that sleeps finds them again, because the scheduler saves them with its registers.
;
; A CALL MAY SLEEP (a read of the terminal, nanosleep, wait4): another process then runs on its own kernel stack,
; and this one goes on when it is woken. Calls do not nest (nothing in the kernel makes a system call), and the
; kernel is not preempted, so a call runs undisturbed between the places where it sleeps.
;
; The table is built by the SYSCALL macro: each use adds a (number, handler) pair to the .systab section, between
; syscall_table and syscall_table_end (kernel/kernel.asm). A handler gets the arguments in BX, CX, DX, SI, DI, with
; DS = ES = SS = the kernel's segment, and may change any register but those (and BP, DS, ES are restored for it).
;
; copy_from_user and copy_to_user are the only way the kernel touches a program's memory, through the caller's
; own segment (its LDT's data selector), and they check the pointer first (user_check).

FLAGS_IF            equ 0x0200          ; the interrupt flag, in FLAGS

; The caller's state, as syscall_entry leaves it on the caller's stack: lowest address (the last pushed) first.
struc user_frame_t
    .es         resw 1
    .ds         resw 1
    .bp         resw 1
    .di         resw 1
    .si         resw 1
    .dx         resw 1
    .cx         resw 1
    .bx         resw 1
    .ip         resw 1                  ; pushed by INT: where the caller continues
    .cs         resw 1
    .flags      resw 1
    .sp         resw 1                  ; pushed by INT only when the caller ran at ring 3 (a program): its stack,
    .ss         resw 1                  ; which IRET takes back when it returns to ring 3
endstruc

; One table entry.
struc syscall_entry_t
    .number     resw 1
    .handler    resw 1
endstruc

; SYSCALL number, handler: add a system call to the table.
%macro SYSCALL 2
        section .systab
        dw %1, %2
        section .text
%endmacro

        section .data
syscall_user_ds     dw 0                ; the caller's data segment, while a call runs
syscall_user_ss     dw 0                ; the caller's stack: its user_frame_t is at syscall_user_ss:syscall_user_sp
syscall_user_sp     dw 0
syscall_faulted     dw 0                ; 1 once copy_from_user/copy_to_user met a bad pointer: the call gives -EFAULT
syscall_restart     dw 0                ; the call's number when it returned -EINTR: a signal may start it again
                                        ; (kernel/syscall/sig_deliver.inc); else 0

        section .text

; syscall_init: point the IDT's gate 80h at syscall_entry, with DPL 3 so that programs at ring 3 may use it.
;   in:  nothing
;   out: nothing
syscall_init:
        push ax
        push cx
        push dx
        mov al, SYSCALL_VECTOR
        mov dx, syscall_entry
        mov cl, GATE_INT286_DPL3
        call idt_set_gate
        pop dx
        pop cx
        pop ax
        ret

; syscall_entry: what INT 80h runs (see the file's comment for the register contract).
;   in:  AX = the call's number; BX, CX, DX, SI, DI = its arguments; DS = the caller's data segment
;   out: AX = the result, or -errno; every other register as it was (or as execve or exit set it: another
;        program's, when the call changed which one runs)
syscall_entry:
        sti                             ; INT cleared IF: let the timer and keyboard run during the call
        cld
        push bx                         ; the user frame (user_frame_t), on the caller's stack
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        mov bp, ds
        push SEL_KDATA
        pop ds
        mov [syscall_user_ds], bp
        mov word [syscall_faulted], 0
        mov word [syscall_restart], 0
        mov [syscall_user_ss], ss       ; the frame, on the process's kernel stack: the stack the call runs on
        mov [syscall_user_sp], sp
        push ds
        pop es
        mov bp, syscall_table
.find:  cmp bp, syscall_table_end
        jae .nosys
        cmp ax, [ds:bp + syscall_entry_t.number]
        je .call
        add bp, syscall_entry_t_size
        jmp .find
.call:  push ax
        call [ds:bp + syscall_entry_t.handler]
        pop bp                          ; BP = the call's number
        jnc .return
        cmp ax, EINTR
        jne .error
        cmp bp, SYS_pause               ; (they wait for a signal: never started again)
        je .error
        cmp bp, SYS_sigsuspend
        je .error
        mov [syscall_restart], bp       ; a signal may start it again (kernel/syscall/sig_deliver.inc)
.error: neg ax                          ; CF set: AX is the errno; the caller gets -errno
        jmp .return
.nosys: mov ax, -ENOSYS
.return:
        cmp word [syscall_faulted], 0   ; a pointer argument failed copy_from_user's or copy_to_user's check
        je .checked
        mov ax, -EFAULT
.checked:
        jmp syscall_resume

; syscall_resume: go back to the caller whose frame syscall_user_ss:syscall_user_sp names, at ring 3: first give way
; to another process if the quantum is used up, and act on the pending signals (proc_return); then restore the
; registers from the frame and IRET. The end of every system call, the start of a new program (execve) and of a
; new child (fork). Does not return.
;   in:  AX = the result for the caller; syscall_user_ss:syscall_user_sp = its frame
syscall_resume:
        call proc_return
        cli
        mov ss, [syscall_user_ss]       ; the frame (the stack is the same one, unless execve or fork laid it out)
        mov sp, [syscall_user_sp]
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        iret

USER_READ           equ 0
USER_WRITE          equ 1

; user_check: may the caller's segment be read (or written) at [offset, offset + count)? The CPU answers from the
; selector's descriptor, as Linux's access_ok asks: VERR or VERW says whether this privilege level may read or write
; through it at all, and LSL gives its limit (its last valid offset), which the range must not pass. A failed
; check sets syscall_faulted, so the whole call returns -EFAULT.
;   in:  BX = the offset, CX = the count, AL = USER_READ or USER_WRITE
;   out: CF clear when the access is allowed; CF set when not
user_check:
        jcxz .ok                        ; nothing to touch
        push dx
        push si
        mov si, [syscall_user_ds]
        cmp al, USER_WRITE
        je .write
        verr si
        jnz .bad
        jmp .limit
.write: verw si
        jnz .bad
.limit: lsl dx, si                      ; DX = the segment's limit
        jnz .bad
        mov si, cx
        dec si
        add si, bx                      ; the last byte's offset
        jc .bad                         ; past 64 KB
        cmp si, dx
        ja .bad
        pop si
        pop dx
.ok:    clc
        ret
.bad:   pop si
        pop dx
        mov word [syscall_faulted], 1
        stc
        ret

; user_readable: may the caller's segment be read at [SI, SI + CX)? user_check for a read, its registers kept: a
; writer whose destination must not be touched by a failed copy (a file's bytes, kernel/fs/ramfs.inc and
; kernel/fs/vfs_pfs.inc) asks first, because copy_from_user zeroes its destination on a failure.
;   in:  SI = the offset in the caller's segment, CX = the count
;   out: CF clear when it may; CF set (and syscall_faulted = 1) when not
user_readable:
        push ax
        push bx
        mov bx, si
        mov al, USER_READ
        call user_check
        pop bx
        pop ax
        ret

; copy_from_user: copy bytes from the calling program's data segment into the kernel. When the range fails
; user_check, the destination is filled with zeros instead, so a caller that goes on never acts on what an earlier
; call left in the buffer; but zeros are not the caller's data either, so a call that changes something lasting (a
; file, a disk, the clock, a terminal) tests CF straight after the copy and returns EFAULT before the change.
; Every call is followed by that test, or marked "; (a fault reads zeros)" where zeros do no harm (the repo.user_copy
; test checks it: tests/check_user_copy.py). The kernel's side is ES:DI, so a buffer in the kernel's tables is
; reached as copy_to_user_es reaches one: the caller loads ES with KTAB_SEG and puts it back (/dev/ttyS0's buffer:
; kernel/fs/ttys.inc).
;   in:  SI = the offset in the caller's segment, ES:DI = where the bytes go (ES the kernel's data or KTAB_SEG),
;        CX = how many bytes
;   out: CF clear and the bytes copied; or CF set, ES:DI's CX bytes zeros and syscall_faulted = 1 (the call then
;        gives -EFAULT, whatever the handler returns)
copy_from_user:
        call user_readable
        jc .zeros
        push cx
        push si
        push di
        push ds
        mov ds, [syscall_user_ds]
        shr cx, 1                       ; DS:SI (the caller's) to ES:DI (the kernel's), by words
        rep movsw
        adc cx, cx                      ; the odd byte, if any
        rep movsb
        pop ds
        pop di
        pop si
        pop cx
        ret                             ; (CF clear: ADC left none, and SHR's is gone)
.zeros: push ax
        push cx
        push di
        xor al, al
        rep stosb
        pop di
        pop cx
        pop ax
        stc
        ret

; user_fault_after: a read or write met a bad pointer part way: as on Linux, the bytes done so far are the result, and
; only a call that did none gives EFAULT (a tail for the handlers).
;   in:  AX = the bytes done before the fault
;   out: CF clear and AX kept, syscall_faulted cleared (the call returns AX); or CF set and AX = EFAULT when AX was 0
user_fault_after:
        test ax, ax
        jz .none
        mov word [syscall_faulted], 0
        clc
        ret
.none:  mov ax, EFAULT
        stc
        ret

; copy_to_user: copy bytes from the kernel into the calling program's data segment (nothing, when the range fails
; user_check).
;   in:  SI = the offset in the kernel's segment, DI = the offset in the caller's, CX = how many bytes
;   out: nothing
copy_to_user:
        push es
        push ds
        pop es
        call copy_to_user_es
        pop es
        ret

; copy_to_user_es: copy_to_user from another of the kernel's segments: its tables (KTAB_SEG), where the block cache
; and the terminals' lines are.
;   in:  ES:SI = the bytes (ES the kernel's data or KTAB_SEG), DI = the offset in the caller's segment, CX = how many
;   out: nothing
copy_to_user_es:
        push ax
        push bx
        mov bx, di
        mov al, USER_WRITE
        call user_check
        pop bx
        jc .done
        push cx
        push si
        push di
        push ds
        push es
        mov ax, [syscall_user_ds]       ; (read through DS, before DS changes)
        push es
        pop ds
        mov es, ax
        shr cx, 1                       ; DS:SI (the kernel's) to ES:DI (the caller's), by words
        rep movsw
        adc cx, cx                      ; the odd byte, if any
        rep movsb
        pop es
        pop ds
        pop di
        pop si
        pop cx
.done:  pop ax
        ret

; copy_string_from_user: copy a zero-terminated string from the calling program into the kernel, stopping at the
; end of the caller's segment (a string that runs off it is a bad pointer: -EFAULT).
;   in:  SI = its offset in the caller's segment, DI = the kernel buffer, CX = the buffer's size (the zero included)
;   out: CF clear; or CF set and AX = ENAMETOOLONG when no zero came within CX bytes (the buffer then ends in one),
;        or EFAULT when the string is not inside the caller's segment
copy_string_from_user:
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, [syscall_user_ds]
        verr bx
        jnz .fault
        lsl dx, bx                      ; DX = the last offset that may be read
        cmp si, dx
        ja .fault
        push ds
        mov ds, bx
.next:  lodsb
        stosb
        test al, al
        jz .ok
        dec si                          ; was the byte just read the segment's last?
        cmp si, dx
        je .off_end
        inc si
        loop .next
        mov byte [es:di - 1], 0
        pop ds
        mov ax, ENAMETOOLONG
        stc
        jmp .done
.off_end:
        pop ds
.fault: mov word [syscall_faulted], 1
        mov ax, EFAULT
        stc
        jmp .done
.ok:    pop ds
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
