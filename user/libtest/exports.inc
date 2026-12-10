; user/libtest/exports.inc: the test library's entry points, numbered: what /lib/libtest.so exports.
;
; Job: as user/libc/exports.inc for the C library: each routine's ORDINAL in /lib/libtest.so, read by the library
; (user/lib/libtest.asm) and by /bin/libtest, which imports it. /lib/libtest.so is a library for the tests, not for
; programs (docs/LIBRARIES.md, "Test libraries"): it has instance data, so each process that imports it has its own
; counter, and it is the fifth library /bin/libtest has loaded at once.
;   EXPORT ordinal, routine

        section .rodata

%define LIBTEST_NAME "libtest.so"       ; the library's file, in /lib

        EXPORT  1, ltest_count
        EXPORT  2, ltest_zero
        EXPORT  3, ltest_data_sel
