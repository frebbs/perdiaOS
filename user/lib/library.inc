; user/lib/library.inc: the start of every shared library's file: its sections, its header and its entry points.
;
; Job: what user/libc/crt0_shared.inc is for a program, this file is for a library in /lib (docs/LIBRARIES.md). A
; library's .asm file defines LIBRARY_EXPORTS (the file listing its entry points: "EXPORT ordinal, routine" lines,
; read here), includes this file, then its routines, and ends with LIBRARY_END:
;       %define LIBRARY_EXPORTS "user/libgfx/exports.inc"
;       %include "user/lib/library.inc"
;       %include "user/libgfx/gfx.inc"
;               LIBRARY_END
; The file is of version 2 of the executable format with the library flag (kernel/syscall/exec_format.inc): the
; header and the text (code and constants), then the first values of its INSTANCE DATA, if it has any. A program
; reaches a routine with a far call, and the
; routines are written for near calls (RET), so each EXPORT makes a FAR ENTRY, "call routine" then "retf", and a line
; of the EXPORT TABLE (its offset), in ordinal order. DS, ES and SS stay the caller's while a library runs, and its
; constants are read through CS.
;
; INSTANCE DATA (decided 2026-12-10; docs/LIBRARIES.md, "Instance data"): a library's .data and .bss are not shared:
; each process that imports the library has its own copy, a segment of its own whose selector the kernel writes
; into the library's header (pex_header_t.data_sel) when it loads the library. Their labels count from 0 (vstart=0),
; offsets in that segment, and the header gives their sizes (data_size: the first values, in the file after the
; text; bss_size: the bytes that start at zero). A routine reaches them between LIBRARY_DATA and LIBRARY_DATA_END:
;       LIBRARY_DATA                    ; push ds, then DS = this process's copy
;       inc word [counter]
;       LIBRARY_DATA_END                ; pop ds: the caller's again
; (neither changes the flags). Pointers the caller gives stay in ITS segment, so a routine copies through ES or
; the stack, not DS, while it holds its data.
;
; A library may IMPORT other libraries (decided 2026-12-07): it defines LIBRARY_IMPORTS too, a file that includes
; the lists of entry points of the libraries it uses and names what it calls, as a program does:
;       %include "user/libgfx/exports.inc"
;               IMPORT_FROM LIBGFX_NAME, gfx_fill, gfx_text
; Each line adds a record to the library's IMPORT TABLE (which follows its header, as a program's does) and makes a
; stub of each routine's name. The far pointers are in the library's own segment, which DS is not while it runs,
; so a stub reads its pointer through CS: "call far [cs:pointer]". The kernel fills the table once, when the
; library is loaded (kernel/proc/lib.inc, lib_link).

        cpu 8086
        bits 16

        section .header  start=0
        section .imports follows=.header
        section .text   follows=.imports
        section .rodata follows=.text
        section .data   follows=.rodata vstart=0
        section .bss    nobits vfollows=.data

%include "kernel/syscall/errno.inc"
%include "kernel/syscall/calls.inc"
%include "kernel/syscall/exec_format.inc"

        section .data
library_data_start:
        section .bss
library_bss_start:

        section .header
        istruc pex_header_t
            at pex_header_t.magic,        dd PEX_MAGIC
            at pex_header_t.version,      db PEX_VERSION_SHARED
            at pex_header_t.flags,        db PEX_FLAG_LIBRARY
            at pex_header_t.header_size,  dw pex_header_t_size
            at pex_header_t.entry,        dw 0
            at pex_header_t.text_size,    dw library_end
            at pex_header_t.data_size,    dw library_data_end - library_data_start
            at pex_header_t.bss_size,     dw library_bss_end - library_bss_start
            at pex_header_t.imports_size, dw library_imports_end - library_imports_start
            at pex_header_t.exports,      dw library_exports
        iend

        section .imports
library_imports_start:

; The library's own imports: while LIBRARY_IMPORTS is read, EXPORT only names the other libraries' ordinals
; (ORD_<routine>), as it does in a program, and IMPORT_FROM makes the records and the stubs.
%ifdef LIBRARY_IMPORTS
%macro EXPORT 2
ORD_%2 equ %1
%endmacro
%macro IMPORT_FROM 2-*
        section .imports
%%record:
        db %1
        times PEX_LIBNAME_SIZE - ($ - %%record) db 0
        dw %0 - 1
  %rep %0 - 1
    %rotate 1
import_%1: dw ORD_%1, 0
  %endrep
        section .text
  %rotate 1                             ; (back to the first argument: %0 rotations in all)
  %rep %0 - 1
    %rotate 1
%1:     call far [cs:import_%1]
        ret
  %endrep
%endmacro
%include LIBRARY_IMPORTS
%unmacro EXPORT 2
%endif

        section .imports
library_imports_end:

; EXPORT ordinal, routine: the routine's far entry (in .text) and its line in the export table (in .rodata).
%assign library_ordinal 0
%macro EXPORT 2
  %assign library_ordinal library_ordinal + 1
  %if %1 != library_ordinal
    %error "the ordinals must count up from 1"
  %endif
        section .rodata
        dw %%far
        section .text
%%far:  call %2
        retf
%endmacro

        section .rodata
library_exports:
        dw library_export_count
%include LIBRARY_EXPORTS
library_export_count equ library_ordinal

; LIBRARY_DATA, LIBRARY_DATA_END: around the instructions that reach the library's instance data (DS = this process's
; copy, from the selector the kernel wrote into the header), with the caller's DS kept on the stack.
%macro LIBRARY_DATA 0
        push ds
        mov ds, [cs:pex_header_t.data_sel]
%endmacro
%macro LIBRARY_DATA_END 0
        pop ds
%endmacro

; LIBRARY_END: the library's last line: where its text ends (text_size) and its data and bss.
%macro LIBRARY_END 0
        section .rodata
library_end:
        section .data
library_data_end:
        section .bss
library_bss_end:
        section .text
%endmacro
