; user/lib/libwin.asm: /lib/libwin.so, the window library: a graphical program's window and its events.
;
; Job: build user/libwin (docs/WINDOWS.md) as a shared library (docs/LIBRARIES.md; user/lib/library.inc): one copy
; in memory for every graphical program, reached by far calls. Its routines keep their state in a win_t the program
; provides, as a library has no variables of its own. It imports libc and libgfx: user/libwin/imports.inc.

%define LIBRARY_EXPORTS "user/libwin/exports.inc"
%define LIBRARY_IMPORTS "user/libwin/imports.inc"
%include "user/lib/library.inc"

        section .text                   ; the routines
%include "user/libwin/win.inc"
%include "user/libwin/desk.inc"

        LIBRARY_END
