; user/bin/nolib.asm: /bin/nolib, a program that imports a library /lib does not have, to show execve refusing it.
;
; Job: test the loader's first error (kernel/proc/lib.inc; docs/LIBRARIES.md). Its import table, written by hand
; here rather than by IMPORT_LIBC, names "libnone.so", which is not on the disk: execve fails with -ELIBACC before
; the program's memory is touched, and the shell says which library is missing ("sh: nolib: /lib/libnone.so: No
; such file or directory", status 127, as Linux's loader exits with). The program itself would print nothing.

%include "user/libc/crt0_shared.inc"

        section .imports
nolib_record:                           ; one pex_import_t record: the name, one entry point, ordinal 1
        db "libnone.so"
        times PEX_LIBNAME_SIZE - ($ - nolib_record) db 0
        dw 1
        dw 1, 0

        section .text

; main: never runs (execve refuses the file).
;   in:  CX = argc, SI = argv
;   out: AX = 0
main:
        xor ax, ax
        ret

%include "user/libc/libc_shared.inc"
