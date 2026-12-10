; user/bin/fcalc.asm: /apps/bin/fcalc, a line calculator with real numbers, on the floating-point unit.
;
; Job: read arithmetic as it is written, a line at a time, and print each line's value, as UNIX's bc does:
;       $ fcalc
;       (1 + 2) * 3
;       9
;       sqrt(2) ^ 2 - 2 * sin(pi / 6)
;       1
; It reads lines from its standard input until end of file (Ctrl+D at the start of a line) or a line "quit"; with
; "-f FILE", from the file. With other arguments it works them out as one line and ends ("fcalc 2^0.5"; status 1
; for a line it cannot read).
; A line holds numbers ("12", "0.5", ".5", "6.02e23", "0x1F"), the operators + - * / and ^ (a power), a - in front of
; anything, parentheses, the functions sqrt, sin, cos, tan, asin, acos, atan (angles in radians), ln, exp and abs,
; the constants pi and e, ans (the last line's value) and variables. * and / bind tighter than + and -, ^ tighter
; still and from the right (2^3^2 is 2^9; -2^2 is -4). "x = 2 * pi" sets a variable (a name of letters, digits and
; _, a letter first) and prints nothing; "hex 255" prints the value as a whole number in hexadecimal ("0xFF").
; Results are printed with FCALC_DIGITS significant digits. A division by zero gives "inf" and an operation with no
; answer among the real numbers (sqrt(-1), ln(-1), 0/0) gives "nan": the FPU's own answers when its errors are masked.
;
; HOW IT READS ITS INPUT: whatever a read brings (a terminal gives a line a read; a file or a pipe as much as fits)
; is kept in calc_in, and calc_next_line hands out one line at a time; a line of FCALC_LINE_MAX characters or more
; is refused with a message.
;
; HOW IT READS A LINE: a RECURSIVE DESCENT parser, one routine per level of the grammar, each calling the level
; that binds tighter:
;       expression = term { ("+" | "-") term }
;       term       = signed { ("*" | "/") signed }
;       signed     = "-" signed | "+" signed | power
;       power      = primary [ "^" signed ]
;       primary    = number | "(" expression ")" | function "(" expression ")" | constant | variable
;       line       = [ "hex" ] expression | name "=" expression
; SI walks along the line; each routine leaves its value on the FPU's stack (ST0). The FPU has only eight registers,
; so a routine that must keep a value while it reads the next operand moves it to the CPU's stack (10 bytes, all 80
; bits) and takes it back afterwards: however deep the parentheses go, the FPU holds two or three numbers.
; A mistake anywhere jumps to calc_fail, which puts the stack pointer back to where calc_eval started: the routines
; in between are simply abandoned.
;
; Without an FPU the program says so and ends with status 1 (the kernel has no emulator). The arithmetic is
; user/libm's; only the 8087's instructions are used (cpu 8086), so it runs on a 287.

%define PROGRAM_STACK 4096              ; nested parentheses use the CPU's stack: room for a whole line of them

FCALC_LINE_MAX      equ 128
FCALC_DIGITS        equ 12
FCALC_NAME_MAX      equ 9               ; a name's characters, with room for the zero that ends it
FCALC_REAL          equ 10              ; a number moved to the CPU's stack, or kept in a variable: 10 bytes
FCALC_VARS          equ 16              ; the variables a session may set
FCALC_HEX_DIGITS    equ 16              ; a whole number of 64 bits, in hexadecimal
EXIT_FAILURE        equ 1
KIND_FUNCTION       equ 0
KIND_CONSTANT       equ 1
KIND_WORD           equ 2               ; a word of the line's grammar (hex): not a value, and not a variable's name
SHOW_DECIMAL        equ 0               ; what calc_eval's line asks for: its value in decimal,
SHOW_HEX            equ 1               ;   in hexadecimal,
SHOW_NOTHING        equ 2               ;   or nothing (a variable was set)

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC sysinfo, read, open, puts, complain, put_newline, str_skip_spaces, str_match_word
%include "user/libm/math.inc"
%include "user/libm/text.inc"

; A name the calculator knows.
struc name_t
    .text       resb FCALC_NAME_MAX     ; its letters, ended by zeros
    .kind       resb 1                  ; KIND_FUNCTION (an argument in parentheses follows) or KIND_CONSTANT
    .routine    resw 1                  ; a function: ST0 to ST0; a constant: pushes it
endstruc

; A variable: its name (an empty name: a free entry) and its value, all 80 bits of it.
struc var_t
    .name       resb FCALC_NAME_MAX
    .value      resb FCALC_REAL
endstruc

; NAME text, kind, routine: an entry of the table of names.
%macro NAME 3
%%entry:
        db %1
        times FCALC_NAME_MAX - ($ - %%entry) db 0
        db %2
        dw %3
%endmacro

        section .rodata
msg_no_fpu          db "fcalc: this machine has no floating-point unit (FPU)", 13, 10, 0
msg_syntax          db "fcalc: syntax error", 13, 10, 0
msg_unknown         db "fcalc: unknown name: ", 0
msg_fixed           db "fcalc: cannot be set: ", 0
msg_vars            db "fcalc: too many variables", 13, 10, 0
msg_long            db "fcalc: line too long", 13, 10, 0
msg_hex_range       db "fcalc: out of range for hexadecimal", 13, 10, 0
word_quit           db "quit", 0
word_file           db "-f", 0
msg_name            db "fcalc", 0
calc_sixteen        dw 16
calc_two63          dd 9223372036854775808.0    ; 2^63: the whole numbers of 64 bits are below it (a power of two:
                                                ; exact)
calc_names:
        NAME "sqrt", KIND_FUNCTION, calc_sqrt
        NAME "sin",  KIND_FUNCTION, fp_sin
        NAME "cos",  KIND_FUNCTION, fp_cos
        NAME "tan",  KIND_FUNCTION, calc_tan
        NAME "ln",   KIND_FUNCTION, fp_ln
        NAME "exp",  KIND_FUNCTION, fp_exp
        NAME "abs",  KIND_FUNCTION, calc_abs
        NAME "asin", KIND_FUNCTION, fp_asin
        NAME "acos", KIND_FUNCTION, fp_acos
        NAME "atan", KIND_FUNCTION, fp_atan
        NAME "pi",   KIND_CONSTANT, calc_pi
        NAME "e",    KIND_CONSTANT, calc_e
        NAME "ans",  KIND_CONSTANT, calc_ans_value
        NAME "hex",  KIND_WORD, 0
calc_names_end:

        section .bss
calc_sp             resw 1              ; the stack pointer calc_fail goes back to
calc_fd             resw 1              ; where the lines come from: STDIN, or the file of "-f FILE"
calc_in_len         resw 1              ; the characters waiting in calc_in
calc_in_end         resb 1              ; 1: the input has ended (what is left in calc_in is its last line)
calc_skip           resb 1              ; 1: the rest of a line too long is being thrown away
calc_show           resb 1              ; SHOW_DECIMAL, SHOW_HEX or SHOW_NOTHING: the line's kind
                    resb 1
calc_ans            rest 1              ; the last line's value (ans; 0 at the start)
calc_int            resq 1              ; a whole number on its way to hexadecimal
calc_digit          resw 1              ; a hexadecimal digit on its way to the FPU
calc_name           resb FCALC_NAME_MAX
calc_target         resb FCALC_NAME_MAX ; the variable a line sets
calc_vars           resb FCALC_VARS * var_t_size
calc_in             resb FCALC_LINE_MAX
calc_line           resb FCALC_LINE_MAX
calc_text           resb FP_TEXT_MAX

        section .text

; main: the arguments as one line; or lines from standard input, or from the file of "-f FILE", until their end.
;   in:  CX = argc, SI = argv
;   out: AX = 0; EXIT_FAILURE with no FPU, for arguments that are not arithmetic, or a file that cannot be opened
main:
        call fp_has_fpu
        jnc .fpu
        mov si, msg_no_fpu
        call puts
        mov ax, EXIT_FAILURE
        ret
.fpu:   fninit
        mov word [calc_fd], STDIN
        cmp cx, 2
        jb .lines
        cmp cx, 3
        jne .join
        push si
        mov si, [si + 2]
        mov di, word_file
        call str_match_word             ; "-f FILE"?
        pop si
        jc .join
        mov bx, [si + 4]
        xor cx, cx                      ; O_RDONLY
        call open
        jc .cannot
        mov [calc_fd], ax
        jmp .lines
.cannot:
        mov si, bx
        mov di, msg_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.join:  call calc_join                  ; the arguments, with spaces between them, in calc_line
        mov si, calc_line
        call calc_print
        mov ax, 0
        jnc .done
        mov ax, EXIT_FAILURE
.done:  ret
.lines: call calc_next_line
        jc .end                         ; end of file
        mov si, calc_line
        call str_skip_spaces
        cmp byte [si], 0
        je .lines                       ; an empty line
        mov di, word_quit
        call str_match_word
        jnc .end
        call calc_print
        jmp .lines
.end:   xor ax, ax
        ret

; calc_next_line: the next line of the standard input, without its end (a newline, or a carriage return). The
; characters after it stay in calc_in for the next call; a line too long is thrown away, to its end, with a
; message; the last line may lack its newline.
;   in:  calc_in, calc_in_len, calc_in_end, calc_skip
;   out: CF clear and calc_line = the line; CF set at the end of the input; AX, BX, CX, DX, SI, DI changed
calc_next_line:
.look:  xor bx, bx                      ; BX = where the line's end is looked for
.scan:  cmp bx, [calc_in_len]
        jae .fill
        mov al, [calc_in + bx]
        cmp al, 10
        je .found
        cmp al, 13
        je .found
        inc bx
        jmp .scan
.found: mov cx, bx                      ; the line, BX characters, into calc_line (fewer than FCALC_LINE_MAX)
        mov si, calc_in
        mov di, calc_line
        rep movsb
        mov byte [di], 0
        inc si                          ; past its end
        mov cx, [calc_in_len]
        sub cx, bx
        dec cx
        mov [calc_in_len], cx
        mov di, calc_in
        rep movsb                       ; the characters after it to the buffer's start
        cmp byte [calc_skip], 0
        je .line
        mov byte [calc_skip], 0         ; that was the end of a line too long: the next one
        jmp .look
.line:  clc
        ret
.fill:  cmp bx, FCALC_LINE_MAX
        jb .read
        cmp byte [calc_skip], 0         ; the buffer is full and holds no end: a line too long
        jne .drop
        mov si, msg_long
        call puts
        mov byte [calc_skip], 1
.drop:  mov word [calc_in_len], 0
        jmp .look
.read:  cmp byte [calc_in_end], 0
        jne .ended
        mov cx, calc_in
        add cx, bx
        mov dx, FCALC_LINE_MAX
        sub dx, bx
        mov bx, [calc_fd]
        call read
        jc .eof
        test ax, ax
        jz .eof
        add [calc_in_len], ax
        jmp .look
.eof:   mov byte [calc_in_end], 1
.ended: mov bx, [calc_in_len]           ; the input has ended: what is left is its last line
        test bx, bx
        jz .none
        cmp byte [calc_skip], 0
        jne .none
        mov byte [calc_in + bx], 10     ; (BX is below FCALC_LINE_MAX: a full buffer was handled above)
        inc word [calc_in_len]
        jmp .look
.none:  stc
        ret

