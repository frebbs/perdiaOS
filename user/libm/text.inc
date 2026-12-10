; user/libm/text.inc: real numbers as decimal text, and back.
;
; Job: fp_format writes the number on the FPU's stack as text ("3.14159", "-0.5", "1.5e300", "inf", "nan"), with a
; chosen number of digits after the point; fp_parse reads one ("12", "0.25", ".5", "6.02e23"). Included after
; user/libm/math.inc, whose header explains the FPU and its stack.
;
; HOW. The FPU can store a whole number as 18 decimal digits, two a byte (FBSTP: "binary coded decimal", 9 bytes of
; digits and one of sign): the FPU does the long division by ten that the CPU would need a loop of 64-bit
; arithmetic for. So a number is multiplied by 10^decimals, stored that way (FBSTP rounds to the nearest whole
; number), and the point is put back among the digits. A number too large for that (17 digits less the decimals
; before the point), or, when asked, too small to show, is written in SCIENTIFIC form: its power of ten e is taken
; from its logarithm (FYL2X), the number divided by 10^e so that one digit is left before the point, and "e" and the
; power follow the digits.
; Reading goes the other way: the digits are gathered as a whole number (times ten, plus the digit, for each), the
; digits after the point and the exponent are counted as one power of ten, and one multiplication by it ends it.

FP_TEXT_MAX         equ 48              ; a buffer fp_format never overruns
FP_DECIMALS_MAX     equ 16
FP_DIGITS           equ 18              ; the digits FBSTP stores
FP_TRIM             equ 0x01            ; fp_format's style: leave out the zeros at the end ("2.5", not "2.500")
FP_SCI              equ 0x02            ;   a number below 0.00001 in scientific form too
FP_SIG              equ 0x04            ;   AL counts SIGNIFICANT digits (1 to 17), not decimals: the point goes where
                                        ;   the number puts it ("1234.5", "0.00012345"), the zeros at the end are left
                                        ;   out, and a number of more digits, or below 0.00001, is in scientific form
FP_NO_EXP           equ 0x8000          ; fp_exp10: fixed form
FP_SMALL_EXP        equ -5              ; with FP_SCI: below 10 to this, scientific form
FP_EXP_DIGITS       equ 4               ; the exponent's digits read at most (the FPU's range ends at 4932)

        section .rodata
fp_text_nan         db "nan", 0
fp_text_inf         db "inf", 0

        section .bss
fp_bcd              resb 10             ; FBSTP's result: 9 bytes of digits, the last two first; then the sign
fp_digits           resb FP_DIGITS      ; the same, as characters, the first digit first
fp_exp10            resw 1              ; the power of ten of the scientific form, or FP_NO_EXP
fp_scratch          resw 1
fp_decimals         resb 1
fp_style            resb 1
fp_negative         resb 1

        section .text

; fp_format: a number as text: the digits before the point, the point and DECIMALS digits (rounded), or the
; scientific form when it is too large for that (see the file's comment); "inf", "-inf" or "nan" when it is no
; number.
;   in:  ST0 = the number (popped), DI = the buffer (FP_TEXT_MAX bytes), AL = the decimals (0 to FP_DECIMALS_MAX),
;        AH = the style (0, or FP_TRIM and FP_SCI added; or FP_SIG, and AL = the significant digits)
;   out: DI = the zero that ends the text; two more registers used meanwhile
fp_format:
        push ax
        push bx
        push cx
        push dx
        push si
        test ah, FP_SIG
        jz .cap
        or ah, FP_TRIM
        test al, al
        jz .cap
        dec al                          ; one digit before the point, the others after it
.cap:   cmp al, FP_DECIMALS_MAX
        jbe .setup
        mov al, FP_DECIMALS_MAX
.setup: mov [fp_decimals], al
        mov [fp_style], ah
        mov word [fp_exp10], FP_NO_EXP
        fxam                            ; what kind of number: C1 its sign, C0 set for NaN and infinity
        fstsw [fp_sw]
        fwait
        mov bl, [fp_sw + 1]
        mov al, bl
        and al, FP_C1
        mov [fp_negative], al
        test bl, FP_C0
        jz .number
        fstp st0
        mov si, fp_text_nan
        test bl, FP_C2
        jz .word
        mov si, fp_text_inf
        test al, al
        jz .word
        mov al, '-'
        stosb
.word:  lodsb
        stosb
        test al, al
        jnz .word
        dec di
        jmp .out
.number:
        fabs
        test byte [fp_style], FP_SIG
        jz .limit
        ftst
        call fp_flags
        jne .sci                        ; the digits and the power of ten first; .whole places the point
        mov byte [fp_decimals], 0       ; 0 is "0"
        jmp .fixed
.limit: mov ax, FP_DIGITS - 1           ; 10^(17 - decimals) or more: too many digits for FBSTP
        sub al, [fp_decimals]
        call fp_pow10
        fcomp st1
        call fp_flags
        jbe .sci
        test byte [fp_style], FP_SCI
        jz .fixed
        ftst
        call fp_flags
        je .fixed                       ; 0 is 0
        mov ax, FP_SMALL_EXP
        call fp_pow10
        fcomp st1
        call fp_flags
        ja .sci
.fixed: call .scale
        jmp .digits
.sci:   fld st0                         ; the power of ten: log10 x, rounded to a whole number
        fldlg2
        fxch
        fyl2x
        fistp word [fp_exp10]
        fwait
        mov ax, [fp_exp10]
        neg ax
        call fp_pow10
        fmulp st1, st0                  ; x / 10^e: between 0.3 and 3.2
        fld1
        fcomp st1
        call fp_flags
        jbe .lead
        fimul word [fp_ten]             ; below 1: one power less
        dec word [fp_exp10]
.lead:  call .scale
        frndint                         ; rounding may have made it 10.000: then it is 1.000, one power more
        inc ax
        call fp_pow10
        fcomp st1
        call fp_flags
        ja .digits
        fidiv word [fp_ten]
        inc word [fp_exp10]
.digits:
        fbstp [fp_bcd]
        fwait
        mov si, fp_bcd + 8              ; the digits as characters, and DL: is any of them not 0?
        mov bx, fp_digits
        mov cx, FP_DIGITS / 2
        xor dl, dl
.unpack:
        mov al, [si]
        dec si
        mov ah, al
        shr ah, 1
        shr ah, 1
        shr ah, 1
        shr ah, 1
        and al, 0x0F
        or dl, al
        or dl, ah
        add ax, '00'
        mov [bx], ah
        mov [bx + 1], al
        add bx, 2
        loop .unpack
        cmp byte [fp_negative], 0
        je .whole
        test dl, dl                     ; (no "-0.00" for a small negative number)
        jz .whole
        mov al, '-'
        stosb
.whole: test byte [fp_style], FP_SIG
        jz .plain
        mov ax, [fp_exp10]
        cmp ax, FP_NO_EXP
        je .plain
        mov cl, [fp_decimals]
        xor ch, ch
        inc cx                          ; CX = the significant digits, the last ones of fp_digits
        mov si, fp_digits + FP_DIGITS
        sub si, cx
        cmp ax, FP_SMALL_EXP
        jl .plain                       ; too small,
        cmp ax, cx
        jge .plain                      ; or more digits than asked for: scientific form
        mov word [fp_exp10], FP_NO_EXP
        test ax, ax
        js .small
        sub cx, ax
        dec cx                          ; the digits after the point
        push cx
        mov cx, ax
        inc cx                          ; a power of e: e + 1 digits before the point
        rep movsb
        pop cx
        mov al, '.'
        stosb
        rep movsb
        jmp .trim
.small: neg ax
        dec ax                          ; a power of -e: e - 1 zeros between the point and the digits
        push cx
        mov cx, ax
        mov ax, '0.'
        stosw
        mov al, '0'
        rep stosb
        pop cx
        rep movsb
        jmp .trim
.plain: mov si, fp_digits
        mov cx, FP_DIGITS
        sub cl, [fp_decimals]           ; the digits before the point: without the zeros in front, but for one
.zeros: cmp cx, 1
        jbe .copy
        cmp byte [si], '0'
        jne .copy
        inc si
        dec cx
        jmp .zeros
.copy:  rep movsb
        mov cl, [fp_decimals]
        jcxz .exp
        mov al, '.'
        stosb
        rep movsb
        test byte [fp_style], FP_TRIM
        jz .exp
.trim:  cmp byte [di - 1], '0'
        jne .point
        dec di
        jmp .trim
.point: cmp byte [di - 1], '.'
        jne .exp
        dec di
.exp:   mov ax, [fp_exp10]
        cmp ax, FP_NO_EXP
        je .out
        mov byte [di], 'e'
        inc di
        test ax, ax
        jns .power
        neg ax
        mov byte [di], '-'
        inc di
.power: mov bx, 10
        xor cx, cx
.split: xor dx, dx
        div bx
        push dx
        inc cx
        test ax, ax
        jnz .split
.put:   pop ax
        add al, '0'
        stosb
        loop .put
.out:   mov byte [di], 0
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.scale: xor ah, ah                      ; ST0 times 10^decimals; AX = the decimals
        mov al, [fp_decimals]
        call fp_pow10
        fmulp st1, st0
        ret

; fp_parse: read a number: digits, with a point among them or not, then perhaps "e" and a power of ten with its sign
; ("1.5e-3"). No sign in front: the caller knows what a "-" means where it stands.
;   in:  SI = the text
;   out: CF clear, ST0 = the number (pushed) and SI = past it; or CF set when no number starts there (nothing
;        pushed, SI kept); one more register used meanwhile
fp_parse:
        push ax
        push bx
        push cx
        push dx
        push di
        push si
        fldz
        xor bx, bx                      ; BL = 1 once a digit is seen, BH = 1 after the point
        xor dx, dx                      ; DX = the power of ten still to apply
.next:  mov al, [si]
        cmp al, '.'
        jne .digit
        test bh, bh
        jnz .end
        inc bh
        inc si
        jmp .next
.digit: sub al, '0'
        cmp al, 9
        ja .end
        xor ah, ah
        mov [fp_scratch], ax
        fimul word [fp_ten]
        fiadd word [fp_scratch]
        inc si
        mov bl, 1
        test bh, bh
        jz .next
        dec dx                          ; a digit after the point: a tenth of its weight
        jmp .next
.end:   test bl, bl
        jz .none
        mov al, [si]
        or al, 0x20
        cmp al, 'e'
        jne .apply
        mov di, si                      ; (an "e" with no digits after it is not part of the number)
        inc si
        mov ah, [si]
        cmp ah, '-'
        je .sign
        cmp ah, '+'
        jne .power
.sign:  inc si
.power: xor cx, cx                      ; CX = the power, BL = its digits read
        xor bl, bl
.edigit:
        mov al, [si]
        sub al, '0'
        cmp al, 9
        ja .edone
        cmp bl, FP_EXP_DIGITS
        jae .edone
        push ax
        mov ax, 10
        push dx
        mul cx
        pop dx
        mov cx, ax
        pop ax
        push ax
        xor ah, ah
        add cx, ax
        pop ax
        inc si
        inc bl
        jmp .edigit
.edone: test bl, bl
        jnz .signed
        mov si, di
        jmp .apply
.signed:
        cmp ah, '-'
        jne .add
        neg cx
.add:   add dx, cx
.apply: mov ax, dx
        call fp_pow10
        fmulp st1, st0
        pop ax                          ; (the SI saved at the start is not wanted)
        clc
        jmp .out
.none:  fstp st0
        pop si
        stc
.out:   pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret
