; user/libc/stdio.inc: printing text and numbers on standard output.
;
; Job: the output a program needs most, built on write(1, ...): strings, single characters, and unsigned numbers in
; decimal, optionally right-aligned in a field. Every routine keeps every register.
;
; A write that fails (-EINTR when Ctrl+C stopped it, kernel/syscall/sys_tty.inc) sets stdout's ERROR INDICATOR, as C's
; stdio does: it stays set until clearerr_stdout, so a routine that prints in a loop asks ferror_stdout once a line
; and stops when it is set, rather than checking each character.
;
; The same file is built into the shared library (user/lib/libc.asm, with LIBC_SHARED defined): there the bytes being
; printed are put on the caller's stack (SS = DS in a program, so their address is a pointer write can take), and
; the error indicator is the library's INSTANCE DATA (docs/LIBRARIES.md): each process that imports libc has its
; own, reached between STDOUT_ERROR and STDOUT_ERROR_END (DS = the process's copy for a moment; a static program's
; DS is its own segment already, and the two macros are empty).

STDIN               equ 0
STDOUT              equ 1
STDERR              equ 2
NUMBER_DIGITS       equ 10              ; 4294967295, the largest 32-bit number, has ten

        section .bss
stdout_error        resb 1              ; 1 once a write to standard output has failed (C's ferror(stdout))

%ifdef LIBC_SHARED
  %define STDOUT_ERROR LIBRARY_DATA
  %define STDOUT_ERROR_END LIBRARY_DATA_END
%else
  %define STDOUT_ERROR
  %define STDOUT_ERROR_END
%endif

        section .text

; puts: a zero-terminated string on standard output (without adding a newline, unlike C's puts).
;   in:  SI = the string
;   out: CF set when the write failed (and stdout's error indicator is set); else CF clear
puts:
        push ax
        push bx
        push cx
        push dx
        call str_len                    ; CX = its length
        mov dx, cx
        mov cx, si
        mov bx, STDOUT
        call write
        jnc .done
        STDOUT_ERROR
        mov byte [stdout_error], 1      ; (MOV, PUSH and POP leave CF set)
        STDOUT_ERROR_END
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; putchar: one character on standard output.
;   in:  AL = the character
;   out: CF set when the write failed (and stdout's error indicator is set); else CF clear
putchar:
        push bx
        push cx
        push dx
        push ax                         ; the character, on the stack: SP is its address
        mov cx, sp
        mov bx, STDOUT
        mov dx, 1
        call write
        pop ax
        jnc .done
        STDOUT_ERROR
        mov byte [stdout_error], 1      ; (MOV, PUSH and POP leave CF set)
        STDOUT_ERROR_END
.done:  pop dx
        pop cx
        pop bx
        ret

; ferror_stdout: has a write to standard output failed since the last clearerr_stdout? (C's ferror(stdout).)
;   in:  nothing
;   out: CF set when one has; else CF clear
ferror_stdout:
        STDOUT_ERROR
        cmp byte [stdout_error], 1      ; CF set (below 1) when none has
        STDOUT_ERROR_END
        cmc
        ret

; clearerr_stdout: forget earlier failures of standard output (C's clearerr(stdout)).
;   in:  nothing
;   out: nothing
clearerr_stdout:
        STDOUT_ERROR
        mov byte [stdout_error], 0
        STDOUT_ERROR_END
        ret

; put_newline: a newline (CR LF, as the terminal wants).
;   in:  nothing
;   out: nothing
put_newline:
        push ax
        mov al, 13
        call putchar
        mov al, 10
        call putchar
        pop ax
        ret

; put_udec32: an unsigned 32-bit number in decimal, right-aligned in a field of CX characters (0: no padding).
;   in:  DX:AX = the number, CX = the field's width
;   out: nothing
put_udec32:
        push ax
        push bx
        push cx
        push dx
        push di
        push si
        push bp
        mov bp, sp                      ; the digits, on the stack below BP
        sub sp, NUMBER_DIGITS
        mov si, cx                      ; SI = the width
        mov di, bp                      ; digits are written backwards from the end
        mov bx, 10
.digit: call math_div32                 ; DX:AX /= 10, CX = the digit
        dec di
        add cl, '0'
        mov [di], cl
        mov cx, ax
        or cx, dx
        jnz .digit
        mov cx, bp
        sub cx, di                      ; CX = the digits
.pad:   cmp cx, si
        jae .print
        mov al, ' '
        call putchar
        inc cx
        jmp .pad
.print: mov cx, bp
        sub cx, di
.out:   mov al, [di]                    ; (DS = SS in a program)
        call putchar
        inc di
        loop .out
        mov sp, bp
        pop bp
        pop si
        pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret
