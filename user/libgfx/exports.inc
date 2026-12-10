; user/libgfx/exports.inc: the graphics library's entry points, numbered: what /lib/libgfx.so exports.
;
; Job: as user/libc/exports.inc for the C library: each routine's ORDINAL, read by the library (user/lib/libgfx.asm,
; through user/lib/library.inc) and by the programs that import it (after user/libc/crt0_shared.inc:
; IMPORT_FROM LIBGFX_NAME, ...). An ordinal is never changed or given to another routine; new ones go at the end.
;   EXPORT ordinal, routine
; It also holds what a program needs to call them: gfx_t, the batch a program provides, and the font's size.

        section .rodata

%include "kernel/syscall/win_format.inc"

GFX_BATCH           equ 256             ; bytes of requests sent in one write (the kernel takes 256 at a time)
GFX_TEXT_MAX        equ GFX_BATCH - WIN_REQ_TEXT    ; the longest text in one request
GFX_TEXT_HEIGHT     equ 16              ; the font's cells: 8 x 16
GFX_CHAR_SHIFT      equ 3               ; 8 pixels a character

; A batch of requests, in the calling program's memory.
struc gfx_t
    .fd         resw 1                  ; the window's descriptor (/dev/win)
    .used       resw 1                  ; bytes of requests waiting in .batch
    .batch      resb GFX_BATCH
endstruc


%define LIBGFX_NAME "libgfx.so"         ; the library's file, in /lib

        EXPORT  1, gfx_begin
        EXPORT  2, gfx_flush
        EXPORT  3, gfx_fill
        EXPORT  4, gfx_line
        EXPORT  5, gfx_ellipse
        EXPORT  6, gfx_fill_ellipse
        EXPORT  7, gfx_text
        EXPORT  8, gfx_clip
        EXPORT  9, gfx_text_width
        EXPORT 10, gfx_send
