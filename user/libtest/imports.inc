; user/libtest/imports.inc: what /lib/libtest.so imports: one routine of the C library, which it does not call.
;
; Job: give the test library an import, as a library that uses another has (docs/LIBRARIES.md, "A library's
; imports"), so loading it links a record of its own.

        section .text

%include "user/libc/exports.inc"
        IMPORT_FROM LIBC_NAME, str_len
