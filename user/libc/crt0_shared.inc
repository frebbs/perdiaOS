; user/libc/crt0_shared.inc: the start of a program that uses the shared C library, /lib/libc.so.
;
; Job: what user/libc/crt0.inc is for a program that carries its own copy of the C library, this file is for one
; that imports it (docs/LIBRARIES.md). A program includes this file first and user/libc/libc_shared.inc last, and
; names the library routines it calls with IMPORT_LIBC (and those of other libraries with IMPORT_FROM, after including
; their list of entry points):
;       %include "user/libc/crt0_shared.inc"
;               IMPORT_LIBC puts, put_newline, complain
;       %include "user/libgfx/exports.inc"
;               IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_fill, gfx_flush
;       ...
;       %include "user/libc/libc_shared.inc"
; The file it makes is of version 2 of perdiaOS's executable format (kernel/syscall/exec_format.inc): the 32-byte
; header, then the IMPORT TABLE (section .imports), then the text, the constants and the data, as in version 1.
; IMPORT_LIBC (IMPORT_FROM) adds to the table a record (the library's name, how many routines) and a far pointer per routine,
; which holds the routine's ordinal (user/libc/exports.inc) until execve writes the routine's address over it:
; its offset in the library and the library's selector. For each routine it also makes a STUB of the routine's own
; name in the program's text, "call far [pointer]" then "ret", so the program calls "call puts" as it would with
; the static library, and the registers and CF come back as the routine left them. The library runs on the
; program's stack, with the program's DS and ES, so it works on the program's buffers directly.
;
; _start is as crt0.inc's, but it ends the process with the exit system call itself, so a program that imports
; nothing still runs.
;
; A PROGRAM OF TWO SEGMENTS (decided 2026-12-10; docs/EXECUTABLE.md, "Two segments") defines PROGRAM_SPLIT before
; including this file: its code (the header, the import table and .text) is the code segment, up to 64 KB, and its
; constants, data, bss and stack (.rodata, .data, .bss) a data segment of their own, up to 64 KB more, from offset 0
; (vstart=0). Everything a program reads with DS, ES or SS must then be in .rodata, .data or .bss, never in .text; the
; import table is in the code segment, so the stubs call through CS ("call far [cs:import_puts]": one byte more each).
; The code cannot be read through DS, nor run from the stack: such a program has no signal handlers (sigaction and
; signal give EINVAL), the kernel's handler frames running on the stack.

        cpu 8086
        bits 16

%ifndef PROGRAM_STACK
%define PROGRAM_STACK 1024
%endif

%ifdef PROGRAM_SPLIT                    ; a program of two segments (below): the data segment starts at .rodata
        section .header  start=0
        section .imports follows=.header
        section .text    follows=.imports
        section .rodata  follows=.text   align=16 vstart=0
        section .data    follows=.rodata align=2 vfollows=.rodata valign=2
        section .bss     follows=.data   align=2 nobits   ; (.data ends even: libc_shared.inc)
        ; valign=2: .data's offset in the segment is aligned as its place in the file is. Without it NASM aligns the
        ; offset to 8 (a .rodata of odd length gave the file 1 byte of padding and the segment 3: every variable was
        ; 2 bytes from where the loader put it; found 2026-12-10, step/edit). .rodata starts both at offset 0 and at
        ; a multiple of 16 in the file, so the same alignment gives the same padding.
  %define PEX_IMPORT_SEGMENT cs:        ; the import table is in the code segment
%else
        section .header  start=0
        section .imports follows=.header
        section .text    follows=.imports
        section .rodata  follows=.text
        section .data    follows=.rodata align=2
        section .bss     follows=.data   align=1 nobits
  %define PEX_IMPORT_SEGMENT
%endif

%include "kernel/syscall/errno.inc"
%include "kernel/syscall/calls.inc"
%include "kernel/syscall/exec_format.inc"
%ifdef PROGRAM_SPLIT
PEX_FLAGS           equ PEX_FLAG_SPLIT
%else
PEX_FLAGS           equ 0
%endif

STDIN               equ 0               ; the standard descriptors (user/libc/stdio.inc names them for the static library)
STDOUT              equ 1
STDERR              equ 2

; The libraries' ordinals, as ORD_<routine>: each library's list (user/libc/exports.inc, user/libgfx/exports.inc,
; user/libwin/exports.inc) is read through this macro; the C library's always, the others by the programs that use
; them, after this file.
%macro EXPORT 2
ORD_%2 equ %1
%endmacro
%include "user/libc/exports.inc"

; IMPORT_FROM library, routine, ...: import routines of a library in /lib (its file's name, as its exports.inc
; defines it: LIBC_NAME, LIBGFX_NAME, LIBWIN_NAME): an import record, a far pointer each (import_<routine>, holding
; its ordinal until execve links it), and a stub of the routine's name that calls through the pointer.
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
%1:     call far [PEX_IMPORT_SEGMENT import_%1]
        ret
  %endrep
%endmacro

; IMPORT_LIBC routine, ...: import routines of /lib/libc.so.
%macro IMPORT_LIBC 1-*
        IMPORT_FROM LIBC_NAME, %{1:-1}
%endmacro

        section .header
        istruc pex_header_t
            at pex_header_t.magic,        dd PEX_MAGIC
            at pex_header_t.version,      db PEX_VERSION_SHARED
            at pex_header_t.flags,        db PEX_FLAGS
            at pex_header_t.header_size,  dw pex_header_t_size
            at pex_header_t.entry,        dw _start
%ifdef PROGRAM_SPLIT
            at pex_header_t.text_size,    dw section..rodata.start      ; (a multiple of 16: .rodata's alignment)
            at pex_header_t.data_size,    dw pex_data_end               ; the constants and the data, from offset 0
            at pex_header_t.bss_size,     dw pex_bss_end - pex_bss_start
%else
            at pex_header_t.text_size,    dw section..data.start
            at pex_header_t.data_size,    dw pex_data_end - pex_data_start
            at pex_header_t.bss_size,     dw pex_bss_end - pex_bss_start
%endif
            at pex_header_t.stack_size,   dw PROGRAM_STACK
            at pex_header_t.imports_size, dw pex_imports_end - pex_imports_start
        iend

        section .imports
pex_imports_start:

        section .text

; _start: where a program starts (the header's entry): call main with the arguments, then exit with its result.
; Does not return.
;   in:  SS:SP = argc, above it argv's string addresses and a 0, then envp's and a 0; DS = ES = SS, and CS the same
;        segment too, but in a program of two segments
_start:
        mov bx, sp
        mov cx, [bx]                    ; argc
        lea si, [bx + 2]                ; argv
        mov dx, cx
        shl dx, 1
        add dx, si
        add dx, 2                       ; envp: past argv's addresses and its 0
        mov [environ], dx
        call main
        mov bx, ax
        mov ax, SYS_exit
        int SYSCALL_VECTOR

%ifdef PROGRAM_SPLIT
        section .rodata
pex_null            dw 0                ; offset 0 of the data segment is no variable's: a null pointer reads 0
%endif

        section .data
pex_data_start:
environ             dw 0                ; envp, as C's environ: so .data is never empty (crt0.inc says why)

        section .bss
pex_bss_start:
