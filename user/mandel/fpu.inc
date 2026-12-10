; user/mandel/fpu.inc: /bin/mandel's second way of computing: real numbers on the floating-point unit.
;
; Job: the part of /bin/mandel (user/bin/mandel.asm) that uses the FPU when the machine has one. Fixed-point numbers
; of 13 bits after the point stop the zoom where a pixel is 1/8192 of the plane; the FPU's "double" (8 bytes: 53
; bits of digits) is still exact enough 2^40 times deeper. So with an FPU the view's centre and the distance between
; two pixels are kept as doubles (fcentre_x, fcentre_y, fstep), and each drawing chooses its arithmetic
; (mandel_fpu_view): fixed point while the zoom allows it, because a 286's IMUL is several times faster than a 287's
; FMUL (about 20 clock cycles against 100 to 150), and the FPU below that, or always once "f" was pressed. The
; fixed path then takes its own centre from the doubles, rounded to 1/8192.
;
; A POINT ON THE FPU (mandel_fpu_point) is the same sum as the fixed path's, z = z * z + c from z = 0, with the
; numbers on the FPU's stack: y in ST0, x in ST1, the point's c (ci, cr) under them, and at most three more above
; them while a step is worked out: seven of the eight registers. The test "x * x + y * y below 4" is FCOMP against
; a constant, its answer read in the status word's C0 bit.
;
; PACING. The program answers its events between slices of work; how many steps an FPU slice may take is measured
; as it draws, because a step's time differs too much from one FPU to another (user/mandel/pace.inc).
;
; Only the 8087's instructions are used here, so the code runs on a 287 (the file is assembled under mandel.asm's
; "cpu 286", where NASM refuses the 387's instructions). Nothing here runs without an FPU: has_fpu guards every
; entry.

MANDEL_FPU_LEVELS   equ 40              ; zooms with an FPU: a pixel is then about 5e-15 of the plane, where a
                                        ; double (16 digits) can still tell two pixels' coordinates apart
MANDEL_FIXED_LEVELS equ 16              ; from this zoom on, fixed point cannot be used whatever the window's size

        section .rodata
mandel_four         dd 4.0
mandel_fix_one      dd 8192.0           ; FIX_ONE, as a real number
mandel_fix_unit     dd 0.0001220703125  ; 1 / 8192 (a power of two: exact)
mandel_start_x      dq -0.75            ; MANDEL_CENTRE_X as a real number

        section .bss
has_fpu             resb 1              ; 1: the machine has an FPU (asked once, at the start)
force_fpu           resb 1              ; 1: "f" was pressed: every drawing on the FPU
use_fpu             resb 1              ; 1: this drawing is computed on the FPU
                    resb 1
mandel_word         resw 1              ; a whole number on its way to the FPU
fcentre_x           resq 1              ; the view's centre, with an FPU
fcentre_y           resq 1
fstep               resq 1              ; the plane between two pixels, for this drawing
fci                 resq 1              ; the row's imaginary part

        section .text

; mandel_fpu_detect: ask the kernel whether there is an FPU (has_fpu), and start it.
;   in:  nothing
;   out: nothing
mandel_fpu_detect:
        call fp_has_fpu
        jc .none
        mov byte [has_fpu], 1
        mov word [fpu_budget], MANDEL_FPU_BUDGET
        fninit
.none:  ret

; mandel_fpu_reset: the view's centre at the start, as real numbers.
;   in:  nothing
;   out: nothing
mandel_fpu_reset:
        cmp byte [has_fpu], 0
        je .done
        fld qword [mandel_start_x]
        fstp qword [fcentre_x]
        fldz
        fstp qword [fcentre_y]
        fwait
.done:  ret

