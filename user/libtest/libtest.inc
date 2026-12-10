; user/libtest/libtest.inc: the test library's routines: a counter in instance data.
;
; Job: show a library's INSTANCE DATA working (docs/LIBRARIES.md, "Instance data"): ltest_counter starts at
; LTEST_FIRST in the library's .data (its first value, in the file after the text) and ltest_spare at zero in its
; .bss; every process that imports the library has its own copy of both, given its first values by execve and
; copied by fork. The library reaches them between LIBRARY_DATA and LIBRARY_DATA_END (user/lib/library.inc).

LTEST_FIRST         equ 100

        section .data
ltest_counter       dw LTEST_FIRST      ; this process's count

        section .bss
ltest_spare         resw 1              ; starts at zero in each process

        section .text

; ltest_count: count one more in this process's counter.
;   in:  nothing
;   out: AX = the count after it (LTEST_FIRST + 1 the first time)
ltest_count:
        LIBRARY_DATA
        inc word [ltest_counter]
        mov ax, [ltest_counter]
        LIBRARY_DATA_END
        ret

; ltest_zero: the word of .bss, which no routine writes.
;   in:  nothing
;   out: AX = it (0)
ltest_zero:
        LIBRARY_DATA
        mov ax, [ltest_spare]
        LIBRARY_DATA_END
        ret

; ltest_data_sel: the selector of this process's copy, as the kernel wrote it into the header.
;   in:  nothing
;   out: AX = the selector
ltest_data_sel:
        mov ax, [cs:pex_header_t.data_sel]
        ret
