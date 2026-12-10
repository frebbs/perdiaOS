; user/libc/libc_shared.inc: the end of a program that imports the shared C library.
;
; Job: a program that starts with user/libc/crt0_shared.inc includes this file LAST, in the place of
; user/libc/libc.inc: the library itself is not in the program (it is /lib/libc.so, user/lib/libc.asm), so all that
; is left is to mark where the import table, .data and .bss end, which the header measures. Anything placed after
; this file would be left out of those sizes.

        section .imports
pex_imports_end:

        section .data
%ifdef PROGRAM_SPLIT
        align 2, db 0                   ; (the bss, which may hold words aligned with alignb 2, follows at once)
%endif
pex_data_end:

        section .bss
pex_bss_end:
