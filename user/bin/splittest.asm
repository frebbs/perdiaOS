; user/bin/splittest.asm: /bin/splittest (the tests' image only): a program of two segments, checked from inside.
;
; Job: test the second kind of program (docs/EXECUTABLE.md, "Two segments"; kernel/syscall/sys_exec.inc), as the
; exec.split test of the short check reads it. The program is assembled with PROGRAM_SPLIT, its code and its data in
; segments of their own, and is bigger than one segment: SPLIT_FILLER bytes of code it never runs and a bss of
; SPLIT_BIG bytes. It checks, a numbered step each, and prints "splittest: ok", or "splittest: FAILED at step n":
;   1. the code segment's limit (LSL) is its text, as the header (read through CS) says;
;   2. the data segment's limit is the size brk(0) gives, and the two segments together pass 64 KB;
;   3. CS and DS are not the same selector, offset 0 of the data reads 0, and a variable with a first value has it;
;   4. fork copies the data segment: a child finds the words written at both ends of the bss, and exits with
;      SPLIT_CHILD_STATUS, which wait4 gives back;
;   5. brk grows the data segment (and its limit) by SPLIT_BRK_MORE bytes, which can be written and read;
;   6. a signal handler is refused (signal and sigaction give -EINVAL), SIG_IGN is not.
; The library calls (puts, fork, ...) go through the import table in the code segment, so every line it prints is a
; check of that too.

SPLIT_FILLER        equ 8192            ; code bytes never run, so that the program passes 64 KB
SPLIT_BIG           equ 58000           ; bss bytes
SPLIT_PATTERN       equ 0x5A3C
SPLIT_FIRST_VALUE   equ 0x1234
SPLIT_CHILD_STATUS  equ 7
SPLIT_BRK_MORE      equ 256
EXIT_FAILURE        equ 1
WAIT_EXIT_SHIFT     equ 8

%define PROGRAM_SPLIT
%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_udec32, fork, _exit, wait4, signal, sigaction
        cpu 286

        section .rodata
text_code           db "splittest: code ", 0
text_data           db " bytes, data ", 0
text_bytes          db " bytes", 13, 10, 0
text_ok             db "splittest: ok", 13, 10, 0
text_failed         db "splittest: FAILED at step ", 0
text_newline        db 13, 10, 0

        section .data
split_word          dw SPLIT_FIRST_VALUE
split_act           dd split_handler, 0, 0      ; a sigaction_t with a handler

        section .bss
split_code_size     resw 1
split_data_size     resw 1
split_status        resw 2
split_big           resb SPLIT_BIG
split_big_end:

        section .text

; main: the steps (the file's header).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
main:
        mov cx, 1                       ; CX = the step
        mov ax, cs
        lsl ax, ax
        jnz .failed
        inc ax
        mov [split_code_size], ax
        cmp ax, [cs:pex_header_t.text_size]
        jne .failed
        inc cx                          ; 2: the data segment
        mov ax, ds
        lsl dx, ax
        jnz .failed
        inc dx
        mov [split_data_size], dx
        mov ax, SYS_brk
        xor bx, bx
        int SYSCALL_VECTOR
        cmp ax, dx
        jne .failed
        add ax, [split_code_size]
        jnc .failed                     ; together they must pass 64 KB
        call split_sizes
        inc cx                          ; 3: two selectors, offset 0, a first value
        mov ax, cs
        mov bx, ds
        cmp ax, bx
        je .failed
        cmp word [0], 0
        jne .failed
        cmp word [split_word], SPLIT_FIRST_VALUE
        jne .failed
        inc cx                          ; 4: fork
        call split_fork
        jc .failed
        inc cx                          ; 5: brk
        call split_brk
        jc .failed
        inc cx                          ; 6: no handlers
        call split_signals
        jc .failed
        mov si, text_ok
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov ax, cx
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, text_newline
        call puts
        mov ax, EXIT_FAILURE
        ret

; split_sizes: say how big the two segments are.
;   in:  nothing
;   out: nothing
split_sizes:
        pusha
        mov si, text_code
        call puts
        mov ax, [split_code_size]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, text_data
        call puts
        mov ax, [split_data_size]
        call put_udec32
        mov si, text_bytes
        call puts
        popa
        ret

; split_fork: step 4: a child of this program sees its data, both ends of the bss.
;   in:  nothing
;   out: CF clear when the child exited with SPLIT_CHILD_STATUS
split_fork:
        pusha
        mov word [split_big], SPLIT_PATTERN
        mov word [split_big_end - 2], ~SPLIT_PATTERN & 0xFFFF
        call fork
        jc .done
        test ax, ax
        jnz .parent
        mov bx, SPLIT_CHILD_STATUS      ; the child
        cmp word [split_big], SPLIT_PATTERN
        jne .wrong
        cmp word [split_big_end - 2], ~SPLIT_PATTERN & 0xFFFF
        jne .wrong
        cmp word [split_word], SPLIT_FIRST_VALUE
        je .exit
.wrong: mov bx, EXIT_FAILURE
.exit:  call _exit
.parent:
        mov bx, ax
        mov cx, split_status
        xor dx, dx
        xor si, si
        call wait4
        jc .done
        cmp word [split_status], SPLIT_CHILD_STATUS << WAIT_EXIT_SHIFT
        je .done                        ; (CF clear)
        stc
.done:  popa
        ret

; split_brk: step 5: the data segment grows by SPLIT_BRK_MORE bytes, its limit with it.
;   in:  nothing
;   out: CF clear when it did
split_brk:
        pusha
        mov bx, [split_data_size]
        add bx, SPLIT_BRK_MORE
        mov ax, SYS_brk
        int SYSCALL_VECTOR
        cmp ax, bx
        jne .failed
        mov ax, ds                      ; (DS was loaded again on the way back: its new limit)
        lsl dx, ax
        jnz .failed
        inc dx
        cmp dx, bx
        jne .failed
        mov di, bx
        mov word [di - 2], SPLIT_PATTERN
        cmp word [di - 2], SPLIT_PATTERN
        jne .failed
        clc
        jmp .done
.failed:
        stc
.done:  popa
        ret

; split_signals: step 6: a handler is refused, SIG_IGN is not.
;   in:  nothing
;   out: CF clear when so
split_signals:
        pusha
        mov bx, SIGINT
        mov cx, split_handler
        call signal
        jnc .failed
        cmp ax, -EINVAL
        jne .failed
        mov bx, SIGINT
        mov cx, split_act
        xor dx, dx
        call sigaction
        jnc .failed
        cmp ax, -EINVAL
        jne .failed
        mov bx, SIGINT
        mov cx, SIG_IGN
        call signal
        jc .failed
        clc
        jmp .done
.failed:
        stc
.done:  popa
        ret

; split_handler: a handler, never called (the kernel refuses it).
;   in:  AX = the signal
;   out: nothing
split_handler:
        ret

        times SPLIT_FILLER db 0x90      ; (code never run: the program passes 64 KB with it)

%include "user/libc/libc_shared.inc"
