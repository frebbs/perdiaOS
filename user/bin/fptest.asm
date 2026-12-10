; user/bin/fptest.asm: /bin/fptest: the floating-point unit, tested from a program.
;
; Job: check what the kernel promises about the FPU (kernel/proc/fpu.inc, docs/PROCESSES.md) and what the small
; mathematics library computes (user/libm/), as the fpu.* tests of the short check read it. With an FPU it prints
;   - numbers worked out by the library and written by it: pi, square roots, e, logarithms, sines and cosines,
;     powers, and what fp_parse read back; the tests compare the digits;
;   - "two processes": the program forks, and parent and child each fill all eight registers of the FPU with their
;     own numbers and their own control word, then count in ST0 for FPTEST_SECONDS, checking at every step that the
;     count is theirs and, every 256 steps, that the other seven registers and the control word still are. The
;     scheduler switches between the two some twenty times a second: one number of the other's would be seen;
;   - "fork": a child must find its parent's numbers and control word in its own FPU, and the parent keep them;
;   - "execve": a program started by execve ("fptest clean") must find a fresh FPU, not its maker's numbers;
;   - "divide by zero": with that error's mask cleared, 1 / 0 must end the child with SIGFPE (8);
;   - "an error left in the FPU at a switch": a child makes the same error and then executes no FPU instruction at
;     all, while its parent computes: the kernel finds the error when it saves the child's state for the parent,
;     and the child must still end with SIGFPE (a 287 reports the error by itself; a 486 would wait for the
;     child's next FPU instruction, which never comes).
; Without an FPU it says so, and checks that a child executing an FPU instruction is ended with SIGILL (4): there is
; no emulator. It ends with "fptest: ok" (status 0), or "fptest: FAILED" after the last step that passed (status 1).
; "fptest divide" makes the unmasked division by zero itself, and "fptest touch" executes one FPU instruction: the
; shell then says how the program ended ("Floating point exception"; "Illegal instruction" without an FPU).
;
; Only the 8087's instructions are used (cpu 8086: the assembler refuses the rest), so this runs on a 287.

FPTEST_SECONDS      equ 2               ; the two processes count until the clock's second has changed this often
FPTEST_LATE_SECONDS equ 4               ; the child with an error left in its FPU spins this long: past the parent's counting
FPTEST_CHECK_MASK   equ 0xFF            ; ... looking at everything when the count's low byte is 0
FPTEST_REGISTERS    equ 7               ; the registers under the counter
FPTEST_SPINS        equ 0xFFFF          ; FPU instructions a child goes on with after its error, before it gives up
CW_PARENT           equ 0x077F          ; control words: every error masked, 64-bit precision; rounding down,
CW_CHILD            equ 0x0B7F          ;   up,
CW_FORK             equ 0x0F7F          ;   towards zero
CW_ZERO_UNMASKED    equ 0x037B          ; rounding to nearest, and the divide-by-zero mask (bit 2) clear
CW_FRESH_MASK       equ 0x0F3F          ; a fresh FPU's control word: its masks set, 64 bits, to nearest (the
CW_FRESH            equ 0x033F          ;   bits in between differ from an 8087 to a 287)
ENV_STATUS          equ 2               ; in what FNSTENV stores: the status word,
ENV_TAGS            equ 4               ;   and the tag word: two bits a register, 11 = empty
TAGS_EMPTY          equ 0xFFFF
ENV_SIZE            equ 14
EXIT_FAILURE        equ 1
WAIT_SIGNAL_MASK    equ 0x7F
TEXT_DECIMALS       equ 10

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC sysinfo, fork, vfork, execve, _exit, wait4, time, puts, putchar, put_newline, put_udec32, \
                    str_match_word
%include "user/libm/math.inc"
%include "user/libm/text.inc"

; SHOW decimals, style: print ST0 (popped) and a space.
%macro SHOW 2
        mov ax, ((%2) << 8) | %1
        call fptest_show
%endmacro

        section .rodata
