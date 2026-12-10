# Programs: the perdiaOS executable format and how a program runs

Decided 2026-12-07: perdiaOS has an executable format of its own, in the spirit of UNIX's a.out: a small header, then
the program's text and data, nothing to link or relocate. Version 1 is for a 16-bit program that lives in one 64 KB
segment, with its code, data, bss and stack together (CS = DS = ES = SS), loaded in real mode by `execve`
(`kernel/syscall/sys_exec.inc`). The header is laid out so that a protected-mode loader (step 8) can load the same
files: it says how big each part is, so a loader can give the program a segment (an LDT descriptor) of just that
size, and the flags byte leaves room for a later kind of file with code and data in segments of their own.

## The file
| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 4 | magic | 7Fh "PEX" (`PEX_MAGIC`, 5845507Fh read as a little-endian dword) |
| 4 | 1 | version | 1, or 2 for a file with an import table, or a library |
| 5 | 1 | flags | 0 for a program; 1 (`PEX_FLAG_LIBRARY`, version 2) for a library; 2 (`PEX_FLAG_SPLIT`) for a program of two segments (below, "Two segments"). A loader refuses a file with a flag it does not know, and does not run a library |
| 6 | 2 | header_size | 32: a later version may make the header longer |
| 8 | 2 | entry | where the program starts: an offset in the text |
| 10 | 2 | text_size | the bytes of TEXT, the header included: code and constants |
| 12 | 2 | data_size | the bytes of DATA (variables with a starting value), straight after the text in the file |
| 14 | 2 | bss_size | the bytes of BSS (variables that start at zero): not in the file, zeroed by the loader |
| 16 | 2 | stack_size | the bytes of stack the program wants, above the bss; the arguments are put there too |
| 18 | 2 | imports_size | version 2: the bytes of the import table, which follows the header (zero in version 1, where these bytes were reserved) |
| 20 | 2 | exports | a library: where its export table is, in its text |
| 22 | 2 | data_sel | a library with instance data: 0 in the file; once loaded, the selector of each process's copy, written by the kernel (docs/LIBRARIES.md) |
| 24 | 8 | reserved | zero |

The file is the header, the rest of the text, and the data: `text_size + data_size` bytes. The structure is
`pex_header_t` in `kernel/syscall/exec_format.inc`, shared by the kernel and by programs.

## Version 2: imports and libraries
Decided 2026-12-07: a program may use SHARED LIBRARIES (docs/LIBRARIES.md, which has the loader and the calling
convention). Its file is of version 2, and an IMPORT TABLE of `imports_size` bytes follows the header (and so is in
the text, at offset 32 once loaded). The table is a list of records, one per library (a library may have several):

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 14 | name | the library's file in /lib ("libc.so"), zero-padded: at least one zero |
| 14 | 2 | count | how many far pointers follow |
| 16 | 4 each | far pointers | in the file: the entry point's ordinal (from 1) and 0; once loaded: its offset and the library's selector |

A LIBRARY is a version-2 file with the library flag: header and text, then the first values of its INSTANCE DATA
(`data_size` bytes, and `bss_size` more that start at zero: each importing process gets a copy of its own, decided
2026-12-10; docs/LIBRARIES.md, "Instance data"; `stack_size` and `entry` are 0); a library that uses other libraries has an import table of its own after the
header, of the same records, which the loader fills when it loads the library (docs/LIBRARIES.md, "A library's
imports"). Its EXPORT TABLE, at `exports` in its text, is a word (how many entry points)
and then one word per entry point, its offset, in ordinal order. The structures are `pex_header_t` and
`pex_import_t` in `kernel/syscall/exec_format.inc`.

## In memory
The file is loaded at offset 0 of the program's segment, header and all, so the addresses NASM gave the program
(`org 0`) are right without relocation:

    0                       the header (32 bytes), then the code and constants        text_size
    text_size               the data                                                  data_size
    text_size + data_size   the bss, zeroed                                           bss_size
    ...                     the stack, zeroed; it starts at the top and grows down    stack_size
    top                     text + data + bss + stack, rounded up to even: at most FFF0h

Since step 10 each program runs in a process of its own, reached through its own local descriptor table: code is
selector 07h, data and stack 0Fh, both based at the image, with the image's size as their limit. Decided
2026-12-10: the image is in a **memory block** of just its size (in units of 256 bytes: docs/PROCESSES.md,
"Memory"), after the instance data of the libraries it imports, no longer in a 64 KB slot of its own; so the
header's sizes are all a program is given, and /bin/true takes 3.25 KB. A program that needs more while it runs
asks with **brk** (45): the segment grows above the stack (a heap from `top`), the new bytes zeroed, and shrinks
back no lower than `top`. No header field was added: the sizes the header has always had say what the program
needs, and every executable built before loads unchanged. (Decided 2026-12-07, until step 10: one program at a
time, at 2000:0000.)

**There is no memory protection in real mode.** A segment register reaches all of the first megabyte, so a program
can read or write the kernel, the interrupt vectors or another program. The kernel only ever reaches a program's
memory through `copy_from_user` and `copy_to_user`, with the caller's segment (`syscall_user_ds`), so protected
mode (step 8) has one place to check pointers, and the 286's segment limits will keep programs out of the kernel.

## Two segments
Decided 2026-12-10 (0.65.0): a program may have its code and its data in **two segments**, up to 64 KB each, when one
is too small for both (the window server: docs/GUI.md, "Its memory"). Its header has the flag 2 (`PEX_FLAG_SPLIT`)
and the same fields, read so:

    code segment (CS = 07h)   the header, the import table, the code                 text_size
    data segment (0Fh)        the constants and the data, from offset 0              data_size
                              the bss, zeroed                                        bss_size
                              the stack, up to the top                               stack_size

The file is the text and then the data, as before; in the process's block the code comes first (after the libraries'
instance data) and the data segment straight after it. `text_size` is the code segment's size and its limit;
`data_size + bss_size + stack_size` (at most FFF0h) the data segment's, which brk grows as it grows a program of
one segment. The loader writes the text through the code descriptor made a data segment for the while (a code
segment cannot be written), then makes it a code segment again; fork copies both; nothing else in the kernel
changes, and a program's selectors are the same. The cost: `proc_t.text` (a word per process) and about 170 bytes of
the kernel's code.

A program asks for it by defining `PROGRAM_SPLIT` before including `user/libc/crt0_shared.inc`, which puts
`.rodata`, `.data` and `.bss` at offset 0 of the data segment (NASM's `vstart=0`), a zero word first (so a
null pointer reads 0, as in C, and no object has the address 0), and aligns the text's end to 16 bytes. What it
must keep: everything read through DS, ES or SS is in `.rodata`, `.data` or `.bss`, never in `.text`; the import
table is in the code segment, so the import stubs call through CS (`call far [cs:import_puts]`, one byte more each);
`alignb` in `.bss` may not ask for more than 2. A 286 pays nothing at run time for it: CS and DS are loaded once,
as before, and only the import stubs change.

**No signal handlers yet.** A handler's frame runs a few bytes of the kernel's code on the program's stack, through
the code selector (kernel/syscall/sig_deliver.inc), which in a program of two segments covers the code alone: so
signal and sigaction refuse a handler with -EINVAL there (SIG_DFL and SIG_IGN are taken; TECH_DEBT.md TD-504). The
window server has no handlers. `/bin/splittest` (the tests' image; the `exec.split` test) is a program of two
segments larger than 64 KB that checks its limits, fork, brk and the refused handler.

## How a program starts
`execve(path, argv, envp)` copies the argument and environment strings into the kernel, opens the file, checks
the header (magic, version, flags, header size, an entry inside the text, sizes that add up to at most FFF0h),
makes the process's block the image's size (-ENOMEM, the caller unchanged, when there is no room), reads the text
and data to offset 0 of the image, zeroes the bss and the stack, and lays out the stack as Linux does:

    SP ->   argc
            argv[0] ... argv[argc - 1], 0      addresses of the strings, in the program's segment
            envp[0] ... , 0
            the strings themselves, up to the top

It starts the program at its entry with CS = 07h and DS = ES = SS = 0Fh, the interrupt flag set and the other registers
zero. The arguments, their pointers and the kernel's start-up frame must fit in `stack_size`, or `execve` gives
`-E2BIG` (also for more than 32 strings, or more than 512 bytes of them). A file that is not a program gives
`-ENOEXEC`; a directory or a device `-EACCES` (FAT keeps no execute permission: the header decides). Before the
image is read, execve links a version-2 program's imports: a missing library gives `-ELIBACC`, a file in /lib that is
not a library `-ELIBBAD`, an ordinal the library does not have `-ENOEXEC`, more than LIB_MAX libraries `-ELIBMAX`.

## Writing a program
A program is `user/bin/<name>.asm`, a flat NASM binary that CMake builds into `build/bin/<name>` and puts on the
floppy as `/bin/<name>`. It includes `user/libc/crt0.inc` first (the header, the sections and `_start`) and
`user/libc/libc.inc` last (the library, with `strerror` and `complain` for error messages, and the labels that end .data and .bss, which the header measures):

    %include "user/libc/crt0.inc"
            section .text
    ; main: ...
    ;   in:  CX = argc, SI = argv, DX = envp
    ;   out: AX = the exit status
    main:   ...
    %include "user/libc/libc.inc"

`_start` calls `main` and then `_exit` with its result. A program wanting more or less than 1024 bytes of stack
defines `PROGRAM_STACK` before including crt0.inc.

A program that uses the shared C library includes `user/libc/crt0_shared.inc` first and `user/libc/libc_shared.inc`
last instead, and names what it calls (docs/LIBRARIES.md):

    %include "user/libc/crt0_shared.inc"
            IMPORT_LIBC puts, put_newline, complain
    ...
    %include "user/libc/libc_shared.inc"

A program may also be written in C (docs/C.md): `user/bin/<name>.c`, compiled with Open Watcom and made into the same
format by `tools/mkpex.py`.

## Processes
The shell runs a program as a UNIX shell does: `fork`, then `execve` in the child, then `wait4` in the parent
(`user/sh/exec.inc`); with "&" it does not wait. Each program is a process with a memory block, an LDT and a kernel
stack of its own, and the scheduler shares the CPU between them. docs/PROCESSES.md has the calls (`fork`, `vfork`, `exit`,
`wait4`, `kill`, `signal`, ...). `wait4` gives the status as Linux encodes it: the exit code times 256, or the
number of the signal that ended the program. The shell keeps it for `$?`: 127 when the command is not found, 126
when the file cannot be run, 128 + n after signal n.
