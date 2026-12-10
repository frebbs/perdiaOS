; user/bin/spin.asm: /bin/spin: do nothing for ever: in a loop without system calls, or asleep.
;
; Job: a process to watch the scheduler with (docs/PROCESSES.md).
;   spin         loops for ever without calling the kernel, so only the timer's interrupt takes the CPU from it:
;                other processes still run beside it ("spin &", then any command), and Ctrl+C still ends it, the
;                SIGINT being acted on when the timer interrupts it at ring 3 (before processes, such a loop could not
;                be stopped but by Ctrl+Alt+Delete). ps shows it R. It counts its turns in a variable no one reads.
;   spin sleep   sleeps in nanosleep, SPIN_NAP seconds at a time, for ever: a process that waits in the kernel
;                without holding the CPU, as ps shows (S) and the shell, still answering, proves.

SPIN_NAP            equ 60              ; seconds a nap

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC nanosleep, str_match_word

        section .rodata
arg_sleep           db "sleep", 0

        section .bss
spin_count          resw 2
spin_nap            resb timespec_t_size

        section .text

; main: count, or sleep, for ever. Does not return.
;   in:  CX = argc, SI = argv
main:
        cmp cx, 2
        jb .loop
        mov si, [si + 2]
        mov di, arg_sleep
        call str_match_word
        jnc spin_sleep
.loop:  add word [spin_count], 1
        adc word [spin_count + 2], 0
        jmp .loop

; spin_sleep: sleep SPIN_NAP seconds at a time, for ever. Does not return.
;   in:  nothing
spin_sleep:
        mov word [spin_nap + timespec_t.tv_sec], SPIN_NAP
.nap:   mov bx, spin_nap
        xor cx, cx
        call nanosleep
        jmp .nap

%include "user/libc/libc_shared.inc"