arg_clean           db "clean", 0
arg_divide          db "divide", 0
arg_touch           db "touch", 0
path_self           db "/bin/fptest", 0
arg_self            db "fptest", 0
text_present        db "fptest: FPU present", 13, 10, 0
text_none           db "fptest: no FPU", 13, 10, 0
text_const          db "fptest: pi sqrt2 e ln10: ", 0
text_trig           db "fptest: sin1 cos1 sin10 cos10 sin-2: ", 0
text_pow            db "fptest: 2^10 (-2)^3 2^0.5 10^-2 exp(ln 5): ", 0
text_text           db "fptest: text: ", 0
text_two            db "fptest: two processes", 0
text_fork           db "fptest: fork", 0
text_exec           db "fptest: execve", 0
text_zero           db "fptest: divide by zero", 0
text_late           db "fptest: an error left in the FPU at a switch", 0
text_nofpu          db "fptest: an FPU instruction with no FPU", 0
text_signal         db ": signal ", 0
text_step_ok        db ": ok", 13, 10, 0
text_ok             db "fptest: ok", 13, 10, 0
text_failed         db "fptest: FAILED", 13, 10, 0
text_no_fork        db "fptest: fork failed", 13, 10, 0
parse_avogadro      db "6.02e23", 0
parse_small         db "0.0000015", 0
parse_plain         db "123456789.125", 0
parent_values       dq 1.5, -2.25, 3.0e10, 1.0e-10, 123456.789, -0.001, 7.0
child_values        dq -8.0, 0.125, 2.0e-20, 4.0e15, -99.5, 1000000.0, 3.25
fork_values         dq 1.0e100, -2.25
fork_exact          dt 3.14159265358979323846   ; all 80 bits of a register
float_one           dd 1.0
float_ten           dd 10.0
float_tiny          dd -0.0001
cw_parent           dw CW_PARENT
cw_child            dw CW_CHILD
cw_fork             dw CW_FORK
cw_zero_unmasked    dw CW_ZERO_UNMASKED

        section .data
clean_argv          dw arg_self, arg_clean, 0
no_strings          dw 0

        section .bss
fptest_count        resd 1              ; the count, kept by the CPU beside the FPU's
fptest_until        resw 1              ; the clock's second (low word) at which the counting ends
fptest_word         resw 1
fptest_status       resw 2
fptest_env          resb ENV_SIZE
fptest_text         resb FP_TEXT_MAX

        section .text

; main: "fptest clean" is the execve step's second half; else every step in turn.
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        cmp cx, 2
        jb .all
        mov si, [si + 2]
        mov di, arg_clean
        call str_match_word
        jnc fptest_clean
        mov di, arg_divide              ; "fptest divide", "fptest touch": this process itself is ended
        call str_match_word
        jnc .divide
        mov di, arg_touch
        call str_match_word
        jnc .touch
.all:   call fp_has_fpu
        jc .none
        mov si, text_present
        call puts
        call fptest_numbers
        mov si, text_two
        call fptest_two
        jc .failed
        mov si, text_fork
        call fptest_fork
        jc .failed
        mov si, text_exec
        call fptest_exec
        jc .failed
        mov si, text_zero
        mov dx, SIGFPE
        mov bx, fptest_divide
        call fptest_signal
        jc .failed
        mov si, text_late
        call fptest_late
        jc .failed
        jmp .ok
.none:  mov si, text_none
        call puts
        mov si, text_nofpu
        mov dx, SIGILL
        mov bx, fptest_touch
        call fptest_signal
        jc .failed
.ok:    mov si, text_ok
        call puts
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call puts
        mov ax, EXIT_FAILURE
        ret
.divide:
        call fptest_divide
        jmp .failed
.touch: call fptest_touch
        xor ax, ax
        ret

; fptest_show: print the number on the FPU's stack, and a space.
;   in:  ST0 = the number (popped), AL = the decimals, AH = the style (user/libm/text.inc)
;   out: nothing
fptest_show:
        push ax
        push di
        push si
        mov di, fptest_text
        call fp_format
        mov si, fptest_text
        call puts
        mov al, ' '
        call putchar
        pop si
        pop di
        pop ax
        ret

