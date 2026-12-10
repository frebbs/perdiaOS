; kernel/syscall/sys_brk.inc: brk (45): a program's segment made bigger or smaller.
;
; Job: let a program grow while it runs, as UNIX's brk moves the end of a program's data (its BREAK). A perdiaOS
; program is one segment (docs/EXECUTABLE.md): text, data, bss and stack from offset 0 up to the image's top, which
; execve made exactly the header's sizes (a program of two segments: its data segment, data, bss and stack, whose
; break this is; its code segment, before it in the block, does not change). Decided 2026-12-10 (TECH_DEBT.md TD-080): the break is that top, the
; segment's size; brk(addr) makes the segment addr bytes long, so the bytes from the old top to addr may be used (a
; heap above the stack, which does not move), and an access past addr still faults. The new bytes are zeroed.
;   - The block grows in place when the memory after it is free (kernel/proc/mem.inc, mem_resize); else the whole
;     block (the libraries' instance data and the image) is copied to a new block, the old one is given back, and the
;     process's descriptors are written again: the program sees the same offsets, through the same selectors, since
;     its segment registers are loaded again from the LDT when the call returns.
;   - The break may not go below the top execve gave (proc_t.heap: the stack is there), nor above PROGRAM_TOP_MAX.
;   - As Linux's brk, the call returns the break: the new one on success, the old one when it could not move it (no
;     memory, or an address out of range); brk(0) asks for it. The C library's brk and sbrk (user/libc) turn a
;     break that did not move into -ENOMEM.

        SYSCALL SYS_brk, sys_brk

        section .text

; sys_brk: brk(addr): set the running process's break, its segment's size.
;   in:  BX = the new break (0: ask)
;   out: CF clear and AX = the break, the new one or, when it could not move, the old one
sys_brk:
        mov si, [proc_current]
        mov ax, [si + proc_t.size]      ; AX = the break now
        test bx, bx
        jz .done
        cmp bx, [si + proc_t.heap]
        jb .done
        cmp bx, PROGRAM_TOP_MAX
        ja .done
        push ax
        xchg bx, si                     ; BX = the process, SI = the new break
        mov ax, [bx + proc_t.inst]
        add ax, [bx + proc_t.text]      ; (the code of a program of two segments, before its image)
        mov dx, si
        call mem_units                  ; CX = the units wanted
        mov ax, [bx + proc_t.mem]
        call mem_resize
        jnc .sized
        cmp si, [bx + proc_t.size]
        jb .failed                      ; (a smaller block that could not be cut: no record left in the map)
        push cx                         ; elsewhere: a new block, the old one copied into it
        mov dx, [bx + proc_t.pid]
        call mem_alloc                  ; AX = the new block
        pop cx
        jc .failed
        mov dx, ax
        push ax
        mov ax, [bx + proc_t.inst]
        add ax, [bx + proc_t.text]
        push dx
        mov dx, [bx + proc_t.size]
        call mem_units                  ; CX = the units the old block has
        pop dx
        mov ax, [bx + proc_t.mem]
        call mem_copy
        call mem_free
        pop ax
        mov [bx + proc_t.mem], ax
.sized: pop di                          ; DI = the old break
        mov [bx + proc_t.size], si
        call proc_set_memory            ; the image's descriptors, and the instance data's
        mov al, [bx + proc_t.libs]
        call lib_commit
        cmp si, di
        jbe .set
        mov ax, [bx + proc_t.mem]       ; the new bytes, zeroed
        call mem_unit_base
        add ax, [bx + proc_t.inst]
        adc dl, 0
        add ax, [bx + proc_t.text]
        adc dl, 0
        add ax, di
        adc dl, 0
        push si
        sub si, di
        mov cx, si                      ; CX = how many
        mov si, SEL_SLOT
        call mem_point
        push es
        mov ax, SEL_SLOT
        mov es, ax
        xor di, di
        xor al, al
        rep stosb
        pop es
        pop si
.set:   mov ax, si
.done:  clc
        ret
.failed:
        pop ax                          ; the old break
        clc
        ret