; mandel_fpu_view: choose the arithmetic for the drawing that starts (use_fpu): the FPU when "f" asked for it, or
; when a pixel is smaller than fixed point's unit; and work out the distance between two pixels as a real number
; (the fixed path's own step when that path draws, so that moving the view moves it by whole pixels), and the fixed
; path's centre.
;   in:  base_step, level, step (mandel_start has just set them)
;   out: use_fpu, fstep, centre_x, centre_y; nothing without an FPU
mandel_fpu_view:
        cmp byte [has_fpu], 0
        je .done
        push ax
        push cx
        mov byte [use_fpu], 0
        mov ax, [base_step]
        mov cx, [level]
        cmp byte [force_fpu], 0
        jne .fpu
        cmp cx, MANDEL_FIXED_LEVELS
        jae .fpu
        shr ax, cl
        jz .fpu
        fild word [step]
        fmul dword [mandel_fix_unit]
        jmp .store
.fpu:   mov byte [use_fpu], 1
        neg cx
        mov [mandel_word], cx
        fild word [mandel_word]         ; -level
        fild word [base_step]
        fmul dword [mandel_fix_unit]
        fscale                          ; the base step / 2^level, exactly
        fstp st1
.store: fstp qword [fstep]
        fld qword [fcentre_x]
        fmul dword [mandel_fix_one]
        fistp word [centre_x]           ; (rounded to the nearest 1/8192)
        fld qword [fcentre_y]
        fmul dword [mandel_fix_one]
        fistp word [centre_y]
        fwait
        pop cx
        pop ax
.done:  ret

; mandel_fpu_pan: move the view's centre by some pixels, keeping it within 2.0 of 0 (mandel_pan, with an FPU).
;   in:  BX = centre_x or centre_y (which axis), AX = the pixels (signed)
;   out: nothing; AX changed
mandel_fpu_pan:
        push bx
        mov [mandel_word], ax
        cmp bx, centre_x
        mov bx, fcentre_x
        je .axis
        mov bx, fcentre_y
.axis:  fild word [mandel_word]
        fmul qword [fstep]
        fadd qword [bx]                 ; the new centre
        fld1
        fadd st0, st0                   ; 2, centre
        fcom st1
        call fp_flags
        jae .low
        fst st1                         ; above 2: 2
.low:   fchs                            ; -2, centre
        fcom st1
        call fp_flags
        jbe .keep
        fst st1                         ; below -2: -2
.keep:  fstp st0
        fstp qword [bx]
        fwait
        pop bx
        ret

; mandel_fpu_row: the imaginary part of the row about to be drawn.
;   in:  row
;   out: fci; AX changed
mandel_fpu_row:
        mov ax, [row]
        sub ax, [half_h]
        mov [mandel_word], ax
        fild word [mandel_word]
        fmul qword [fstep]
        fadd qword [fcentre_y]
        fstp qword [fci]
        fwait
        ret

; mandel_fpu_point: a point's colour, on the FPU (mandel_point's other half: see the file's comment).
;   in:  DI = the point's x; fci for its row
;   out: AL = its colour (COLOUR_SET in the set, else its band); work counts the steps
mandel_fpu_point:
        push bx
        push cx
        mov ax, di
        sub ax, [half_w]
        mov [mandel_word], ax
        fild word [mandel_word]
        fmul qword [fstep]
        fadd qword [fcentre_x]          ; cr
        fld qword [fci]                 ; ci, cr
        fldz                            ; x
        fldz                            ; y, x, ci, cr
        mov cx, [iters]
.step:  fld st1
        fmul st0, st0                   ; x*x, y, x, ci, cr
        fld st1
        fmul st0, st0                   ; y*y, x*x, y, x, ci, cr
        fld st1
        fadd st0, st1                   ; x*x + y*y, y*y, x*x, y, x, ci, cr: seven registers
        fcomp dword [mandel_four]
        fstsw [fp_sw]                   ; (read below, after the FPU has gone on: a 287 stores it meanwhile)
        fsubp st1, st0                  ; x*x - y*y, y, x, ci, cr
        fadd st0, st4                   ; the new x
        fxch st2                        ; x, y, new x, ci, cr
        fmulp st1, st0                  ; x*y, new x, ci, cr
        fadd st0, st0
        fadd st0, st2                   ; the new y, the new x, ci, cr
        test byte [fp_sw + 1], FP_C0    ; C0: the sum was below 4
        jz .out
        loop .step
        mov ax, [iters]                 ; never escaped: in the set
        call mandel_work
        mov al, COLOUR_SET
        jmp .done
.out:   mov ax, [iters]
        sub ax, cx                      ; the escape count
        call mandel_work
        mov bx, ax
        and bx, MANDEL_BANDS - 1
        mov al, [mandel_bands + bx]
.done:  fstp st0
        fstp st0
        fstp st0
        fstp st0
        pop cx
        pop bx
        ret
