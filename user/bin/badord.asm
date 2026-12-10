; user/bin/badord.asm: /bin/badord, a program that imports an entry point /lib/libc.so does not have.
;
; Job: test that the loader checks every ordinal of an import table against the library's export table
; (kernel/proc/lib.inc, lib_entry; docs/LIBRARIES.md). Its table, written by hand here, asks libc.so for ordinal
; BADORD_ORDINAL, past the library's last entry point: execve fails with -ENOEXEC, and the shell says "sh: badord:
; Exec format error" (status 126). A program built with IMPORT_LIBC can never do this: NASM refuses a name that
; user/libc/exports.inc does not number.

BADORD_ORDINAL      equ 999

%include "user/libc/crt0_shared.inc"

        section .imports
badord_record:                          ; one pex_import_t record: libc.so, one entry point, a bad ordinal
        db LIBC_NAME
        times PEX_LIBNAME_SIZE - ($ - badord_record) db 0
        dw 1
        dw BADORD_ORDINAL, 0

        section .text

; main: never runs (execve refuses the file).
;   in:  CX = argc, SI = argv
;   out: AX = 0
main:
        xor ax, ax
        ret

%include "user/libc/libc_shared.inc"