; calc_join: the arguments after the program's name, as one line.
;   in:  CX = argc (2 or more), SI = argv
;   out: calc_line = the line (cut at FCALC_LINE_MAX - 1 characters); AX, BX, CX, SI, DI changed
calc_join:
        mov di, calc_line
        dec cx                          ; the arguments still to copy
        add si, 2
.next:  mov bx, [si]
        add si, 2
.copy:  mov al, [bx]
        inc bx
        test al, al
        jz .ended
        cmp di, calc_line + FCALC_LINE_MAX - 1
        jae .done
        stosb
        jmp .copy
.ended: dec cx
        jz .done
        cmp di, calc_line + FCALC_LINE_MAX - 1
        jae .done
        mov al, ' '
        stosb
        jmp .next
.done:  mov byte [di], 0
        ret

; calc_print: work a line out and print its value, or the message for a line that is not arithmetic.
;   in:  SI = the line
;   out: CF set when the line could not be read; AX, BX, CX, DX, SI, DI changed
calc_print:
        call calc_eval
        jc .done
        cmp byte [calc_show], SHOW_HEX
        je calc_print_hex
        cmp byte [calc_show], SHOW_NOTHING
        jne .decimal
        fstp st0                        ; a variable was set: nothing to print
        clc
        ret
.decimal:
        mov di, calc_text
        mov ax, (FP_SIG << 8) | FCALC_DIGITS
        call fp_format
        mov si, calc_text
        call puts
        call put_newline
        clc
.done:  ret

; calc_eval: the value of a line, which becomes ans; a line "name = expression" sets the variable too, and a line
; "hex expression" asks for hexadecimal.
;   in:  SI = the line
;   out: CF clear, ST0 = its value and calc_show = what to print; or CF set, the message printed and the FPU
;        empty; AX, BX, CX, DX, SI, DI changed
calc_eval:
        mov [calc_sp], sp
        mov byte [calc_show], SHOW_DECIMAL
        call str_skip_spaces
        push si
        call calc_read_name             ; a name first: "hex", or a variable about to be set?
        jc .expression
        call calc_find_name
        jc .set
        cmp byte [bx + name_t.kind], KIND_WORD
        jne .own
        mov byte [calc_show], SHOW_HEX  ; (the one word: hex)
        pop ax                          ; SI stays past it
        jmp .value
.own:   call str_skip_spaces            ; a function or a constant: "pi = 3" is a mistake, "pi * 2" an expression
        cmp byte [si], '='
        jne .expression
        mov si, msg_fixed
        jmp calc_fail_name
.set:   call str_skip_spaces
        cmp byte [si], '='
        jne .expression
        inc si
        pop ax
        push si
        mov si, calc_name
        mov di, calc_target
        mov cx, FCALC_NAME_MAX
        rep movsb                       ; the name, kept while the expression's own names are read
        pop si
        mov byte [calc_show], SHOW_NOTHING
        jmp .value
.expression:
        pop si                          ; no name, or not one being set: the line is an expression
.value: call calc_expression
        call str_skip_spaces
        cmp byte [si], 0
        jne calc_fail                   ; something is left that no rule takes
        fld st0
        fstp tword [calc_ans]
        cmp byte [calc_show], SHOW_NOTHING
        jne .done
        mov si, calc_target
        call calc_variable              ; BX = its entry (made if need be)
        fld st0
        fstp tword [bx + var_t.value]
.done:  fwait
        clc
        ret

; calc_fail: the line is not arithmetic: say so, and return from calc_eval with CF set, whatever routines were in
; the middle of their work. Does not return to its caller.
;   in:  calc_sp
calc_fail:
        mov sp, [calc_sp]
        fninit                          ; the numbers gathered so far are dropped
        mov si, msg_syntax
        call puts
        stc
        ret

; calc_fail_name: as calc_fail, with another message, followed by the name in calc_name ("fcalc: unknown name: y").
; Does not return to its caller.
;   in:  calc_sp, SI = the message
calc_fail_name:
        mov sp, [calc_sp]
        fninit
        call puts
        mov si, calc_name
        call puts
        call put_newline
        stc
        ret

; calc_variable: the entry of a variable, made when it is not there yet.
;   in:  SI = its name
;   out: BX = its var_t; a table already full is a mistake (calc_eval returns, with the message); AX, CX, DI
;        changed
calc_variable:
        mov bx, calc_vars
.look:  mov di, bx
        call calc_same_name
        je .done
        add bx, var_t_size
        cmp bx, calc_vars + FCALC_VARS * var_t_size
        jb .look
        mov bx, calc_vars               ; a new one: the first free entry
.free:  cmp byte [bx + var_t.name], 0
        je .new
        add bx, var_t_size
        cmp bx, calc_vars + FCALC_VARS * var_t_size
        jb .free
        mov sp, [calc_sp]
        fninit
        mov si, msg_vars
        call puts
        stc
        ret
.new:   push si
        lea di, [bx + var_t.name]
        mov cx, FCALC_NAME_MAX
        rep movsb
        pop si
.done:  ret

; calc_same_name: are two names the same?
;   in:  SI, DI = the names (zero-terminated)
;   out: ZF set when they are; AX changed
calc_same_name:
        push si
        push di
.same:  lodsb
        cmp al, [di]
        jne .done
        inc di
        test al, al
        jnz .same
.done:  pop di
        pop si
        ret

; calc_print_hex: print a value as a whole number in hexadecimal (rounded: "0xFF", "-0x10"), for calc_print.
;   in:  ST0 = the value (popped)
;   out: CF set when it is no whole number of 64 bits (NaN, infinite, 2^63 or more), with the message; AX, BX,
;        CX, DX, SI, DI changed
calc_print_hex:
        frndint
        fld st0
        fabs
        fcomp dword [calc_two63]
        call fp_flags
        jp .range
        jb .whole
.range: fstp st0
        mov si, msg_hex_range
        call puts
        stc
        ret
.whole: fistp qword [calc_int]
        fwait
        mov di, calc_text
        test byte [calc_int + 7], 0x80
        jz .positive
        mov al, '-'
        stosb
        mov bx, calc_int                ; the magnitude: the 64 bits' two's complement
        not word [bx]
        not word [bx + 2]
        not word [bx + 4]
        not word [bx + 6]
        add word [bx], 1
        adc word [bx + 2], 0
        adc word [bx + 4], 0
        adc word [bx + 6], 0
.positive:
        mov ax, '0' | ('x' << 8)
        stosw
        mov dx, FCALC_HEX_DIGITS        ; DX = the digits still to come
        mov si, di                      ; SI = where the first digit was written (none while they are zeros)
.digit: xor ax, ax
        mov cx, 4
.bit:   shl word [calc_int], 1          ; the 64 bits a digit to the left, its top four bits into AL
        rcl word [calc_int + 2], 1
        rcl word [calc_int + 4], 1
        rcl word [calc_int + 6], 1
        rcl al, 1
        loop .bit
        cmp dx, 1
        je .write                       ; the last digit is written even when it is 0
        cmp di, si
        jne .write
        test al, al
        jz .next                        ; a zero in front: left out
.write: cmp al, 10
        jb .number
        add al, 'A' - '0' - 10
.number:
        add al, '0'
        stosb
.next:  dec dx
        jnz .digit
        mov byte [di], 0
        mov si, calc_text
        call puts
        call put_newline
        clc
        ret

; calc_expression: terms added and subtracted, from the left.
;   in:  SI = the text
;   out: ST0 = the value, SI = past it; AX, BX, CX, DX, DI changed
calc_expression:
        call calc_term
.more:  call str_skip_spaces
        mov al, [si]
        cmp al, '+'
        je .op
        cmp al, '-'
        jne .done
