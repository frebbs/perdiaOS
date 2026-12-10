; user/crt/i4.asm: 32-bit multiplication and division, the helpers Open Watcom's C compiler calls.
;
; Job: a 286 multiplies and divides 16-bit numbers; a C "long" is 32 bits, and wcc turns "a * b", "a / b" and
; "a % b" on longs into calls of four routines that its own C library provides. That library is not linked into
; perdiaOS programs (it is DOS's), so they are here, with the registers wcc expects (docs/C.md, "The helpers"):
; a number of 32 bits is a pair of registers, its high word first (DX:AX, CX:BX). The routines keep every register
; they do not return a value in. The 32-bit block numbers of the perdia file system (docs/PFS.md) are divided and
; multiplied through these.
;
; Division by zero ends the program with SIGFPE, as the 286's own DIV does: a zero divisor reaches DIV, and the
; processor raises its divide error.

        cpu 286
        bits 16

        section _TEXT class=CODE public align=1 use16
        group DGROUP _TEXT

        global __U4D, __I4D, __U4M, __I4M

        section _TEXT

; __U4M: multiply two unsigned 32-bit numbers, keeping the low 32 bits of the product. Of the four 16 x 16 products
; the high word x high word one lies wholly above 32 bits, and of the two cross ones only the low words count.
;   in:  DX:AX = one number, CX:BX = the other
;   out: DX:AX = the product's low 32 bits
__U4M:
; __I4M: multiply two signed 32-bit numbers: the low 32 bits of a product do not depend on the signs (two's
; complement), so this is __U4M.
;   in:  DX:AX = one number, CX:BX = the other
;   out: DX:AX = the product's low 32 bits
__I4M:
        push si
        push di
        mov si, dx                      ; SI = the first number's high word
        mov di, ax                      ; DI = its low word
        mul cx                          ; DX:AX = low x the second's high: its low word lands in the high word
        xchg ax, si                     ; SI = that word, AX = the first number's high word
        mul bx                          ; DX:AX = high x the second's low: the same
        add si, ax                      ; SI = the cross products' share of the high word
        mov ax, di
        mul bx                          ; DX:AX = low x low
        add dx, si
        pop di
        pop si
        ret

; __U4D: divide two unsigned 32-bit numbers.
;   in:  DX:AX = the dividend, CX:BX = the divisor
;   out: DX:AX = the quotient, CX:BX = the remainder
__U4D:
        test cx, cx
        jnz .wide
        ; A divisor of 16 bits: two DIVs, high word first (long division in base 65536). The first remainder is
        ; below BX, so the second quotient fits 16 bits. A zero BX raises the divide error at the first DIV.
        push si
        mov si, ax                      ; SI = the dividend's low word
        mov ax, dx
        xor dx, dx
        div bx                          ; AX = the quotient's high word, DX = what is left
        xchg ax, si                     ; SI = the quotient's high word, AX = the dividend's low word
        div bx                          ; AX = the quotient's low word, DX = the remainder
        mov bx, dx                      ; CX:BX = the remainder (CX is 0)
        mov dx, si
        pop si
        ret
.wide:  ; A divisor of 17 bits or more: shift and subtract, a bit at a time. The dividend's bits leave the top of
        ; DX:AX into the remainder DI:BP while the quotient's bits come in at the bottom.
        push si
        push di
        push bp
        xor di, di
        xor bp, bp
        mov si, 32                      ; SI = the bits still to do
.bit:   shl ax, 1
        rcl dx, 1
        rcl bp, 1
        rcl di, 1                       ; DI:BP = the remainder x 2 + the dividend's next bit; CF = a 33rd bit
        jc .subtract                    ; 33 bits are more than any divisor
        cmp di, cx
        jb .next
        ja .subtract
        cmp bp, bx
        jb .next
.subtract:
        sub bp, bx                      ; (with a 33rd bit the difference still fits 32 bits)
        sbb di, cx
        inc ax                          ; the quotient's bit is 1 (SHL left it 0)
.next:  dec si
        jnz .bit
        mov bx, bp
        mov cx, di
        pop bp
        pop di
        pop si
        ret

; __I4D: divide two signed 32-bit numbers, as C does: the quotient rounded towards zero, the remainder with the
; dividend's sign. The magnitudes are divided by __U4D and the signs put back.
;   in:  DX:AX = the dividend, CX:BX = the divisor
;   out: DX:AX = the quotient, CX:BX = the remainder
__I4D:
        push si
        push di
        mov si, dx                      ; SI's top bit: the dividend's sign, which the remainder takes
        mov di, dx
        xor di, cx                      ; DI's top bit: whether the signs differ, which makes the quotient negative
        test dx, dx
        jns .divisor
        neg dx                          ; DX:AX = -DX:AX (NEG AX borrows from the high word unless AX is 0)
        neg ax
        sbb dx, 0
.divisor:
        test cx, cx
        jns .divide
        neg cx
        neg bx
        sbb cx, 0
.divide:
        call __U4D
        test di, di
        jns .remainder
        neg dx
        neg ax
        sbb dx, 0
.remainder:
        test si, si
        jns .done
        neg cx
        neg bx
        sbb cx, 0
.done:  pop di
        pop si
        ret
