; user/lib/libgfx.asm: /lib/libgfx.so, the graphics library: drawing requests for a graphical window.
;
; Job: build user/libgfx (docs/WINDOWS.md) as a shared library (docs/LIBRARIES.md; user/lib/library.inc): one copy
; in memory for every graphical program, reached by far calls. Its routines keep their state in a gfx_t the program
; provides, as a library has no variables of its own. It imports libc (write): user/libgfx/imports.inc.

%define LIBRARY_EXPORTS "user/libgfx/exports.inc"
%define LIBRARY_IMPORTS "user/libgfx/imports.inc"
%include "user/lib/library.inc"

        section .text                   ; the routines
%include "user/libgfx/gfx.inc"

        LIBRARY_END
