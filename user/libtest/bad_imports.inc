; user/libtest/bad_imports.inc: what /lib/libbad.so imports: an entry point the C library does not have.
;
; Job: a library whose own imports fail (docs/LIBRARIES.md, "Test libraries"): ordinal LTEST_BAD_ORDINAL of libc.so
; does not exist, so loading /lib/libbad.so fails, and the execve of /bin/libbad with it (ENOEXEC).

LTEST_BAD_ORDINAL   equ 999

        section .text

%include "user/libc/exports.inc"
ORD_ltest_missing   equ LTEST_BAD_ORDINAL
        IMPORT_FROM LIBC_NAME, ltest_missing
