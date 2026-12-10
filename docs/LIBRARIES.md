# Shared libraries: one copy of the code for every program

Decided 2026-12-07 (docs/APPLICATIONS.md, step 2 of "The order"): perdiaOS has SHARED LIBRARIES in the manner of
OS/2 1.x on the 286. A library is one code segment, loaded once and shared by every program that uses it; a program
reaches it with far calls through a descriptor in its own LDT. The first library is the C library, /lib/libc.so;
most programs in /bin import it instead of carrying a copy.

## The files
A library is a file of perdiaOS's executable format (docs/EXECUTABLE.md), version 2 with the library flag: the
header, an import table if it uses other libraries ("A library's imports"), its text (code and constants), and the
first values of its instance data if it has any ("Instance data"); no stack. Its EXPORT TABLE,
which the header's `exports` field points at, lists its entry points' offsets in ordinal order; an entry point is
named by its ORDINAL, its number from 1. A program of version 2 has an IMPORT TABLE after its header: per library a
record (its name in /lib, how many entry points) followed by a far pointer per entry point, holding the ordinal
until the loader writes the entry point's address over it.

Library files live in /lib (`disk`: built from `user/lib/<name>.asm` into `build/lib/<name>.so`). An ordinal is never
changed or given again to another routine, so a program built against an older library keeps working; the
ordinals of libc are `user/libc/exports.inc`, read both by the library and by programs, so they cannot disagree.

## The calling convention
A program calls a library routine with a far call through the routine's pointer in its import table:

    call far [import_puts]              ; CS:IP of the library's entry point

