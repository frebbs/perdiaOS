; user/libui/imports.inc: what /lib/libui.so imports from the other libraries.
;
; Job: the widget library is the first library that uses others (docs/LIBRARIES.md, "A library's imports"): it draws
; with libgfx, has its window and events from libwin, and divides with the C library, rather than carry copies.
; user/lib/library.inc reads this file (LIBRARY_IMPORTS) before the library's own entry points: each IMPORT_FROM line
; is a record of the library's import table and a stub per routine, filled when the kernel loads the library.

        section .text

%include "user/libc/exports.inc"
        IMPORT_FROM LIBC_NAME, math_div32
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_line, gfx_fill_ellipse, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event
