; kernel/syscall/exec_format.inc: the perdiaOS executable format: the header every program and library file starts with.
;
; Job: describe a program file (docs/EXECUTABLE.md has the whole story; docs/LIBRARIES.md the libraries). perdiaOS
; has an executable format of its own, in the spirit of UNIX's a.out: a 32-byte header, then the program's TEXT (its
; code and constants), then its DATA (variables with a starting value). The header also says how much BSS (variables
; that start at zero, not stored in the file) and how much stack the program needs. A program lives in one 64 KB
; segment (CS = DS = ES = SS): the file is loaded at offset 0 of the segment, the header included, so the text's size
; counts the header. Shared by the kernel (the loader, kernel/syscall/sys_exec.inc, kernel/proc/lib.inc) and by
; programs (user/libc/crt0.inc and crt0_shared.inc write the header; user/lib/libc.asm a library's).
;
; Version 1 is a program that needs nothing else. Version 2 adds SHARED LIBRARIES: a program's header says how long
; its IMPORT TABLE is, and the table follows the header in the file (and so in memory): for each library a record
; (pex_import_t: the library's file name in /lib, and how many entry points it uses), then one far pointer per entry
; point (offset, selector). In the file each far pointer holds the entry point's ORDINAL (its number in the library,
; from 1) and 0; the loader writes the entry's offset and the library's selector over them, so the program calls
; "call far [pointer]". A LIBRARY is a version-2 file with PEX_FLAG_LIBRARY: text only (no data, bss or stack), and
; an EXPORT TABLE in its text (a word, how many entry points, then each one's offset, in ordinal order).
;
; Decided 2026-12-10: a PROGRAM OF TWO SEGMENTS (PEX_FLAG_SPLIT; docs/EXECUTABLE.md, "Two segments") has its code
; and its data in segments of their own, up to 64 KB each: the TEXT (the header, the import table and the code, at
; offset 0 of the code segment, CS) and then the DATA, which starts the data segment (DS = ES = SS) at offset 0: its
; constants and variables, then the bss and the stack. text_size is the code segment's size; the other sizes add up
; to the data segment's. The import table is in the code segment, read through CS ("call far [cs:pointer]").

        section .text

PEX_MAGIC           equ 0x5845507F      ; the file's first four bytes: 7Fh "PEX" (as a little-endian dword)
PEX_VERSION         equ 1               ; a program with no imports
PEX_VERSION_SHARED  equ 2               ; a program with an import table, or a library
PEX_FLAG_LIBRARY    equ 0x01            ; version 2: the file is a library, which is loaded for programs, not run
PEX_FLAG_SPLIT      equ 0x02            ; a program of two segments: its code in one, its data and stack in another
PEX_FLAGS_KNOWN     equ PEX_FLAG_LIBRARY | PEX_FLAG_SPLIT   ; a loader refuses a file with any other flag set
PEX_LIBNAME_SIZE    equ 14              ; a library's name in an import record, zero-padded ("libc.so")
PEX_FAR_SIZE        equ 4               ; a far pointer: offset, then selector

; The header, at the start of the file (and, once loaded, at the start of the program's segment).
struc pex_header_t
    .magic        resd 1                ; PEX_MAGIC
    .version      resb 1                ; PEX_VERSION or PEX_VERSION_SHARED
    .flags        resb 1                ; 0, or PEX_FLAG_LIBRARY
    .header_size  resw 1                ; pex_header_t_size: a later version may grow the header
    .entry        resw 1                ; where the program starts: an offset in its text (a library: 0)
    .text_size    resw 1                ; the bytes of text, the header included
    .data_size    resw 1                ; the bytes of data, which follow the text in the file
    .bss_size     resw 1                ; the bytes of bss, which follow the data in memory (zeroed by the loader)
    .stack_size   resw 1                ; the bytes of stack, above the bss (the arguments are put there too)
    .imports_size resw 1                ; version 2: the bytes of the import table, straight after the header
    .exports      resw 1                ; a library: where its export table is, in its text
    .data_sel     resw 1                ; a library with instance data: 0 in the file; once loaded, its selector
    .reserved     resb 8                ; zero
endstruc

; One library's record in an import table; PEX_FAR_SIZE bytes per entry point follow it.
struc pex_import_t
    .name         resb PEX_LIBNAME_SIZE ; the library's file in /lib, zero-padded (at least one zero)
    .count        resw 1                ; how many far pointers follow
endstruc
