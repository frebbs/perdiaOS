; user/libc/libc.inc: the C library, all of it, and the end of a program.
;
; Job: a program (user/bin/<name>.asm) includes this file LAST, as a program is linked with its library last. It
; brings in the library (the system-call wrappers, stdio, the error messages, and the string and arithmetic routines
; of lib/) and then
; marks where the program's .data and .bss end, which the header written by user/libc/crt0.inc measures. Anything
; placed after it would be left out of those sizes.

%include "lib/string.inc"
%include "lib/math.inc"
%include "user/libc/syscalls.inc"
%include "user/libc/stdio.inc"
%include "user/libc/errors.inc"         ; strerror and complain (the errno names come with crt0.inc)

        section .data
pex_data_end:

        section .bss
pex_bss_end:
