; user/libc/crt0.inc: the start of every program: its executable header, its sections, and _start.
;
; Job: a program (user/bin/<name>.asm) includes this file first. It is a flat binary (nasm -f bin) laid out as
; perdiaOS's executable format wants (kernel/syscall/exec_format.inc; docs/EXECUTABLE.md): the 32-byte header at
; offset 0, then the program's code (.text) and constants (.rodata), which together are its TEXT, then its DATA
; (.data). Its .bss (zeroed by the loader, not in the file) and its stack follow in memory. The header's sizes are
; worked out by NASM, nothing is counted by hand: the text ends where .data starts (section..data.start), and the
; data and bss sizes are the distances between labels this file puts at the start of .data and .bss and labels
; user/libc/libc.inc puts at their ends. So a program includes this file first and user/libc/libc.inc last.
;
; The file must hold every byte the header counts as text and data. NASM writes the padding before an aligned
; section only when something follows it in the file, so .data is never left empty (it always holds environ), and
; .bss is not aligned (align=1): an even .bss start would add a byte after the data that the file does not hold.
; Words in .bss may then sit at odd addresses, which an x86 reads correctly (an 8086 a little more slowly).
;
; The kernel starts the program at _start, with SP at argc and the argument and environment lists above it, as
; Linux does. _start hands them to the program's main in registers, and main's result becomes the exit status:
;   main:  in:  CX = argc, SI = argv (the address of its list of string addresses, ending with 0), DX = envp
;          out: AX = the exit status (0 means success)
; A program that wants a stack other than PROGRAM_STACK bytes defines PROGRAM_STACK before including this file. A
; program with a table of its own between its constants and its data (the shell's commands, .cmdtab: user/sh/sh.inc)
; defines PROGRAM_CMDTAB: the section then counts as text.

        cpu 8086
        bits 16

%ifndef PROGRAM_STACK
%define PROGRAM_STACK 1024
%endif

        section .text   start=0
        section .rodata follows=.text
%ifdef PROGRAM_CMDTAB
        section .cmdtab follows=.rodata align=2
        section .data   follows=.cmdtab align=2
%else
        section .data   follows=.rodata align=2
%endif
        section .bss    follows=.data   align=1 nobits

%include "kernel/syscall/errno.inc"
%include "kernel/syscall/calls.inc"
%include "kernel/syscall/exec_format.inc"

        section .text
        istruc pex_header_t
            at pex_header_t.magic,       dd PEX_MAGIC
            at pex_header_t.version,     db PEX_VERSION
            at pex_header_t.flags,       db 0
            at pex_header_t.header_size, dw pex_header_t_size
            at pex_header_t.entry,       dw _start
            at pex_header_t.text_size,   dw section..data.start
            at pex_header_t.data_size,   dw pex_data_end - pex_data_start
            at pex_header_t.bss_size,    dw pex_bss_end - pex_bss_start
            at pex_header_t.stack_size,  dw PROGRAM_STACK
        iend

; _start: where a program starts (the header's entry): call main with the arguments, then exit with its result.
; Does not return.
;   in:  SS:SP = argc, above it argv's string addresses and a 0, then envp's and a 0; CS = DS = ES = SS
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
        call _exit

        section .data
pex_data_start:
environ             dw 0                ; envp, as C's environ: so .data is never empty (see above)

        section .bss
pex_bss_start:
