; user/bin/true.asm: /bin/true: do nothing, successfully.
;
; Job: exit with status 0, as UNIX's true does. With /bin/false it shows the shell keeping a program's exit status
; ("true; echo $?" prints 0).

%include "user/libc/crt0.inc"

        section .text

; main: succeed.
;   in:  nothing used
;   out: AX = 0
main:
        xor ax, ax
        ret

%include "user/libc/libc.inc"
