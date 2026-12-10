; user/libtest/bad_exports.inc: /lib/libbad.so's one entry point (user/lib/libbad.asm), which no load reaches.
;
; Job: as user/libc/exports.inc, for the library made wrong on purpose.
;   EXPORT ordinal, routine

        section .rodata

%define LIBBAD_NAME "libbad.so"         ; the library's file, in /lib

        EXPORT  1, lbad_nothing