.op:    inc si
        push ax
        call calc_keep
        call calc_term
        call calc_back                  ; ST0 = the left one, ST1 = the right one
        pop ax
        cmp al, '+'
        jne .minus
        faddp st1, st0
        jmp .more
.minus: fsubrp st1, st0
        jmp .more
.done:  ret

; calc_term: signed values multiplied and divided, from the left.
;   in:  SI = the text
;   out: ST0 = the value, SI = past it; AX, BX, CX, DX, DI changed
calc_term:
        call calc_signed
.more:  call str_skip_spaces
        mov al, [si]
        cmp al, '*'
        je .op
        cmp al, '/'
        jne .done
.op:    inc si
        push ax
        call calc_keep
        call calc_signed
        call calc_back
        pop ax
        cmp al, '*'
        jne .divide
        fmulp st1, st0
        jmp .more
.divide:
        fdivrp st1, st0
        jmp .more
.done:  ret

; calc_signed: a power, with any signs in front of it.
;   in:  SI = the text
;   out: ST0 = the value, SI = past it; AX, BX, CX, DX, DI changed
calc_signed:
        call str_skip_spaces
        mov al, [si]
        cmp al, '+'
        je .plus
        cmp al, '-'
        jne calc_power
        inc si
        call calc_signed
        fchs
        ret
.plus:  inc si
        jmp calc_signed

; calc_power: a primary, perhaps raised to a signed power (which may itself hold a "^": from the right).
;   in:  SI = the text
;   out: ST0 = the value, SI = past it; AX, BX, CX, DX, DI changed
calc_power:
        call calc_primary
        call str_skip_spaces
        cmp byte [si], '^'
        jne .done
        inc si
        call calc_keep
        call calc_signed
        call calc_back                  ; ST0 = the base, ST1 = the power
        fxch
        call fp_pow
.done:  ret

; calc_keep: move the value on the FPU's stack to the CPU's stack. It takes its own return address off the stack
; first and leaves by a jump, so the FCALC_REAL bytes stay on the caller's stack when it is back there.
;   in:  ST0 = the value (popped)
;   out: the value on the CPU's stack (SP is FCALC_REAL lower); BX, DI changed
calc_keep:
        pop bx                          ; where to go back to
        sub sp, FCALC_REAL
        mov di, sp
        fstp tword [di]                 ; (DS = SS in a program)
        fwait
        jmp bx

; calc_back: take back the value calc_keep moved to the CPU's stack.
;   in:  the value on the CPU's stack, just above the return address
;   out: ST0 = the value (pushed); SP is FCALC_REAL higher; BX, DI changed
calc_back:
        pop bx
        mov di, sp
        fld tword [di]
        add sp, FCALC_REAL
        jmp bx

; calc_primary: a number, a parenthesis, a function of a parenthesis, or a constant.
;   in:  SI = the text
;   out: ST0 = the value, SI = past it; AX, BX, CX, DX, DI changed
calc_primary:
        call str_skip_spaces
        cmp byte [si], '('
        je .group
        call calc_read_name
        jc .number
        call calc_find_name             ; BX = its entry
        jc .variable
        cmp byte [bx + name_t.kind], KIND_CONSTANT
        je .call
        cmp byte [bx + name_t.kind], KIND_FUNCTION
        jne calc_fail                   ; a word of the line (hex) is not a value
        call str_skip_spaces
        cmp byte [si], '('
        jne calc_fail
        push bx
        call .group
        pop bx
.call:  jmp [bx + name_t.routine]
.variable:
        push si
        mov si, calc_name
        mov bx, calc_vars
.look:  mov di, bx
        call calc_same_name
        je .known
        add bx, var_t_size
        cmp bx, calc_vars + FCALC_VARS * var_t_size
        jb .look
        mov si, msg_unknown
        jmp calc_fail_name
.known: pop si
        fld tword [bx + var_t.value]
        ret