; fptest_numbers: the library's arithmetic, printed: the tests know the digits.
;   in:  nothing
;   out: nothing; AX, SI changed
fptest_numbers:
        fninit
        mov si, text_const
        call puts
        fldpi
        SHOW TEXT_DECIMALS, 0
        fld1
        fadd st0, st0
        fsqrt
        SHOW TEXT_DECIMALS, 0
        fld1
        call fp_exp
        SHOW TEXT_DECIMALS, 0
        fld dword [float_ten]
        call fp_ln
        SHOW TEXT_DECIMALS, 0
        call put_newline
        mov si, text_trig
        call puts
        fld1
        call fp_sin
        SHOW TEXT_DECIMALS, 0
        fld1
        call fp_cos
        SHOW TEXT_DECIMALS, 0
        fld dword [float_ten]
        call fp_sincos
        fxch
        SHOW TEXT_DECIMALS, 0
        SHOW TEXT_DECIMALS, 0
        fld1
        fadd st0, st0
        fchs
        call fp_sin
        SHOW TEXT_DECIMALS, 0
        call put_newline
        mov si, text_pow
        call puts
        fld1
        fadd st0, st0
        fld dword [float_ten]
        call fp_pow                     ; 2^10
        SHOW TEXT_DECIMALS, FP_TRIM
        fld1
        fadd st0, st0
        fchs
        fld1
        fadd st0, st0
        fld1
        faddp st1, st0
        call fp_pow                     ; (-2)^3
        SHOW TEXT_DECIMALS, FP_TRIM
        fld1
        fadd st0, st0
        fld dword [fp_half]
        call fp_pow                     ; 2^0.5
        SHOW TEXT_DECIMALS, 0
        mov ax, -2
        call fp_pow10
        SHOW TEXT_DECIMALS, FP_TRIM
        fld dword [float_ten]
        fmul dword [fp_half]
        call fp_ln
        call fp_exp                     ; exp(ln 5)
        SHOW TEXT_DECIMALS, FP_TRIM
        call put_newline
        mov si, text_text
        call puts
        fld1
        fld1
        fadd st0, st0
        fld1
        faddp st1, st0                  ; 3, 1
        fdivp st1, st0
        fld st0
        SHOW 4, 0                       ; 1/3
        fadd st0, st0
        SHOW 4, 0                       ; 2/3: rounded up
        fld dword [float_tiny]
        SHOW 2, 0                       ; -0.0001 to two places: no "-0.00"
        mov si, parse_plain
        call fp_parse
        SHOW 3, 0
        mov si, parse_avogadro
        call fp_parse
        SHOW TEXT_DECIMALS, FP_TRIM
        mov si, parse_small
        call fp_parse
        SHOW TEXT_DECIMALS, FP_TRIM | FP_SCI
        mov ax, 300
        call fp_pow10
        fmul dword [float_ten]
        SHOW 2, FP_TRIM                 ; 1e301
        fld1
        fldz
        fdivp st1, st0                  ; 1 / 0, masked: infinity
        fld st0
        SHOW 2, 0
        fchs
        fld st0
        SHOW 2, 0
        fldz
        fmulp st1, st0                  ; infinity * 0: not a number
        SHOW 2, 0
        call put_newline
        ret

; fptest_step_ok: a step's name and ": ok".
;   in:  SI = the name
;   out: nothing; SI changed
fptest_step_ok:
        call puts
        mov si, text_step_ok
        call puts
        ret

