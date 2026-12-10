; user/bin/false.asm: /bin/false: do nothing, unsuccessfully.
;
; Job: exit with status 1, as UNIX's false does ("false; echo $?" prints 1).

EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"

        section .text

; main: fail.
;   in:  nothing used
;   out: AX = EXIT_FAILURE
main:
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
