; user/bin/libbad.asm: /bin/libbad: a program that imports a library made wrong on purpose.
;
; Job: for the lib.errors test (docs/LIBRARIES.md, "Test libraries"): it imports /lib/libbad.so, whose own import
; names an entry point the C library does not have, so execve refuses it (ENOEXEC) and this program never runs.

%include "user/libc/crt0_shared.inc"
%include "user/libtest/bad_exports.inc"
        IMPORT_FROM LIBBAD_NAME, lbad_nothing

        section .text

; main: never reached.
;   in:  nothing used
;   out: AX = 0
main:
        call lbad_nothing
        xor ax, ax
        ret

%include "user/libc/libc_shared.inc"
