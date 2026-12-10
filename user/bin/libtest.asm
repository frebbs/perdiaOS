; user/bin/libtest.asm: /bin/libtest: five shared libraries at once, a library's instance data, and stdout's error.
;
; Job: for the lib.instance test (docs/LIBRARIES.md, "Instance data" and "Test libraries"). It imports libc, libui
; (which brings libgfx and libwin) and /lib/libtest.so: five libraries loaded together, more than the four the
; library table once held. It prints:
;   libtest: count 101 102, bss 0           libtest.so's counter, this process's own copy, from its first value 100;
;                                           and its .bss, zero
;   libtest: selectors 55 119               libtest.so's code (the fifth library: LDT entry 2 + 4) and its data's
;                                           (LDT entry 10 + 4), the same in every process
;   libtest: child 103, parent 103          after fork each has its own copy, both going on from 102
;   libtest: ferror 1, after clearerr 0     the shared libc's stdout error indicator (instance data too): set when
;                                           a write to a closed standard output fails, cleared by clearerr_stdout
;   libtest: ok
; The last two lines go to standard error, standard output being closed by then. Run again, it counts from 100 again:
; a new program's copy starts from the library's first values.

LTEST_CHILD_EXIT    equ 0
EXIT_FAILURE        equ 1
STDOUT_FD           equ 1
STDERR_FD           equ 2
WAIT_EXIT_SHIFT     equ 8

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_newline, put_udec32, fork, wait4, _exit, close, write, str_len, \
                    ferror_stdout, clearerr_stdout
%include "user/libgfx/exports.inc"
%include "user/libwin/exports.inc"
%include "user/libui/exports.inc"
        IMPORT_FROM LIBUI_NAME, ui_close
%include "user/libtest/exports.inc"
        IMPORT_FROM LIBTEST_NAME, ltest_count, ltest_zero, ltest_data_sel

        section .rodata
text_count          db "libtest: count ", 0
text_bss            db ", bss ", 0
text_selectors      db "libtest: selectors ", 0
text_child          db "libtest: child ", 0
text_parent         db ", parent ", 0
text_ferror         db "libtest: ferror ", 0
text_cleared        db ", after clearerr ", 0
text_ok             db "libtest: ok", 13, 10, 0
text_space          db " ", 0
text_x              db "x", 0
text_newline        db 13, 10, 0
text_failed         db "libtest: FAILED", 13, 10, 0

        section .bss
ltest_status        resw 2
ltest_line          resb 8              ; a number written out, for standard error

        section .text

; main: the checks, in the order of the file's comment.
;   in:  nothing used
;   out: AX = 0, or EXIT_FAILURE
main:
        mov si, text_count
        call puts
        call ltest_count
        call libtest_number
        mov si, text_space
        call puts
        call ltest_count
        call libtest_number
        mov si, text_bss
        call puts
        call ltest_zero
        call libtest_number
        call put_newline
        mov si, text_selectors
        call puts
        mov ax, [import_ltest_count + 2]        ; the selector execve wrote into the import table
        call libtest_number
        mov si, text_space
        call puts
        call ltest_data_sel
        call libtest_number
        call put_newline
        mov si, text_child              ; (before fork: one line, whoever prints first)
        call puts
        call fork
        jc .failed
        test ax, ax
        jnz .parent
        call ltest_count                ; the child: its copy goes on from 102
        call libtest_number
        mov bx, LTEST_CHILD_EXIT
        call _exit
.parent:
        mov bx, ax
        mov cx, ltest_status
        xor dx, dx
        xor si, si
        call wait4
        jc .failed
        mov si, text_parent
        call puts
        call ltest_count                ; the parent's own copy: 103 too
        call libtest_number
        call put_newline
        mov bx, STDOUT_FD               ; a write to a closed standard output fails, and sets the indicator
        call close
        call clearerr_stdout
        mov si, text_x
        call puts
        jnc .failed
        mov si, text_ferror
        call libtest_error_text
        xor ax, ax
        call ferror_stdout
        adc ax, 0                       ; 1 when it is set
        call libtest_error_number
        call clearerr_stdout
        mov si, text_cleared
        call libtest_error_text
        xor ax, ax
        call ferror_stdout
        adc ax, 0
        call libtest_error_number
        mov si, text_newline
        call libtest_error_text
        mov si, text_ok
        call libtest_error_text
        xor ax, ax
        ret
.failed:
        mov si, text_failed
        call libtest_error_text
        mov ax, EXIT_FAILURE
        ret

; libtest_number: a number in decimal on standard output.
;   in:  AX = the number
;   out: nothing
libtest_number:
        push cx
        push dx
        xor cx, cx
        xor dx, dx
        call put_udec32
        pop dx
        pop cx
        ret

; libtest_error_text: a string on standard error.
;   in:  SI = the string
;   out: nothing
libtest_error_text:
        push ax
        push bx
        push cx
        push dx
        call str_len                    ; CX = its length
        mov dx, cx
        mov cx, si
        mov bx, STDERR_FD
        call write
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; libtest_error_number: a number from 0 to 9 on standard error.
;   in:  AX = the number
;   out: nothing
libtest_error_number:
        push si
        add al, '0'
        mov [ltest_line], al
        mov byte [ltest_line + 1], 0
        mov si, ltest_line
        call libtest_error_text
        pop si
        ret

%include "user/libc/libc_shared.inc"