; fptest_child: fork, saying so when it fails (no memory or no process entry left: not the FPU's fault).
;   in:  nothing
;   out: as fork: AX = 0 in the child, the child's pid in the parent; CF set when it failed
fptest_child:
        call fork
        jnc .done
        push si
        mov si, text_no_fork
        call puts
        pop si
        stc
.done:  ret

; fptest_wait: collect a child.
;   in:  AX = its pid
;   out: CF clear and AX = its wait status; CF set when wait4 failed
fptest_wait:
        push bx
        push cx
        push dx
        push si
        mov bx, ax
        mov cx, fptest_status
        xor dx, dx
        xor si, si
        call wait4
        mov ax, [fptest_status]
        pop si
        pop dx
        pop cx
        pop bx
        ret

; fptest_two: parent and child count on the FPU at once, each with its own numbers in every register.
;   in:  SI = the step's name
;   out: CF set when a number was wrong in either; AX, BX, CX, DX, SI, DI changed
fptest_two:
        push si
        call fptest_child
        jc .wrong_early
        test ax, ax
        jnz .parent
        mov si, child_values
        mov bx, cw_child
        call fptest_count_on
        sbb bx, bx                      ; the child's status: 0, or 1 for a wrong number
        neg bx
        call _exit
.parent:
        mov di, ax                      ; (time, in fptest_count_on, returns in DX too)
        mov si, parent_values
        mov bx, cw_parent
        call fptest_count_on
        pushf
        mov ax, di
        call fptest_wait
        jc .wrong
        test ax, ax
        jnz .wrong
        popf
        pop si
        jc .done
        call fptest_step_ok
        clc
.done:  ret
.wrong: popf
.wrong_early:
        pop si
        stc
        ret

; fptest_count_on: fill the FPU (a control word, FPTEST_REGISTERS numbers, and 0 on top), then add 1 to the top
; until FPTEST_SECONDS have gone by, the CPU counting beside it: the two counts must always agree, and the rest of
; the FPU stay as it was loaded.
;   in:  SI = the numbers (FPTEST_REGISTERS qwords), BX = the control word's address
;   out: CF set when something was not as this process left it; AX, CX changed
fptest_count_on:
        push si
        fninit
        fldcw [bx]
        mov cx, FPTEST_REGISTERS
.load:  fld qword [si]
        add si, 8
        loop .load
        fldz
        pop si
        mov word [fptest_count], 0
        mov word [fptest_count + 2], 0
        push bx
        xor bx, bx
        call time
        pop bx
        add ax, FPTEST_SECONDS
        mov [fptest_until], ax
.step:  fadd dword [float_one]
        add word [fptest_count], 1
        adc word [fptest_count + 2], 0
        ficom dword [fptest_count]
        call fp_flags
        jne .wrong
        test byte [fptest_count], FPTEST_CHECK_MASK
        jnz .step
        fnstcw [fptest_word]
        mov ax, [fptest_word]
        cmp ax, [bx]
        jne .wrong
%assign register 1
%rep FPTEST_REGISTERS
        fxch st %+ register
        fcom qword [si + (FPTEST_REGISTERS - register) * 8]
        fxch st %+ register
        call fp_flags
        jne .wrong
%assign register register + 1
%endrep
        push bx
        xor bx, bx
        call time
        pop bx
        sub ax, [fptest_until]
        js .step
        clc
        ret
.wrong: stc
        ret

; fptest_fork: a child has its parent's FPU: three numbers and a control word, and nothing else.
;   in:  SI = the step's name
;   out: CF set when it has not, or the parent lost its own; AX, BX, CX, DX, SI changed
fptest_fork:
        fninit
        fldcw [cw_fork]
        fld qword [fork_values]
        fld qword [fork_values + 8]
        fld tword [fork_exact]
        call fptest_child
        jc .done
        test ax, ax
        jnz .parent
        call fptest_fork_check
        sbb bx, bx
        neg bx
        call _exit
.parent:
        mov dx, ax
        call fptest_fork_check
        pushf
        mov ax, dx
        call fptest_wait
        jc .wrong
        test ax, ax
        jnz .wrong
        popf
        jc .done
        call fptest_step_ok
        clc
.done:  ret
.wrong: popf
        stc
        ret

; fptest_fork_check: is the FPU as fptest_fork loaded it? (The three numbers are popped.)
;   in:  nothing
;   out: CF set when it is not; AX changed
fptest_fork_check:
        fnstcw [fptest_word]
        cmp word [fptest_word], CW_FORK
        jne .wrong
        fld tword [fork_exact]
        fcompp
        call fp_flags
        jne .wrong
        fcomp qword [fork_values + 8]
        call fp_flags
        jne .wrong
        fcomp qword [fork_values]
        call fp_flags
        jne .wrong
        fnstenv [fptest_env]
        cmp word [fptest_env + ENV_TAGS], TAGS_EMPTY
        jne .wrong
        clc
        ret
.wrong: stc
        ret

; fptest_exec: a program started by execve gets a fresh FPU: the child leaves numbers and a control word in its
; FPU and becomes "fptest clean", which looks (fptest_clean).
;   in:  SI = the step's name
;   out: CF set when the new program found the old one's FPU, or could not be run; AX, BX, CX, DX, SI changed
fptest_exec:
        call vfork
        jc .done
        test ax, ax
        jnz .parent
        fninit
        fldcw [cw_fork]
        fld1
        fldpi
        mov bx, path_self
        mov cx, clean_argv
        mov dx, no_strings
        call execve
        mov bx, EXIT_FAILURE            ; (only if execve failed)
        call _exit
.parent:
        call fptest_wait
        jc .done
        test ax, ax
        jnz .wrong
        call fptest_step_ok
        clc
.done:  ret
.wrong: stc
        ret

; fptest_clean: "fptest clean": this program's first FPU instruction must find the FPU as FNINIT leaves it: the
; control word's masks set and rounding to nearest, the status word 0, every register empty.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE
fptest_clean:
        fnstcw [fptest_word]
        mov ax, [fptest_word]
        and ax, CW_FRESH_MASK
        cmp ax, CW_FRESH
        jne .dirty
        fnstenv [fptest_env]
        cmp word [fptest_env + ENV_STATUS], 0
        jne .dirty
        cmp word [fptest_env + ENV_TAGS], TAGS_EMPTY
        jne .dirty
        xor ax, ax
        ret
.dirty: mov ax, EXIT_FAILURE
        ret

; fptest_signal: a child runs a routine that must end it with a signal; the parent says which signal did.
;   in:  SI = the step's name, BX = the routine (it does not return), DX = the signal expected
;   out: CF set when the child ended any other way; AX, BX, SI changed
fptest_signal:
        call fptest_child
        jc .done
        test ax, ax
        jnz .parent
        call bx
        xor bx, bx                      ; (still alive: an ordinary exit, which the parent takes for a failure)
        call _exit
.parent:
        call fptest_wait
        jc .done
        call fptest_put_signal
        cmp ax, dx
        je .done                        ; (CF clear)
        stc
.done:  ret

; fptest_put_signal: a step's name and how its child ended: ": signal 8".
;   in:  SI = the name, AX = the child's wait status
;   out: nothing; SI changed
fptest_put_signal:
        call puts
        mov si, text_signal
        call puts
        push cx
        push dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        call put_newline
        pop dx
        pop cx
        ret

; fptest_late: a child leaves an unmasked error in the FPU and goes on without the FPU; the parent uses the FPU
; meanwhile (fptest_count_on), so the child's state is saved with the error in it.
;   in:  SI = the step's name
;   out: CF set when the child did not end with SIGFPE; AX, BX, CX, DX, SI, DI changed
fptest_late:
        push si
        call fptest_child
        jc .failed
        test ax, ax
        jnz .parent
        fninit
        fldcw [cw_zero_unmasked]
        fld1
        fldz
        fdivp st1, st0                  ; the error; no FPU instruction after it
        xor bx, bx
        call time
        add ax, FPTEST_LATE_SECONDS
        mov di, ax
.spin:  xor bx, bx
        call time
        sub ax, di
        js .spin
        xor bx, bx                      ; (still alive: an ordinary exit, a failure for the parent)
        call _exit
.parent:
        mov di, ax
        mov si, parent_values
        mov bx, cw_parent
        call fptest_count_on
        jc .failed
        mov ax, di
        call fptest_wait
        jc .failed
        pop si
        call fptest_put_signal
        cmp ax, SIGFPE
        je .done                        ; (CF clear)
        stc
.done:  ret
.failed:
        pop si
        stc
        ret

; fptest_divide: divide by zero with that error's mask cleared, then go on using the FPU for a while: the error is
; reported at the next FPU instruction or a little later (IRQ 13 on a 287).
;   in:  nothing
;   out: nothing (when the kernel let it live); CX changed
fptest_divide:
        fninit
        fldcw [cw_zero_unmasked]
        fld1
        fldz
        fdivp st1, st0
        fwait
        mov cx, FPTEST_SPINS
.spin:  fld1
        fstp st0
        loop .spin
        ret

; fptest_touch: execute one FPU instruction.
;   in:  nothing
;   out: nothing (when there is an FPU)
fptest_touch:
        fninit
        ret

%include "user/libc/libc_shared.inc"
