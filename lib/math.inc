; lib/math.inc: arithmetic the 16-bit CPU has no single instruction for.
;
; Job: 32-bit division and multiplication with 16-bit instructions. A 32-bit number lives in DX:AX (DX the high
; word). Shared by the kernel and by programs: nothing here touches hardware or kernel state.

        section .text

; math_div32: divide a 32-bit number by a 16-bit one, as long division done a word at a time: the high word first,
; its remainder carried into the division of the low word (DIV divides DX:AX by its operand, so it never overflows
; when DX is a remainder smaller than the divisor).
;   in:  DX:AX = the dividend, BX = the divisor (not 0)
;   out: DX:AX = the quotient, CX = the remainder
math_div32:
        mov cx, ax                      ; keep the low word
        mov ax, dx
        xor dx, dx
        div bx                          ; AX = high quotient, DX = remainder
        xchg ax, cx                     ; AX = the low word, CX = the high quotient
        div bx                          ; AX = low quotient, DX = remainder
        xchg dx, cx                     ; DX = the high quotient, CX = the remainder
        ret

; math_mul32: multiply a 32-bit number by a 16-bit one (the result must fit in 32 bits).
;   in:  DX:AX = the number, BX = the multiplier
;   out: DX:AX = the product
math_mul32:
        push cx
        push si
        mov si, ax                      ; keep the low word
        mov ax, dx
        mul bx                          ; the high word times BX: only its low half counts
        mov cx, ax
        mov ax, si
        mul bx                          ; the low word times BX: DX:AX
        add dx, cx
        pop si
        pop cx
        ret
