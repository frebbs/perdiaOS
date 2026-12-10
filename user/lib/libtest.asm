; user/lib/libtest.asm: /lib/libtest.so, a library for the tests: a counter in instance data.
;
; Job: build user/libtest as a LIBRARY (docs/LIBRARIES.md, "Test libraries"): code, and instance data (a word with a
; first value, a word of bss), so the lib.instance test can see each process keep its own copy. It imports the C
; library, as most libraries do, so it is not loaded alone. It is in /lib for the tests only: no program but
; /bin/libtest uses it.

%define LIBRARY_EXPORTS "user/libtest/exports.inc"
%define LIBRARY_IMPORTS "user/libtest/imports.inc"
%include "user/lib/library.inc"

        section .text                   ; the routines
%include "user/libtest/libtest.inc"

        LIBRARY_END
