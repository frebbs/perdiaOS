# C: writing perdiaOS programs in C

Decided 2026-12-10 (PLAN.md, "The language"): the kernel, the boot code, the drivers and the window server stay in
NASM; new user programs and libraries may be written in C, compiled with **Open Watcom v2** for the 286. The first C
code after the pilot is step 11's installer (libpfs, mkfs, fdisk, install), after which C is judged on code size,
the time to write it and the bugs found. Watcom's own C library is not used: it is DOS's (or OS/2's), and a
perdiaOS program reaches the kernel only through `int 80h` and the shared libraries in /lib.

The pilot is `/bin/chello` (`user/bin/chello.c`; on build/perdia_tests.img only, with the other programs for the tests). `/bin/hello` stays the assembly program it was: a dozen tests
run it, and it is the one the sizes below are measured against.

## How a C program is built
Each `user/bin/<name>.c` is a program; `cmake/c.cmake` (included by CMakeLists.txt) builds it in four steps:

1. **wcc** compiles each source file into an OMF object file (`build/c/<name>/<file>.o`).
2. **`tools/mkpex.py start`** reads the objects and writes the NASM source of the program's FIRST object
   (`build/c/<name>/start.asm`, assembled with `nasm -f obj`): the 32 bytes the header will take, zeros for now,
   and straight after them the import table (below). It also declares the program's segments in the order the image
   must have them, since the linker places segments in the order it first meets them.
3. **wlink** links `start.o`, the start-up `user/crt/crt0.asm`, the program's objects and the helper library
   `build/crt/crt.lib` (`user/crt/`) into a raw binary of the program's segment, and writes a map:
   `format raw bin`, `option offset=0, start=_start, map`. (Its warning 1014, "stack segment not found", is turned
   off: the stack is the header's, not a segment of the image.)
4. **`tools/mkpex.py pex`** reads the map, fills in the header (`docs/EXECUTABLE.md`) and writes `build/bin/<name>`,
   which goes on the floppy as `/bin/<name>` as an assembly program does.

execve loads it as it loads any program: nothing in the kernel knows the program was C.

The build finds Open Watcom in `$WATCOM`, else `/opt/watcom` (`binl64/wcc`, `wlink`, `wlib`), and stops at
`cmake` time with a message saying so when it is not there.

## The model: one segment
A program lives in one 64 KB segment with CS = DS = ES = SS, as an assembly program does. wcc's **small model**
(`-ms`) puts code in the segment `_TEXT` and everything else in the group `DGROUP` (`CONST`, `CONST2`, `_DATA`,
`_BSS`), and expects DS = SS = DGROUP. crt0 and mkpex's object put `_TEXT` in DGROUP too, first, at offset 0: code
and data then have one set of offsets, so a pointer to a function and a pointer to data are both offsets from the
start of the file, and the file is loaded at offset 0 of the segment without relocation (Watcom's DOS ".COM" tiny
model is the same idea at offset 100h). In the image:

| Segments | Part of the PEX | What |
|---|---|---|
| (mkpex's object) | text | the header (32 bytes), then the import table |
| `_TEXT` | text | crt0's `_start`, then the program's code, then the helpers' |
| `CONST`, `CONST2` | text | string literals and constant tables (word-aligned) |
| `_DATA` | data | variables with a starting value, crt0's `environ` |
| `_BSS` | bss | variables that start at zero: not in the file |
| (none) | stack | `stack_size` bytes above the bss, the header's |

mkpex takes the sizes from the map: **text** is everything before `_DATA`, **data** runs to `_BSS`, **bss** to
DGROUP's end; wlink's raw image stops before the bss, and mkpex checks that it holds exactly text and data. The
loader zeroes the bss and the stack, so crt0 has nothing to clear. The stack is 2048 bytes unless the program asks
otherwise (`perdia_c_program(... STACK n)`): C keeps its local variables there (printf takes about 200 bytes).
Text, data, bss and stack together are at most FFF0h bytes, which mkpex checks.

## The compiler's flags
`wcc -zq -2 -ms -s -zl -zls -os -w4 -we -d0 -x`, with `-i=user/include -i=build/include`:

| Flag | Why |
|---|---|
| `-2` | 286 instructions: ENTER and LEAVE, PUSH of a constant, shifts by a constant. The system needs a 286 (PLAN.md), and they make the code smaller |
| `-ms` | the small model above: near code, near data, SS = DS |
| `-s` | no stack checking: it would call `__STK`, a routine of Watcom's own library, at every function's start. A stack that overflows runs into the bss unseen, as an assembly program's does |
| `-zl -zls` | no reference to Watcom's library or to its start-up (`_cstart_`, `__fltused`) in the objects: nothing of DOS is linked, and a call to something missing is a link error |
| `-os` | optimise for size |
| `-w4 -we` | every warning, and a warning fails the build, as NASM's `-w+error` does |
| `-d0` | no debugging information |
| `-x` | Watcom's own headers (its `h/`) are never read: only `user/include` and the headers made in `build/include` |

C is written as Watcom accepts it by default: C89 with its extensions (`#pragma aux`, `__far`).

## The start-up
`user/crt/crt0.asm` (`_start`, the header's entry) does what `user/libc/crt0.inc` does for an assembly program:
execve leaves SP at argc, then argv's string addresses and a 0, then envp's and a 0 (docs/EXECUTABLE.md). Watcom's
convention passes a function's first arguments in AX, DX, BX, CX, so `_start` calls `main_` (wcc's name for
`main`) with AX = argc, DX = argv, BX = envp, keeps envp in `environ`, and makes the exit call with main's
result: `return 43;` from main is an exit status of 43.

## Calling conventions
**C to the kernel** (`user/include/sys.h`): each system call is a `#pragma aux` that tells wcc which registers take
the arguments and the result and writes the call's instructions in place, with no routine called:

    int write(int fd, const void *buf, unsigned count);
    #pragma aux write = SYS_CALL(SYS_write) parm [bx] [cx] [dx] value [ax] modify exact [ax];

`SYS_CALL(n)` is the bytes of "mov ax, n" and "int 80h" (B8h n 00h CDh 80h; Watcom's pragma strings cannot take a
macro's value, its byte lists can; every call number is below 256). The result is the kernel's: 0 or more, or
`-errno`; there is no errno variable. The call numbers and constants (`SYS_*`, `O_*`, `S_IF*`, `E*`) are made
from the kernel's own `calls.inc` and `errno.inc` by `tools/inc2h.py` (`build/include/perdia_calls.h`,
`perdia_errno.h`), so they cannot drift. The pilot declares read, write, open, close, ioctl, getdents, stat, fstat,
fork, execve, waitpid (wait4 with no rusage: its status is 4 bytes, a `long`), getpid and _exit. The kernel has no
lseek or brk yet.

**C to an assembly library** (`user/include/libc_so.h`): a routine of /lib/libc.so is a `#pragma aux` whose code
is the far call through the routine's import pointer, its registers as `parm` and `value`:

    extern libc_entry_t import_puts;
    int libc_puts(const char *s);
    #pragma aux libc_puts = "call dword ptr import_puts" "sbb ax, ax" parm [si] value [ax] modify exact [ax];

`modify exact` lists only the result's registers, since a library routine keeps every other (docs/CONVENTIONS.md).
C cannot see CF, so a routine that reports an error in CF is followed by `sbb ax, ax`: AX is -1 when CF was set, 0
when not. The library runs on the program's stack with its DS, as it does for an assembly program.
`user/include/gfx.h` and `ui.h` declare every entry point of libgfx and libui this way; `user/include/win.h` is libwin's header, whose pragmas give 0 or -errno with `sbb dx, dx`, `and ax, dx` and `neg ax`. A routine that reports 0 or an
errno in AX and CF is written with the idiom `sbb cx, cx` then `and ax, cx` (0 when CF was clear, the error when set); a
routine that returns several registers (`ui_next_event`) stores them into a `ui_event_t` from inside the pragma.
Open Watcom reserves `near` and `far` as keywords, so no function can be named or called `near`.

**The import table is made from the objects.** Every external symbol `_import_<routine>` in a program's objects
(wcc writes C's `import_puts` as `_import_puts`) is one import: `mkpex.py start` reads the objects' EXTDEF
records, finds each routine's ordinal in the libraries' lists (`user/libc/exports.inc`, and libgfx's, libwin's and
libui's: `PERDIA_C_EXPORTS` in cmake/c.cmake) and writes one record per library, the far pointers in the order of
the routines' names, each holding its ordinal until execve links it (docs/LIBRARIES.md). A program that imports
nothing is a version-1 file. To call another library's routine, declare its pointer and its pragma as
`libc_so.h` does; nothing is listed anywhere else. A routine name found in two libraries' lists is refused.

**Assembly to C**: wcc's default convention passes the first four word arguments in AX, DX, BX, CX (a long in DX:AX
or CX:BX), the rest on the stack, the callee removing them; the result is in AX (a long in DX:AX); a function may change AX and the registers its
arguments came in, and keeps every other (SI, DI, BP and DS always, BX and CX when they carried no argument), so an assembly
caller saves its argument registers first. A function with "..." takes all its arguments on the stack, the caller
removing them (`user/include/stdarg.h`). The C name `f` is `f_` in assembly, a variable `v` is `_v`.

## The helpers
Watcom's library is not linked, so what wcc's code and the pilot need is in `user/crt/`, built into `crt.lib`
(wlink takes only the objects a program uses):

| File | Gives | Bytes of code |
|---|---|---|
| `crt0.asm` | `_start`, `environ` | 30 |
| `i4.asm` | `__U4M`, `__I4M`, `__U4D`, `__I4D`: what wcc calls for `*`, `/` and `%` on longs (DX:AX and CX:BX; a 16-bit divisor takes two DIVs, a wider one 32 steps of shift and subtract; a zero divisor raises the 286's divide error, SIGFPE) | 148 |
| `string.c` | strlen, strcmp, strncmp, strcpy, memcpy, memset, memcmp (`user/include/string.h`), one object: a program that calls one carries all seven | 210 |
| `printf.c` | printf, dprintf, snprintf, vdprintf, vsnprintf, ultoa (`user/include/stdio.h`): %d %i %u %x %X %c %s %%, "l" for longs, a width, "-" and "0"; a descriptor's output goes out in pieces of 64 bytes | 655 |
| `stdio.c` | fprintf, fputs, fputc, puts, putchar: a "stream" is a descriptor, `stdout` 1 and `stderr` 2 (no `FILE`) | |
| `malloc.c` | malloc, calloc, realloc, free (`user/include/stdlib.h`): see "The heap" | |
| `errno.c` | `errno`, `perdia_errno(result)` (a call's -errno into errno, -1 given) and `strerror` (`user/include/errno.h`) | |
| `exit.c` | exit, abs | |
| `memmove.asm` | memmove with REP MOVSB, backwards when the places overlap that way; an object of its own, so only its callers carry it | |
| `lseek.c` | lseek with a 32-bit offset and position (see "System calls") | |

32-bit arithmetic is checked by exec.c_hello: a 32-bit value divided by 16-bit and 17-bit divisors, signed and
unsigned, and a product past 2^32. Long shifts are made inline by wcc; nothing calls Watcom's 64-bit helpers.

## The heap
Decided 2026-12-10 (TD-360): `malloc`, `calloc`, `realloc` and `free` (user/crt/malloc.c) take memory from the program's
break (kernel/syscall/sys_brk.inc): the bytes above the stack, which grow in steps of at least 1 KB as the program asks, up
to the 64 KB (FFF0h) a segment may have in all. The allocator is the classic first-fit ring of free blocks in address
order, 4 bytes of header a block, blocks 4-byte aligned, neighbours joined when a block is freed. A request that cannot be
met gives 0 and sets `errno` to ENOMEM; memory is not given back to the kernel. There is no floating point: a `float` would
need Watcom's library, and the 287's code (`-fpi87`) behind `fp_has_fpu` is not built.
Test: `c.runtime` (/bin/cmem).

## System calls
user/include/sys.h: each call is a `#pragma aux` of byte code, `SYS_CALL(n)` for a number below 256 and `SYS_CALL16(n)` for
one of 256 or more (tools/inc2h.py writes `NAME_LO` and `NAME_HI` for each `SYS_` number). The structures of calls.inc
(`stat_t`, `dirent_t`, `utsname_t`, `sysinfo_t`, `termios_t`, ...) are made by inc2h.py from the `struc` blocks, packed, with a
size check that stops the compile when the sum of the fields is not what the kernel's own `struc` says. A call with a
32-bit argument takes its two words as two parameters (`lseek_words`: high in DX, low in CX, as the kernel reads them)
and a routine of the helper library cuts the long (`lseek`): Open Watcom's register pair for a long, "parm [dx cx]",
puts the low word in the first register named, whichever way round the pair is written, so a pair cannot be used for a
kernel that reads DX:CX.

`build/include/perdia_win.h` (from `kernel/syscall/win_format.inc`) sits beside `perdia_calls.h`: the window server's
request and event formats. For a `struc` field, `tools/inc2h.py` writes `NAME_size` for the structure and an
`offsetof` for `NAME.field`.

## Sizes
Measured 2026-12-10, files as they are on the floppy:

| Program | Bytes |
|---|---|
| `/bin/hello` (assembly, imports puts, put_newline, put_udec32 from libc.so) | 200 |
| the same program in C, calling those three through `libc_so.h` | 216 |
| the same program in C with printf | 1,412 |
| `/bin/chello` (printf, three libc.so routines, 32-bit arithmetic) | 1,952 |
| `/apps/bin/mines` (Minesweeper, printf included) | 9 458 |
| `/apps/bin/solitaire` (Klondike, printf included) | 13 520 |
| `/apps/bin/notes` (the windowed editor, libtext included) | 16 962 |
| `/apps/bin/paint` (the picture editor; stack 3 072 in cmake/c.cmake, as the editor) | 15 200 |
| `/bin/desk` (the desktop's taskbar, menu and icons; code 10 KB, 24 KB of the segment with its bss, stack 2 048) | 10 868 |
| `/apps/bin/cuitest` (the header test; the apps-tests image only) | 2 772 |

C costs little over assembly when it calls the shared library; printf brings its 650 bytes and the long division.

## Static libraries, and a program of several files
Decided 2026-12-10 (step 11e): **code several C programs share is a static library** built as `crt.lib` is, from
which wlink takes only the objects a program calls: `libpfs` (user/libpfs/, header user/include/libpfs.h; docs/INSTALL.md)
for fdisk, mkfs, fsck and install (`PERDIA_LIBPFS_PROGRAMS` in cmake/c.cmake; `perdia_c_program(... LIBRARIES lib)`).
Each program carries its copy, a few KB on the disk; a shared library in C would keep one in memory (TD-361). A program
longer than a file's 800 lines has its other files in `user/<name>/`, linked with `user/bin/<name>.c` (/bin/fsck:
user/fsck/tree.c, and user/fsck/fsck.h for what the two share). sys.h has `mount`, `umount` and `time` too (step 11e).

`libgame` (user/libgame/, header user/include/game.h; `PERDIA_LIBGAME_PROGRAMS` in cmake/c.cmake) is the second static
library, for games (/apps/bin/mines, stack and solitaire use it; `PERDIA_LIBGAME_PROGRAMS` is `mines solitaire`). `game_counter`
takes a long, for a score of six figures. `perdia_c_program` takes an `IMPORTING` argument for a static library whose
objects import a shared library: `mkpex.py start` reads the imports of every object the linker took, so the library's
imports are named there. An import of an object that is not linked costs 4 bytes of the import table, nothing more.
libgame also holds the card library (cards.c, header user/include/cards.h), used by solitaire (docs/LIBRARIES.md).
/bin/solitaire is a program of several files: user/bin/solitaire.c with user/solitaire/rules.c and table.c (the
header they share is user/solitaire/solitaire.h).

`libtui` (user/libtui/, header user/include/tui.h) and `libtext` (user/libtext/, header user/include/textbuf.h) are the
third and fourth, for the text editor: `PERDIA_LIBTUI_PROGRAMS` (edit) links both. Like libpfs they are built by
cmake/c.cmake's `perdia_c_library` (libgame is built by hand: the objects' names its IMPORTING list needs are simpler
to give there). /bin/edit's stack is 3 072 bytes; the program is 20 KB on the disk (`ls -l build/bin/edit`).
libtext also holds syntax.c (header user/include/syntax.h), used by edit and notes. `PERDIA_LIBTEXT_PROGRAMS` (notes)
links libtext alone. /apps/bin/notes is a program of several files: user/bin/notes.c and user/notes/ (view.c, bar.c and
the header notes.h); it is 17 KB on the disk (`ls -l build/bin/notes`).

| Program (step 11e) | Bytes |
|---|---|
| `/bin/fdisk` | 5 452 |
| `/bin/mkfs` | 5 600 |
| `/bin/fsck` | 13 890 |
| `/bin/install` | 8 692 |

## Limits
- No floating point: `float` and `double` would need Watcom's floating-point library (or its 8087 code with an
  emulator's fixups); neither is linked, so such a program does not link.
- No `long long` (no 64-bit helpers), no `FILE` streams (a "stream" is a descriptor: stdio.h), no `setjmp`. An int is
  16 bits; pointers are near, within the program's segment.
- Constants (string literals) are in the text but writable: one segment holds everything, as in an assembly program.
- A shared library cannot yet be written in C (TD-361).
- A C signal handler works (libtui's `on_signal` for SIGWINCH, SIGTERM and SIGHUP); a program of two segments still has none (TD-504).
- C programs have run on QEMU only (TD-363).

## Tests
`c.runtime` runs /bin/cmem (the heap, errno, fprintf to descriptor 2, lseek, stat_t, SYS_CALL16). `exec.c_hello` runs /bin/chello in QEMU: its arguments, the call into libc.so, the 32-bit arithmetic and its exit
status (`echo $?`). `repo.c_pex` (`tests/c_pex_test.py`) builds `tests/c/pextest.c` as a program is built and
checks every field of its header, and its import table, against the linker's map read on its own.
`c.ui_headers` (/apps/bin/cuitest, on the apps-tests image) calls libgfx and libui through gfx.h and ui.h.
`repo.asm_conventions` checks that each C file opens with its job comment, `repo.sizes` its length.
