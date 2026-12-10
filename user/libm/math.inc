; user/libm/math.inc: the small mathematics library: is there an FPU, and exp, ln, powers, sine, cosine and their
; inverses on it.
;
; Job: the routines a program needs to compute with real numbers on the floating-point unit (the 8087 or 80287
; coprocessor; kernel/proc/fpu.inc tells how the kernel shares it), included by the program as user/libapp is (not
; a shared library: a program that computes carries these few hundred bytes). user/libm/text.inc turns numbers into
; text and back.
;
; THE FPU IN A PAGE. It has eight registers of 80 bits (a sign, a 15-bit exponent, 64 bits of digits: about 19
; decimal digits, from 1e-4932 to 1e4932) used as a STACK: FLD pushes a number and it becomes ST0, the one before
; becomes ST1; most instructions work on ST0 and ST1 and may pop. The routines here take their arguments on that
; stack and leave their result there, as the FPU's own instructions do; each comment says how deep it goes. Numbers
; in memory are 4 bytes (dword, "float"), 8 (qword, "double") or all 10 (tword).
; A comparison (FCOM, FTST, FXAM) puts its answer in the STATUS WORD's bits C0, C2 and C3, which FSTSW stores in
; memory; they sit where SAHF puts them in CF, PF and ZF, so "FCOM, FSTSW, SAHF, JB" reads as CMP and JB do
; (fp_flags). After FNINIT every error is MASKED: a division by zero gives infinity, an invalid operation (the
; square root of -1, 0/0) gives NaN, "not a number", and the program goes on.
;
; WHICH FPU. Only the 8087's instructions are used (the assembler holds the including program to its "cpu" line:
; under "cpu 8086" or "cpu 286" NASM refuses the 387's FSIN, FCOS, FPREM1 and FUCOM), so the code runs on a 287
; beside a 286. The 8087 and 287 have no sine: FPTAN gives a tangent as a ratio y/x, for an angle from 0 to pi/4
; only; FPREM brings any angle into that range and says which eighth of the circle it was in; F2XM1 (2^x - 1) wants
; 0 to 0.5, FYL2X (y * log2 x) a positive x and FPATAN (the angle of y/x) 0 <= y < x. The routines here do that range reduction. Their results were
; checked on QEMU's FPU, which is more forgiving than a real 287 about those ranges: the code keeps to the 8087's
; ranges, but a real 8087's FPREM is known to give wrong octant bits for huge angles (TECH_DEBT.md).
; A square root is one instruction, FSQRT, and needs no routine.
;
; A program calls fp_has_fpu FIRST and uses nothing else here without one: on a machine with no FPU the first FPU
; instruction ends the program (SIGILL). The including program imports sysinfo (IMPORT_LIBC) when it uses the
; shared C library.

FP_C0               equ 0x01            ; the status word's high byte: C0 (as CF after SAHF),
FP_C1               equ 0x02            ;   C1,
FP_C2               equ 0x04            ;   C2 (PF),
FP_C3               equ 0x40            ;   C3 (ZF)

        section .rodata
fp_ten              dw 10
fp_half             dd 0.5
fp_quarter          dd 0.25

        section .bss
fp_sw               resw 1              ; the status word, stored to be looked at
fp_info             resb sysinfo_t_size

        section .text

