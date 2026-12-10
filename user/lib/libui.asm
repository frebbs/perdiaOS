; user/lib/libui.asm: /lib/libui.so, the widget library: a window's labels, buttons, fields and lists.
;
; Job: build user/libui (docs/APPLICATIONS.md, "Writing a libui program") as a shared library (docs/LIBRARIES.md;
; user/lib/library.inc): one copy in memory for every program with widgets, reached by far calls. It is the first
; library that imports others: it draws with /lib/libgfx.so, has its window from /lib/libwin.so and divides with
; /lib/libc.so (user/libui/imports.inc). Its routines keep their state in the ui_t and the widget table the program
; provides, as a library has no variables of its own.

%define LIBRARY_EXPORTS "user/libui/exports.inc"
%define LIBRARY_IMPORTS "user/libui/imports.inc"
%include "user/lib/library.inc"

        section .text                   ; the routines
%include "user/libui/ui.inc"
%include "user/libui/layout.inc"
%include "user/libui/paint.inc"
%include "user/libui/widgets.inc"
%include "user/libui/keys.inc"
%include "user/libui/pointer.inc"
%include "user/libui/message.inc"

        LIBRARY_END