`crt0_shared.inc`'s IMPORT_LIBC (and IMPORT_FROM, for any library: `IMPORT_FROM LIBGFX_NAME, gfx_fill, ...` after
including the library's `exports.inc`) makes, for each imported routine, a stub of the routine's own name ("call far
[pointer]", then "ret"), so the program says `call puts` as it did with the static library. In the library each
entry point is a far entry (made by `user/lib/library.inc`, which every library's file starts with), "call routine" then "retf", so that the library's routines keep their near calls and
RET among themselves. In a program of two segments the import table is in the code segment and the stubs read it through CS ("call far [cs:pointer]"). Everything else is docs/CONVENTIONS.md's convention: arguments and results in registers,
every other register kept, CF set on an error. **DS, ES and SS stay the caller's**: the library works on the
program's buffers, and on its stack, directly; pointers it is given are offsets in the program's segment, and the
pointers it gives back must be too, which is why the error sentences are printed (`put_strerror`) or copied, never
handed out as an address in the library. The library's own constants are read with a CS: prefix.

## The loader
`execve` (`kernel/syscall/sys_exec.inc`, `exec_link`) reads the import table into the process area, before its point
of no return, and for each record finds the library in the LIBRARY TABLE (`kernel/proc/lib.inc`) or loads it from
/lib; it checks each ordinal against the library's export table and writes the far pointer: the entry's offset
and the library's selector. Errors go back to the caller, whose program still exists:

| Error | When | The shell says |
|---|---|---|
| `ELIBACC` (79) | a library is not in /lib | "sh: nolib: /lib/libnone.so: No such file or directory", status 127 (it reads the import table to name the library, as Linux's loader does) |
| `ELIBBAD` (80) | the file in /lib is not a library, or is damaged | "Accessing a corrupted shared library", 126 |
| `ENOEXEC` (8) | an ordinal the library does not have, a malformed import table (the program's, or a library's own), or a library run as a program | "Exec format error", 126 |
| `ELIBMAX` (86) | LIB_MAX (8) libraries are loaded already | 126 |
| `ENOMEM` (12) | no memory for the library's block, or for the program with its libraries' instance data | 126 |

Once the image is loaded, the process's LDT gets a descriptor per imported library and loses those of the old
program, and the use counts follow.

## Memory, selectors and use counts
- Each library is a memory block of its own (`kernel/proc/mem.inc`, owner MEM_OWNER_LIBS), just its size: its text,
  then its instance data's first values (libc: 2 387 bytes, ten units of 256). Decided 2026-12-10 (TD-131 paid):
  until then all libraries shared one 64 KB slot, filled again from the end of the last library still loaded, and a
  library forgotten between two others left a hole; now a forgotten library's block is simply given back.
- Library n of the table (0 to LIB_MAX - 1, LIB_MAX 8: a bit each in a byte's mask) is LDT entry 2 + n in every
  process: selector 17h for the first, 1Fh, 27h ... 4Fh. The descriptor is a ring-3 code segment, readable: a program can call it and read it, never write it
  (a write faults, #GP, and the program ends with SIGSEGV). A process that does not import a library has a zero
  entry there, so the selector faults.
- Each process has a mask of its libraries (`proc_t.libs`), and each library a count of its importers. execve
  counts the new program's libraries and lets the old one's go, fork counts the parent's once more for the child
  (the child's LDT gets the same entries), and exit lets the process's libraries go. A library whose count falls to
  0 is forgotten and its block given back. Decided 2026-12-07: libraries are freed on their last
  user's exit (not kept for ever), so memory figures go back to what they were once no program uses a library.
- sysinfo's `sharedram` (free's "Shared" line, btop's Libs meter) is the libraries' blocks in KB.

## A library's imports
Decided 2026-12-07 (TD-131's "imports in libraries", paid for libui): a library may import other libraries, as a
program does. Its file has an IMPORT TABLE after its header (the same records: a library's name, a count, a far
pointer per entry point holding its ordinal), and `user/lib/library.inc` writes it from the file the library
names as LIBRARY_IMPORTS (`user/libui/imports.inc`: `IMPORT_FROM LIBGFX_NAME, gfx_fill, ...`), with a stub per
routine as in a program. Two things differ from a program's imports:
- **The far pointers are in the library's own code segment**, not in the caller's data: DS is the calling program's
  while a library runs, so a stub calls through CS: `call far [cs:import_gfx_fill]`. The pointers are written ONCE,
  when the library is loaded (`lib_link`, kernel/proc/lib.inc), into the one copy every process shares: library n
  is LDT entry 2 + n in every process, so a selector written there is right for all of them. (The kernel writes
  through its own window on the library's block; to programs the segment stays read-only.)
- **A process must have the imported libraries too**: a far call from libui to libgfx goes through the process's
  LDT. Each library remembers the libraries it needs (`lib_t.needs`: those it imports, and theirs), and execve
  gives a program that imports a library those as well: their bits in its mask (`proc_t.libs`), their descriptors
  in its LDT, their use counts. A program that imports only libui (/bin/calc) so has libc, libgfx and libwin
  mapped, and they stay loaded for as long as it runs.

The loader links a library's imports as it loads the library, before the importing program's own table is
finished: `lib_load` reads the file, closes it, and `lib_link` finds or loads each library named (`lib_find`, which
may come back for THAT library's imports; the table's LIB_MAX entries bound how deep). A library that names itself
or one that names it back finds it registered already, so a circle ends. A library whose imports fail (a missing
library, an ordinal it has not) fails the execve that wanted it, and is forgotten with the rest.

The cost in the kernel's segment: 184 bytes (26 200 free before, 26 016 after).

## Instance data
Decided 2026-12-10 (TD-130 paid), as OS/2's "instance data": a library may have variables, and each process that
imports it has its own copy of them.
- **In the file**: the library's `.data` (the first values) follows its text, and its `.bss` is counted in the
  header (`data_size`, `bss_size`); their labels count from 0 (`user/lib/library.inc`: `vstart=0`), offsets in a
  segment of their own. At most LIB_INST_MAX (4 KB) a library.
- **In memory**: the copies are at the start of the importing process's own block, before its image, one after
  another in the library table's order, each rounded up to a paragraph (`proc_t.inst` bytes in all). Library n's
  copy is LDT entry 10 + n in every process (57h for the first), so its selector is the same everywhere: the loader
  writes it into a word of the library's header (`pex_header_t.data_sel`) once, when it loads the library.
- **Who fills them**: execve gives a new program's copies their first values (the bytes after the library's text,
  then zeros); fork copies the parent's block whole, so a child goes on from its parent's values; exit gives them
  back with the block.
- **Reaching them**: a routine loads DS from `CS:data_sel` for a moment and puts the caller's back, between the
  macros `LIBRARY_DATA` and `LIBRARY_DATA_END` (`push ds` ... `pop ds`; neither changes the flags). The caller's
  pointers are in ITS segment, so the routine does not follow them through DS while it holds its data.
- **libc's**: stdout's error indicator (`user/libc/stdio.inc`): `ferror_stdout` (ordinal 53) and `clearerr_stdout`
  (54) are in the shared library too, so a program that imports libc can stop printing when its output fails, as
  /bin/sh does with its own copy. Every importer of libc has a 16-byte copy.

## The libraries in /lib
| Library | Built from | Exports |
|---|---|---|
| libc.so | `user/lib/libc.asm`: user/libc and lib/ | `user/libc/exports.inc` |
| libgfx.so | `user/lib/libgfx.asm`: user/libgfx (drawing requests, docs/WINDOWS.md); imports libc | `user/libgfx/exports.inc` (and `gfx_t`) |
| libwin.so | `user/lib/libwin.asm`: user/libwin (a window and its events, docs/WINDOWS.md); imports libc and libgfx | `user/libwin/exports.inc` (and `win_t`) |
| libui.so | `user/lib/libui.asm`: user/libui (widgets, docs/APPLICATIONS.md, "Writing a libui program"); imports libc, libgfx and libwin | `user/libui/exports.inc` (and `ui_t`, `ui_widget_t`, the widget table's macros) |

A program may import several (/bin/clock imports three, in three records of its import table). libgfx imports libc
(write: `user/libgfx/imports.inc`) and libwin imports libc (open, close, ioctl, read) and libgfx (`gfx_send`, ordinal 10:
one request built and written at once, for libwin's `win_invalidate`): decided 2026-12-10 (TD-172), so neither makes
its own int 80h calls, and every program that draws has libc mapped too. The library table has LIB_MAX (8) entries since 2026-12-10 (four until
then, which these four filled: libsnd and libnet were made static libraries for that reason).

## Test libraries
Two more libraries are in /lib for the tests only, not for programs to use (they are not in the table above's
list, and only the test images (build/perdia_tests.img) have them: decided 2026-12-10, so `ls /lib` and `fetch` show a
person's floppy the real libraries alone; `lib.errors` and `lib.instance` boot build/perdia_tests.img): `libtest.so` (`user/lib/libtest.asm`, `user/libtest/`: a counter in instance data, and an import of libc;
/bin/libtest loads it as the fifth library beside libc, libui, libgfx and libwin) and `libbad.so`
(`user/lib/libbad.asm`: its own import names libc's ordinal 999, which does not exist, so /bin/libbad's execve
gives ENOEXEC: a library whose imports fail).

## Static libraries
libgame (user/libgame/, docs/C.md, "Static libraries") is static, like libpfs: each program that uses it carries its
own copy of the routines it calls. A shared library written in C would keep one copy in memory (TD-361).

**The card library** is part of libgame (user/libgame/cards.c, header user/include/cards.h), for Solitaire and any
card game after it.
- **Cards and piles:** `card_t` is a byte (the rank in bits 0-3, the suit in bits 4-5, `CARD_UP` 0x40 when turned face
  up) and `card_pile_t` a pile of them. `cards_deck` makes the 52; `cards_shuffle` is a Fisher-Yates shuffle on
  libgame's random numbers; `card_push` adds a card; `card_move` moves a block of cards and keeps their order;
  `card_deal` moves one card at a time, turning it, so that a deal done twice restores the order (the basis of undoing
  a deal); `card_name` gives a card's name for the test output.
- **Drawing:** `card_draw` draws a face or a back (with H rows, only a strip of it, for a covered card);
  `card_draw_place` draws an empty pile's outline, with an "A" or a ring; `card_bitmap` writes a WIN_REQ_BITMAP record
  into a gfx batch. A card's box is 40 x 56 with its left edge on a multiple of 8, because text and bitmaps start only
  there. One card is at most `CARD_BYTES` (200) bytes of requests, so a program that clips can keep a card's requests
  in one write.
- **The look:** a face is slate (8) with a grey (7) edge; black suits are bright (15) and red suits rose (9). The back
  is black with a teal (6) edge, an indigo (4) frame and a violet (12) crescent moon with three stars.

## Static programs
A program may still carry its own copy of the C library (`user/libc/crt0.inc` and `user/libc/libc.inc`): version 1,
nothing to link. /bin/sh is one on purpose: the first process must start even when /lib/libc.so is missing or
damaged, as UNIX kept a statically linked shell for repairs. /bin/true is the other, to show both kinds.

## Sizes (2026-12-07; the loader's memory, 2026-12-10)
/bin was 41,582 bytes with every program static; with fifteen of seventeen importing libc it is 21,866 bytes (and
180 for the two test programs nolib and badord), plus 1,920 for /lib/libc.so. The loader costs the kernel's
segment about 700 bytes (its code about 800, the library table 100; the LDTs left the process table for the
process area, which gave back 192). With libraries in blocks of their own, a table of eight and instance data (2026-12-10) each LDT grew from 64
bytes to 160, in the process area; the kernel's segment cost is the memory work's as a whole (docs/PROCESSES.md).

## Tests
`lib.shared`, `lib.errors` (CMakeLists.txt: a program's imports, and each error of the table above), `clock.shared`
(two programs, one copy), `lib.imports` (/bin/uitest on the console, with no window server: it reaches libwin
through libui, a call from one library into another, and the error comes back; no library is left loaded after
it), `lib.reuse` (beside the window server, which keeps libc loaded, libui, libgfx and libwin are loaded and let
go twenty times, and the free memory is then what it was) and `lib.instance` (/bin/libtest: five libraries at
once, the fifth's selectors 37h and 77h; its counter from its first value in each program, copied by fork, and
the shared libc's stdout error indicator). `lib.errors` also runs /bin/libbad. Instance data was checked by
breaking it: with the data selector left out of the header, the counter reads garbage and the child shares the
parent's.
