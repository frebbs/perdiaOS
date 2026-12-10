; user/libwin/imports.inc: what /lib/libwin.so imports from the other libraries.
;
; Job: the window library makes its system calls through the C library (open, ioctl, read, close) and sends the
; request it draws, an invalidation, through libgfx (docs/LIBRARIES.md, "A library's imports"). user/lib/library.inc
; reads this file (LIBRARY_IMPORTS) before the library's own entry points: each IMPORT_FROM line is a record of the
; library's import table and a stub per routine, filled when the kernel loads the library.

        section .text

%include "user/libc/exports.inc"
        IMPORT_FROM LIBC_NAME, open, close, ioctl, read, write
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_send
