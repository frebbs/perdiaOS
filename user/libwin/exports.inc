; user/libwin/exports.inc: the window library's entry points, numbered: what /lib/libwin.so exports.
;
; Job: as user/libc/exports.inc for the C library: each routine's ORDINAL, read by the library (user/lib/libwin.asm,
; through user/lib/library.inc) and by the programs that import it (after user/libc/crt0_shared.inc:
; IMPORT_FROM LIBWIN_NAME, ...). An ordinal is never changed or given to another routine; new ones go at the end.
;   EXPORT ordinal, routine
; It also holds win_t, the window's state a program provides.

        section .rodata

%include "kernel/syscall/win_format.inc"

; A program's window.
struc win_t
    .fd         resw 1                  ; the descriptor of /dev/win
    .w          resw 1                  ; the inside's size, from the last WIN_EV_RESIZE
    .h          resw 1
    .event      resb win_event_t_size   ; the last event read
    .ex         resw 1                  ; the part the last WIN_EV_EXPOSE asks to be drawn again, in pixels of the
    .ey         resw 1                  ;   inside: its corner,
    .ew         resw 1                  ;   and its size (the whole inside: 0, 0, w, h)
    .eh         resw 1
endstruc


%define LIBWIN_NAME "libwin.so"         ; the library's file, in /lib

        EXPORT  1, win_open
        EXPORT  2, win_close
        EXPORT  3, win_timer
        EXPORT  4, win_next_event
        EXPORT  5, win_invalidate
        EXPORT  6, win_theme
        EXPORT  7, win_open_kind        ; the desktop session's (user/libwin/desk.inc)
        EXPORT  8, win_list
        EXPORT  9, win_act
        EXPORT 10, win_place
        EXPORT 11, win_icon
        EXPORT 12, win_icon_data