; fp_has_fpu: has this machine a floating-point unit? The kernel looked at start (sysinfo's fpu byte).
;   in:  nothing
;   out: CF clear when it has one; CF set when it has none (no FPU instruction may be executed)
fp_has_fpu:
        push ax
        push bx
        mov bx, fp_info
        call sysinfo
        cmp byte [fp_info + sysinfo_t.fpu], 1   ; CF set (below 1) when the byte is 0
        pop bx
        pop ax
        ret

; fp_flags: the result of the last FCOM, FTST or FXAM as CPU flags, so the jumps after CMP work: JB when ST0 was
; below what it was compared with, JE when equal, JA when above, JP when they cannot be compared (a NaN).
;   in:  nothing (a comparison just made)
;   out: CF = C0, PF = C2, ZF = C3
fp_flags:
        push ax
        fstsw [fp_sw]
        fwait
        mov ah, [fp_sw + 1]
        sahf
        pop ax
        ret

; fp_pow2: 2 to the power t. The whole part n of t goes to FSCALE (which adds to the exponent); the rest f, from
; -0.5 to 0.5, to F2XM1 as |f| / 2 (within its range), squared, and turned over when f was negative.
;   in:  ST0 = t
;   out: ST0 = 2^t (infinity or 0 when t is out of range); two more registers used meanwhile
fp_pow2:
        fld st0
        frndint                         ; n, t
        fsub st1, st0                   ; n, f
        fxch                            ; f, n
        ftst
        call fp_flags                   ; CF: f is negative
        fabs
        fmul dword [fp_half]
        f2xm1
        fld1
        faddp st1, st0                  ; 2^(|f|/2)
        fmul st0, st0                   ; 2^|f| (the flags are still FTST's: FPU instructions leave them alone)
        jnc .scale
        fld1
        fdivrp st1, st0                 ; 2^f = 1 / 2^|f|
.scale: fscale                          ; times 2^n
        fstp st1
        ret

; fp_exp: e to the power x: 2^(x * log2 e).
;   in:  ST0 = x
;   out: ST0 = e^x; three more registers used meanwhile
fp_exp:
        fldl2e
        fmulp st1, st0
        jmp fp_pow2

; fp_ln: the natural logarithm: ln 2 * log2 x.
;   in:  ST0 = x (above 0; 0 gives minus infinity, a negative number NaN)
;   out: ST0 = ln x; one more register used meanwhile
fp_ln:
        fldln2
        fxch
        fyl2x
        ret

; fp_pow: x to the power y: 2^(y * log2 x) for a positive x. 0 to a positive power is 0, to the power 0 is 1 (as C's
; pow and every calculator say), to a negative power infinity (1 / 0). A negative x has a power only when y is a
; whole number: |x|^y, negative when y is odd; else the result is NaN.
;   in:  ST1 = x, ST0 = y
;   out: ST0 = x^y (x and y popped); three more registers used meanwhile
fp_pow:
        fxch                            ; x, y
        ftst
        call fp_flags
        je .zero
        jb .negative
        fyl2x                           ; y * log2 x
        jmp fp_pow2
.zero:  fstp st0                         ; y
        ftst
        call fp_flags
        jp .done                        ; y is NaN: so is the power
        fstp st0
        fldz                            ; 0^y = 0 for y above 0,
        jb .inverse
        jne .done
        fld1                            ;   1 for y = 0,
        faddp st1, st0
        ret
.inverse:
        fld1
        fdivrp st1, st0                 ;   1 / 0 = infinity below 0
        ret
.negative:
        fabs
        fld st1
        frndint
        fcomp st2                       ; is y whole?
        call fp_flags
        jne .nan
        fld st1
        fmul dword [fp_half]
        fld st0
        frndint
        fcompp                          ; is y / 2 whole? (y is even)
        call fp_flags
        pushf
        fyl2x
        call fp_pow2
        popf
        je .done
        fchs
.done:  ret
.nan:   fstp st0
        fstp st0
        fldz
        fldz
        fdivp st1, st0                  ; 0 / 0: NaN
        ret

; fp_pow10: 10 to a whole power, by squaring: 10^13 is 10^8 * 10^4 * 10^1, a multiplication for each bit of n. The
; powers up to 10^27 are exact in the FPU's 64 bits.
;   in:  AX = n (signed)
;   out: ST0 = 10^n; one more register used meanwhile
fp_pow10:
        push ax
        push bx
        mov bx, ax                      ; BX keeps the sign
        test ax, ax
        jns .start
        neg ax
.start: fld1                            ; the result so far
        fild word [fp_ten]              ; 10^(2^k), result
.bit:   shr ax, 1
        jnc .square
        fmul st1, st0
.square:
        jz .done                        ; (SHR's ZF: no bit left)
        fmul st0, st0
        jmp .bit
.done:  fstp st0
        test bx, bx
        jns .out
        fld1
        fdivrp st1, st0                 ; 10^-n = 1 / 10^n
.out:   pop bx
        pop ax
        ret

; fp_sincos: the sine and the cosine of an angle in radians. |x| is reduced by FPREM to r, from 0 to pi/4, and the
; octant n it was in (0-7: FPREM leaves the quotient's low three bits in C0, C3, C1). In an odd octant the angle is
; measured back from the octant's end (pi/4 - r). FPTAN then gives tan r as y/x; with h = sqrt(x*x + y*y), sin r is
; y/h and cos r is x/h. The octant says which of the two is the sine, and the signs:
;   octant   0    1    2    3    4    5    6    7
;   sine     s    c    c    s   -s   -c   -c   -s
;   cosine   c    s   -s   -c   -c   -s    s    c
;   in:  ST0 = x
;   out: ST1 = sin x, ST0 = cos x (one register more than on entry); two more used meanwhile
fp_sincos:
        push ax
        push bx
        ftst
        call fp_flags
        sbb bl, bl                      ; BL = FFh when x is negative (the sine changes sign)
        fabs
        fldpi
        fmul dword [fp_quarter]         ; pi/4, |x|
        fxch
.reduce:
        fprem                           ; (a step of at most 64 bits of quotient: C2 says "not finished")
        fstsw [fp_sw]
        fwait
        mov ah, [fp_sw + 1]
        test ah, FP_C2
        jnz .reduce
        xor al, al                      ; AL = the octant
        test ah, FP_C0
        jz .q1
        or al, 4
.q1:    test ah, FP_C3
        jz .q0
        or al, 2
.q0:    test ah, FP_C1
        jz .have
        or al, 1
.have:  ftst
        call fp_flags                   ; ZF: r is 0 (FPTAN is not asked for the ends of its range)
        pushf
        test al, 1
        jz .even
        fsubr st0, st1                  ; pi/4 - r
.even:  fstp st1                        ; r
        popf
        jne .tan
        fstp st0                        ; r was 0: tan 0 = 0/1, tan pi/4 = 1/1
        fldz
        test al, 1
        jz .one
        fstp st0
        fld1
.one:   fld1
        jmp .ratio
.tan:   fptan                           ; ST1 = y, ST0 = x: tan r = y / x
.ratio: fld st0
        fmul st0, st0
        fld st2
        fmul st0, st0
        faddp st1, st0
        fsqrt                           ; h, x, y
        fdiv st1, st0                   ; h, c, y
        fdivp st2, st0                  ; c, s
        mov ah, al
        inc ah
        test ah, 2                      ; octants 1, 2, 5, 6: the two change places
        jz .signs
        fxch
.signs: mov ah, al
        add ah, 2
        test ah, 4                      ; octants 2-5: the cosine is negative
        jz .sine
        fchs
.sine:  and al, 4                       ; octants 4-7: the sine is negative; and once more for a negative x
        jz .x
        not bl
.x:     test bl, bl
        jz .done
        fxch
        fchs
        fxch
.done:  pop bx
        pop ax
        ret

; fp_sin: the sine of an angle in radians.
;   in:  ST0 = x
;   out: ST0 = sin x; three more registers used meanwhile
fp_sin:
        call fp_sincos
        fstp st0
        ret

; fp_cos: the cosine of an angle in radians.
;   in:  ST0 = x
;   out: ST0 = cos x; three more registers used meanwhile
fp_cos:
        call fp_sincos
        fstp st1
        ret

; fp_atan: the arctangent, in radians (-pi/2 to pi/2). FPATAN gives the angle whose tangent is ST1 / ST0, but the
; 8087 and the 287 take only 0 <= ST1 < ST0 (the 387 takes any two numbers): so the sign is put aside (atan(-t) is
; -atan t), a |t| below 1 is handed over as |t| / 1, a |t| above 1 as (1 / |t|) / 1, whose angle is pi/2 less the
; one wanted (the tangent of pi/2 - a is 1 / tan a), and 1 itself, which is neither, is pi/4. An infinite t gives
; 1 / t = 0, and so pi/2.
;   in:  ST0 = t
;   out: ST0 = atan t; two more registers used meanwhile
fp_atan:
        push bx
        ftst
        call fp_flags
        sbb bl, bl                      ; BL = FFh when t is negative (and for a NaN, which stays one)
        mov bh, 0                       ; BH = 1: the angle is taken from pi/2
        fabs
        fld1                            ; 1, |t|
        fcom st1
        call fp_flags
        jp .nan
        je .one
        ja .ratio                       ; |t| below 1: |t| / 1
        fdivrp st1, st0                 ; 1 / |t|
        fld1
        inc bh
.ratio: fpatan                          ; the angle whose tangent is ST1 / 1
        test bh, bh
        jz .sign
        fldpi
        fmul dword [fp_half]
        fsubrp st1, st0                 ; pi/2 - the angle
        jmp .sign
.one:   fstp st0
        fstp st0
        fldpi
        fmul dword [fp_quarter]
.sign:  test bl, bl
        jz .done
        fchs
        jmp .done
.nan:   fstp st0
.done:  pop bx
        ret

; fp_asin: the arcsine, in radians (-pi/2 to pi/2): atan(x / sqrt((1 - x)(1 + x))). The product, rather than
; 1 - x * x, keeps the digits of an x near 1. At x = 1 the quotient is infinity and the angle pi/2; past 1 the
; square root, and so the result, is NaN.
;   in:  ST0 = x
;   out: ST0 = asin x; three more registers used meanwhile
fp_asin:
        fld1
        fsub st0, st1                   ; 1 - x, x
        fld1
        fadd st0, st2                   ; 1 + x, 1 - x, x
        fmulp st1, st0
        fsqrt
        fdivp st1, st0                  ; x / sqrt(1 - x * x)
        jmp fp_atan

; fp_acos: the arccosine, in radians (0 to pi): 2 * atan(sqrt((1 - x) / (1 + x))), the half-angle formula: exact
; at both ends (x = 1 gives 0; x = -1 gives 2 / 0, infinity, and so pi) where pi/2 - asin x would lose digits near
; x = 1. Past -1 and 1 the result is NaN.
;   in:  ST0 = x
;   out: ST0 = acos x; three more registers used meanwhile
fp_acos:
        fld1
        fadd st0, st1                   ; 1 + x, x
        fld1
        fsubrp st2, st0                 ; 1 + x, 1 - x
        fdivp st1, st0                  ; (1 - x) / (1 + x)
        fsqrt
        call fp_atan
        fadd st0, st0
        ret