.number:
        cmp byte [si], '0'
        jne .decimal
        mov al, [si + 1]
        or al, 0x20
        cmp al, 'x'
        je calc_hex_number
.decimal:
        call fp_parse
        jc calc_fail
        ret
.group: inc si
        call calc_expression
        call str_skip_spaces
        cmp byte [si], ')'
        jne calc_fail
        inc si
        ret

; calc_hex_number: a whole number in hexadecimal ("0x1F", "0XFF"): each digit multiplies what came before by
; 16 and is added, on the FPU, which holds 64 bits of digits exactly.
;   in:  SI = the text, at its "0x"
;   out: ST0 = the number, SI = past it; no digit after the "0x" is a mistake (calc_fail); AX, CX changed
calc_hex_number:
        add si, 2
        fldz
        xor cx, cx                      ; CX = the digits read
.digit: mov al, [si]
        sub al, '0'
        cmp al, 9
        jbe .add
        mov al, [si]
        or al, 0x20
        sub al, 'a'
        cmp al, 'f' - 'a'
        ja .end
        add al, 10
.add:   cbw
        mov [calc_digit], ax
        fimul word [calc_sixteen]
        fiadd word [calc_digit]
        inc si
        inc cx
        jmp .digit
.end:   jcxz .none
        ret
.none:  jmp calc_fail

; calc_read_name: read a name: a letter, then letters, digits and "_", in small letters.
;   in:  SI = the text
;   out: CF clear, calc_name = the name and SI = past it; CF set when no letter is there (SI kept). A name longer
;        than FCALC_NAME_MAX - 1 is a mistake (calc_fail). AX, CX, DI changed
calc_read_name:
        mov di, calc_name
        xor cx, cx                      ; CX = its characters
.char:  mov al, [si]
        cmp al, '_'
        je .take
        jcxz .letter                    ; (a digit is not a name's first character)
        cmp al, '0'
        jb .letter
        cmp al, '9'
        jbe .take
.letter:
        or al, 0x20                     ; a capital as its small letter
        cmp al, 'a'
        jb .ended
        cmp al, 'z'
        ja .ended
.take:  cmp cx, FCALC_NAME_MAX - 1
        jae calc_fail                   ; longer than any name
        stosb
        inc si
        inc cx
        jmp .char
.ended: jcxz .none
        mov byte [di], 0
        clc
        ret
.none:  stc
        ret

; calc_find_name: a name's entry in the table of fcalc's own names (functions, constants, words).
;   in:  calc_name = the name
;   out: CF clear and BX = its entry; CF set when it is not one of them; AX, DI changed
calc_find_name:
        push si
        mov si, calc_name
        mov bx, calc_names
.look:  mov di, bx
        call calc_same_name
        je .found
        add bx, name_t_size
        cmp bx, calc_names_end
        jb .look
        stc
        jmp .done
.found: clc
.done:  pop si
        ret

; calc_sqrt: the square root (of a negative number: NaN).
;   in:  ST0 = x
;   out: ST0 = its square root
calc_sqrt:
        fsqrt
        ret

; calc_abs: the number without its sign.
;   in:  ST0 = x
;   out: ST0 = |x|
calc_abs:
        fabs
        ret

; calc_tan: the tangent of an angle in radians: its sine over its cosine.
;   in:  ST0 = x
;   out: ST0 = tan x
calc_tan:
        call fp_sincos
        fdivp st1, st0
        ret

; calc_pi: the constant pi.
;   in:  nothing
;   out: ST0 = pi (pushed)
calc_pi:
        fldpi
        ret

; calc_ans_value: the last line's value.
;   in:  calc_ans
;   out: ST0 = it (pushed)
calc_ans_value:
        fld tword [calc_ans]
        ret

; calc_e: the constant e, as exp(1).
;   in:  nothing
;   out: ST0 = e (pushed)
calc_e:
        fld1
        jmp fp_exp

%include "user/libc/libc_shared.inc"
