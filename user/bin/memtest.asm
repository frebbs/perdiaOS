; user/bin/memtest.asm: /bin/memtest: a program that grows with brk, and fills memory with copies of itself.
;
; Job: test the kernel's memory (kernel/proc/mem.inc, kernel/syscall/sys_brk.inc; docs/PROCESSES.md, "Memory") from
; a program, as the mem.* tests of the short check read it. A program's segment is exactly its image (its header's
; text, data, bss and stack); brk makes it longer or shorter.
;   memtest         the break starts at the image's size: brk below it, or above 65 520 bytes, is refused; brk adds
;                   4 KB, which read zero and are written; a child is made (its memory comes just after this
;                   program's, so growing again must MOVE the program to a block of its own) and brk adds 16 KB
;                   more: the first 4 KB and a variable of .data keep their values, and the new bytes read zero; brk
;                   back to the image's size. It prints "memtest: brk ok", or "memtest: FAILED at step n".
;   memtest fill    grows to MEMTEST_FILL_SIZE bytes, then forks until fork fails, each child sleeping until a
;                   signal ends it: on 1 MB the memory runs out before the process table, and fork gives -ENOMEM.
;                   It says the error, ends the children with SIGTERM, collects them and prints "memtest: ok".
; The program carries its own copy of the C library (crt0.inc, libc.inc), as /bin/sh does: it uses brk, which the
; shared library does not export.

MEMTEST_STEP_BYTES  equ 4096            ; the first growth
MEMTEST_MORE_BYTES  equ 16384           ; the second, after the child is made
MEMTEST_FILL_SIZE   equ 60000           ; memtest fill: each copy's size
MEMTEST_TOO_BIG     equ 0xFFF2          ; past the largest segment a program may have (FFF0h)
MEMTEST_PATTERN     equ 0xA5
MEMTEST_DATA_MARK   equ 0x1234
MEMTEST_PIDS_MAX    equ 32
EXIT_FAILURE        equ 1
DECIMAL             equ 10

%include "user/libc/crt0.inc"

        section .rodata
arg_fill            db "fill", 0
text_ok_brk         db "memtest: brk ok", 13, 10, 0
text_failed         db "memtest: FAILED at step ", 0
text_fill           db "memtest: grew to 60000 bytes; ", 0
text_fill_then      db " copies, then fork = -", 0
text_fill_ended     db "memtest: all children ended by SIGTERM", 13, 10, 0
text_ok             db "memtest: ok", 13, 10, 0
text_open_bracket   db " (", 0
text_close_bracket  db ")", 13, 10, 0

        section .data
memtest_mark        dw MEMTEST_DATA_MARK

        section .bss
memtest_top         resw 1              ; the break execve gave
memtest_child       resw 1
memtest_pids        resw MEMTEST_PIDS_MAX
memtest_count       resw 1
memtest_status      resw 2
memtest_sleep       resb timespec_t_size

        section .text

; main: the test the first argument names (none: the brk test).
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        xor bx, bx
        call brk                        ; AX = the break now: the image's size
        mov [memtest_top], ax
        cmp cx, 2
        jb memtest_brk
        mov si, [si + 2]
        mov di, arg_fill
        call str_match_word
        jnc memtest_fill
        jmp memtest_brk

; memtest_brk: the brk checks (see the file's comment).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
memtest_brk:
        mov dl, 1                       ; DL = the step
        mov bx, [memtest_top]           ; below the image: refused
        sub bx, 2
        call brk
        jnc .failed
        inc dl
        mov bx, MEMTEST_TOO_BIG         ; past the largest segment: refused
        call brk
        jnc .failed
        inc dl
        mov bx, [memtest_top]           ; 4 KB more
        add bx, MEMTEST_STEP_BYTES
        call brk
        jc .failed
        inc dl
        mov di, [memtest_top]
        mov cx, MEMTEST_STEP_BYTES
        call memtest_zero               ; they read zero
        jc .failed
        mov di, [memtest_top]           ; and are written
        mov cx, MEMTEST_STEP_BYTES
        mov al, MEMTEST_PATTERN
        rep stosb
        inc dl
        call fork                       ; a child, whose memory follows this program's
        jc .failed
        test ax, ax
        jz memtest_sleeper
        mov [memtest_child], ax
        mov bx, [memtest_top]           ; 16 KB more: the block moves
        add bx, MEMTEST_STEP_BYTES + MEMTEST_MORE_BYTES
        call brk
        jc .failed
        inc dl
        mov di, [memtest_top]           ; the first 4 KB kept
        mov cx, MEMTEST_STEP_BYTES
        mov al, MEMTEST_PATTERN
        repe scasb
        jne .failed
        inc dl
        cmp word [memtest_mark], MEMTEST_DATA_MARK      ; and .data
        jne .failed
        inc dl
        mov di, [memtest_top]           ; the new bytes read zero
        add di, MEMTEST_STEP_BYTES
        mov cx, MEMTEST_MORE_BYTES
        call memtest_zero
        jc .failed
        inc dl
        mov bx, [memtest_top]           ; back to the image's size
        call brk
        jc .failed
        mov bx, [memtest_child]
        call memtest_end_child
        mov si, text_ok_brk
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov al, dl
        xor ah, ah
        call memtest_put_number
        call put_newline
        mov bx, [memtest_child]
        test bx, bx
        jz .exit
        call memtest_end_child
.exit:  mov ax, EXIT_FAILURE
        ret

; memtest_zero: are these bytes all zero?
;   in:  DI = the first, CX = how many
;   out: CF clear when they are; CF set when one is not
memtest_zero:
        push ax
        xor al, al
        repe scasb
        pop ax
        je .yes
        stc
        ret
.yes:   clc
        ret

; memtest_end_child: end a child with SIGTERM and collect it.
;   in:  BX = its pid
;   out: nothing
memtest_end_child:
        push cx
        push dx
        push si
        mov cx, SIGTERM
        call kill
        mov cx, memtest_status
        xor dx, dx
        xor si, si
        call wait4
        pop si
        pop dx
        pop cx
        ret

; memtest_fill: grow, then fork until fork fails (see the file's comment).
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
memtest_fill:
        mov bx, MEMTEST_FILL_SIZE
        call brk
        jc .failed
        mov word [memtest_count], 0
.fork:  cmp word [memtest_count], MEMTEST_PIDS_MAX
        jae .failed
        call fork
        jc .refused
        test ax, ax
        jz memtest_sleeper
        mov bx, [memtest_count]
        shl bx, 1
        mov [memtest_pids + bx], ax
        inc word [memtest_count]
        jmp .fork
.refused:
        push ax
        mov si, text_fill
        call puts
        mov ax, [memtest_count]
        call memtest_put_number
        mov si, text_fill_then
        call puts
        pop ax
        push ax
        neg ax
        call memtest_put_number
        mov si, text_open_bracket
        call puts
        pop ax
        call put_strerror
        mov si, text_close_bracket
        call puts
        mov cx, [memtest_count]
        xor si, si
.end:   jcxz .ended
        mov bx, [memtest_pids + si]
        call memtest_end_child
        add si, 2
        dec cx
        jmp .end
.ended: mov si, text_fill_ended
        call puts
        mov si, text_ok
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov ax, DECIMAL                 ; (step 10: fill)
        call memtest_put_number
        call put_newline
        mov ax, EXIT_FAILURE
        ret

; memtest_sleeper: a child: sleep a second at a time until a signal ends it. Does not return.
;   in:  nothing
memtest_sleeper:
        mov word [memtest_sleep + timespec_t.tv_sec], 1
.sleep: mov bx, memtest_sleep
        xor cx, cx
        call nanosleep
        jmp .sleep

; memtest_put_number: a number in decimal.
;   in:  AX = the number
;   out: nothing
memtest_put_number:
        push cx
        push dx
        xor cx, cx
        xor dx, dx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc.inc"
