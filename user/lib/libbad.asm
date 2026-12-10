; user/lib/libbad.asm: /lib/libbad.so, a library made wrong on purpose, for the tests.
;
; Job: a library whose own import names an entry point that libc.so does not have (user/libtest/bad_imports.inc),
; so the kernel refuses it when a program asks for it (kernel/proc/lib.inc, lib_link): /bin/libbad's execve gives
; ENOEXEC, the shell says "Exec format error", and nothing stays loaded (docs/LIBRARIES.md, "Test libraries").

%define LIBRARY_EXPORTS "user/libtest/bad_exports.inc"
%define LIBRARY_IMPORTS "user/libtest/bad_imports.inc"
%include "user/lib/library.inc"

        section .text

; lbad_nothing: does nothing (it is never reached: the library is never loaded).
;   in:  nothing
;   out: nothing
lbad_nothing:
        ret

        LIBRARY_END
