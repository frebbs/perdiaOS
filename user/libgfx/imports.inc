; user/libgfx/imports.inc: what /lib/libgfx.so imports from the other libraries.
;
; Job: the graphics library sends its batches with the C library's write rather than carry an int 80h wrapper of its
; own (docs/LIBRARIES.md, "A library's imports"). user/lib/library.inc reads this file (LIBRARY_IMPORTS) before the
; library's own entry points: each IMPORT_FROM line is a record of the library's import table and a stub per
; routine, filled when the kernel loads the library.

        section .text

%include "user/libc/exports.inc"
        IMPORT_FROM LIBC_NAME, write
