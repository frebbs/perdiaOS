# How perdiaOS code is written

Decided 2026-12-07: perdiaOS is written in assembly with today's habits wherever assembly allows them: small modules
with one job each, a written calling convention, errors returned and not hidden, data instead of repeated code,
named constants, and rules a test checks. `tests/check_asm.py` (the `repo.asm_conventions` test) enforces what a
script can see; the rest is read at review.

## System calls (user and kernel)
Decided 2026-12-07: programs, and the shell, reach the kernel **only** through `int 80h`, in the manner of 32-bit Linux:

| Register | On the call | On return |
|---|---|---|
| AX | the call's number (Linux's numbers: `exit` 1, `read` 3, `write` 4, `open` 5, `close` 6, ...) | the result: 0 or more on success, `-errno` on failure |
| BX, CX, DX, SI, DI | the arguments, in that order | unchanged |
| everything else | | unchanged |

- The errno values are Linux's (`ENOENT` 2, `EBADF` 9, `EFAULT` 14, `EINVAL` 22, `ENOSYS` 38, ...), in
  `kernel/syscall/errno.inc`; the call numbers are in `kernel/syscall/calls.inc`.
- A pointer argument is an offset in the caller's own data segment (DS). The kernel never follows a user pointer
  with its own segment registers: it copies through `copy_from_user` and `copy_to_user`, which take the caller's
  segment. (In protected mode, step 7, these are where a bad pointer is caught.)
- Inside the kernel, errors are CF set with the positive errno in AX; the system-call entry turns that into `-errno`.
- Where a Linux call passes 32-bit values (`sysinfo`'s fields), perdiaOS keeps the field and its size; where a
  16-bit register cannot hold an argument, the call's comment says what perdiaOS does instead. A result of 32 bits
  (`time`) comes back in DX:AX, as a 16-bit C compiler returns a long.

## Layout of the code
| Folder | Holds | May use |
|---|---|---|
| `kernel/drivers/` | one file per piece of hardware: ports, registers, BIOS calls | nothing above it |
| `kernel/vt.inc`, `kernel/vt_draw.inc`, `kernel/ansi.inc`, `kernel/console.inc`, `kernel/tty.inc` | the console: tty1's cell grid drawn on the screen, ANSI escapes, COM1, the canonical mode's line, the terminal devices tty1-tty8, their input queues and modes | drivers, lib (and the process numbers they keep, as plain numbers) |
| `kernel/storage/` | the STORAGE SEGMENT (docs/STORAGE.md): the floppy driver and DMA, the hard disk's XTA and ATA drivers, the block devices, the block cache, FAT and pfs, code of a segment of its own; `gate.inc` and `calls.inc` are its side in the kernel's segment | the kernel's routines through `KCALL` gates only; the kernel reaches it through `STORAGE` entries only |
| `kernel/proc/` | processes: the process table, the memory map and LDTs, the scheduler, sleep and wakeup (docs/PROCESSES.md) | drivers, `kernel/pm/`, the VFS's per-process context, lib |
| `kernel/syscall/` | `int 80h`, the system calls, their numbers (`calls.inc`), errors (`errno.inc`) and the executable header (`exec_format.inc`); those three are shared with programs | everything in the kernel |
| `kernel/kernel.asm` | the entry point, the section layout, the includes, `kernel_panic` | everything |
| `lib/` | routines with no hardware or kernel state (strings, 32-bit arithmetic), shared by kernel and programs | nothing |
| `user/libc/` | the system-call wrappers and stdio, for programs: linked into a program (`crt0.inc`, `libc.inc`) or imported from /lib/libc.so (`crt0_shared.inc`, `libc_shared.inc`, `exports.inc`) | `int 80h`, lib |
| `user/lib/` | shared libraries, each a file in /lib (docs/LIBRARIES.md): `libc.asm` builds user/libc as /lib/libc.so, `libgfx.asm` and `libwin.asm` the others; `library.inc` is every library's start | user/libc, user/libgfx, user/libwin, lib |
| `user/sh/` | the shell, built as the program /bin/sh (`user/bin/sh.asm`), the first process: its line editor, its jobs | libc, lib: **never the kernel's routines** |
| `user/files/` | /bin/files' opening of a file (a program started, a text shown), included by `user/bin/files.asm` | libc, libui |
| `user/launch/` | /bin/launch's screen (the field, the list, the notes), included by `user/bin/launch.asm` | libc, libapp |
| `user/btop/` | /bin/btop's drawing (its layout, boxes, graph, meters, process list), included by `user/bin/btop.asm` | libc, libgfx, libwin |
| `user/login/` | /bin/login's drawing on /dev/fb0 and its screen's layout (`draw.inc`, `screen.inc`), and /etc/passwd's reader and hash (`passwd.inc`), shared with /bin/passwd | libc |
| `user/ymodem/` | YMODEM over /dev/ttyS0, shared by /bin/rx and /bin/tx (docs/LINK.md) | libc, lib |
| `user/snake/` | /bin/snake's field and its demo player (docs/PROGRAMS.md) | libgfx, libwin |
| `user/demo/` | /bin/demo's scenes: the tour's narration and the programs it runs (docs/PROGRAMS.md) | libc |
| `user/libgfx/`, `user/libwin/` | the graphics library (drawing requests) and the window library (a window, its events), built as /lib/libgfx.so and /lib/libwin.so (docs/WINDOWS.md); their state in a structure the program gives | `int 80h` |
| `user/libui/` | the widget library, built as /lib/libui.so (docs/APPLICATIONS.md, "Writing a libui program"): the widget table and its layout, drawing, keys and pointer; its state in the program's `ui_t` and table. `run.inc` is included by programs (their event loop) | libgfx, libwin, libc (imported: `imports.inc`) |
| `user/libapp/` | the installed applications: the manifests read into a list (docs/APPLICATIONS.md), for /bin/launch | libc, lib |
| `user/libm/` | mathematics on the FPU, included as libapp is (docs/PROGRAMS.md, "fcalc"): is there an FPU, exp, ln, powers, sine and cosine, arctangent, arcsine and arccosine, numbers as text and back | libc (sysinfo) |
| `user/mandel/` | /bin/mandel's FPU arithmetic and its pacing: slices of work between looks at the events (docs/PROGRAMS.md) | user/libm, libc (poll, times) |
| `user/libsnd/` | sound for programs, included as libapp is (docs/SOUND.md): the speaker's tones, FM notes and instruments, tunes, sampled sound and the mixer | libc, lib |
| `user/netd/` | the network stack, /bin/netd (`user/bin/netd.asm`): Ethernet, ARP, IPv4, ICMP, UDP, DHCP, TCP and the sockets (docs/NETWORK.md) | libc, lib, `user/libnet/inet.inc`, `kernel/syscall/net_format.inc` |
| `user/libnet/` | the network library, included by the programs that use it (not a shared library): sockets over /dev/net, addresses as text, the DNS resolver | libc, `kernel/syscall/net_format.inc` |
| `user/bin/` | programs, each a file in /bin (docs/EXECUTABLE.md): `crt0.inc` first, `libc.inc` last; or `crt0_shared.inc` and `libc_shared.inc`; or a C file (`<name>.c`, docs/C.md) | libc, lib; a C program: `user/include`, `user/crt` |
| `user/include/` | the headers of C programs (docs/C.md): the system calls (`sys.h`), /lib/libc.so's routines (`libc_so.h`), the helpers' (`string.h`, `stdio.h`) | `int 80h`, the shared libraries |
| `user/crt/` | C's start-up (`crt0.asm`) and the static helper library (`crt.lib`): the 32-bit helpers wcc calls, strings, printf | `int 80h` |
| `user/libpfs/` | libpfs, a static C library (`libpfs.lib`; `user/include/libpfs.h`): the pfs format on a block device, an empty pfs made, the MBR's partition, the y/N question; for fdisk, mkfs, fsck and install (docs/INSTALL.md) | `int 80h`, user/crt |
| `user/libtui/` | libtui, a static C library (`libtui.lib`; `user/include/tui.h`): the terminal's raw mode, size and signals, keys decoded, the grid of cells and its flush, the menu bar, dialogs, the list; for terminal programs | `int 80h`, user/crt |
| `user/libtext/` | libtext, a static C library (`libtext.lib`; `user/include/textbuf.h`): a text being edited (gap buffer, lines, undo, search, files), and source text's colours (`syntax.c`, `user/include/syntax.h`); for /bin/edit and /apps/bin/notes | `int 80h` (textio.c), user/crt |
| `user/edit/` | /bin/edit's other files (view.c, cmds.c, edit.h) | libtui, libtext, user/crt |
| `user/notes/` | /apps/bin/notes' other files (view.c: the text area; bar.c: the questions, find and replace; notes.h) | libui, libgfx, libtext, user/crt |
| `user/fsck/` | /bin/fsck's second file (`tree.c`: the directory passes) and what the two share (`fsck.h`); a C program's other files are in `user/<name>/` | libpfs, user/crt |

A layer calls only the layers under it: a driver never prints through the console, the console never knows a
command, and user code reaches the kernel only through `int 80h`. Hardware facts (ports, bit meanings, BIOS functions) live in their driver and in docs/HARDWARE.md.

## The kernel's 64 KB
Decided 2026-12-07. The kernel's code, constants, variables and stack share one 64 KB segment (the 286's limit for
a segment); measured that day, over 40 % of it was graphical code (the window manager, the configuration's reader,
drawing and the font, the windows: about 23.5 KB) that has no need to be in the kernel. So:
1. **Applications never add kernel code.** What an application needs goes into a shared library (/lib) or a server
   program. The kernel gains code only for driving hardware, for protection and processes, or for what every
   process must share in one place; even then it offers a small interface (a device, its read, write and ioctl)
   and the logic lives in a library, as /dev/win and libwin do.
2. **A fixed reserve, checked.** Beyond the stack's 4 KB at least `KERNEL_FREE_MIN` bytes stay free: 8 KB (4 KB
   until step 14d took the window manager out; then about 25.7 KB were free). `kernel.layout`
   (tests/check_layout.py) fails below it: the branch that crosses the line makes room in the same branch. Every
   change to the kernel states the bytes it used.
3. **No large tables in the segment.** A table of 1 KB or more goes in the kernel's tables (`.ktab`, KTAB_SEG) or a
   segment of its own, not in .data, .rodata or .bss; `kernel.layout` fails on one. `BIG_TABLES_ALLOWED` is empty
   since step 14d (TD-141, paid: the configuration's buffers left with the window manager, the serial device's
   buffer went to .ktab).
4. **A driver that must be in the kernel but does not fit** gets a code segment of its own, reached with far calls
   as the shared libraries are (docs/LIBRARIES.md): the 286 limits a segment, not the kernel. The first is the
   STORAGE SEGMENT (2026-12-10, step 11a; docs/STORAGE.md): the disks, the block cache, FAT and pfs, assembled with
   the kernel as the section `.storage` and called through its entry table (`STORAGE name`; it calls back with
   `KCALL name`). Its code keeps this file's convention (DS = ES = the kernel's data), so its variables stay in the
   kernel's .bss; its constant tables are in it, read through CS. It keeps STORAGE_FREE_MIN (16 KB) of its own 64 KB
   free (`kernel.layout`). Moving the floppy driver, FAT and pfs there took the kernel's segment from 15 963 bytes
   free to 19 411.

## Names
- A routine is named after its module: `serial_putc`, `vt_clear`, `kbd_poll`, `console_read_line`,
  `str_skip_spaces`, `sh_find`. A system call's handler is `sys_<name>` (`sys_write`); the C library's wrappers and
  routines carry the C names (`write`, `puts`, `uname`). Labels inside a routine are local (`.loop`, `.done`).
- A structure is named with `_t` (`sysinfo_t`, `utsname_t`), leaving the plain name to the routine.
- Constants are `equ`s in capitals, prefixed the same way (`SERIAL_LSR_EMPTY`, `KBD_KEY_UP`): no bare
  numbers for ports, bits or BIOS functions in code.
- A record with fields is a `struc` (the shell's `command`, `sysinfo_t`), reached as `[bx + command.handler]`.

## Calling convention
- Arguments and results are in registers, each routine's comment says which.
- **A routine keeps every register it does not return a value in**, and the flags except CF. (Command handlers
  are the one exception: the shell expects them to change anything.)
- **Errors and "nothing there" come back in the carry flag**: CF clear = success, CF set = failure or none, as the
  BIOS and DOS do. Example: `serial_poll` (CF set when no byte has arrived), `shell_find` (CF set when no command).
- DS = ES = the kernel's data segment, and the direction flag is clear, on entry to and exit from every routine.
  A routine that moves a segment register puts it back. The one exception is a buffer that may be in the kernel's
  tables: a routine whose `in:` says "ES:DI = the buffer" (`disk_read_sector`, `console_read_line`) or "ES:SI"
  (`copy_to_user_es`) takes ES as an argument, and its caller loads ES and puts it back. SS is the kernel's segment only until the first process
  starts; from then on it is the process area (`SEL_PROC`, docs/PROCESSES.md), where each process's kernel stack
  is: so kernel code never reaches a variable on the stack through DS (BP-based addressing uses SS, and is right).
- Strings are zero-terminated ASCII.

## Every routine's comment block
Directly above the label, with nothing in between:

    ; name: what it does, in a sentence or two (and why, when that is not obvious).
    ;   in:  what it needs, register by register ("nothing" when nothing)
    ;   out: what it returns, register by register; CF's meaning when it signals an error

A routine that never returns says "Does not return." in place of `out:`. Every file starts with
`; <path>: <its job>` and a paragraph explaining what a reader new to the PC needs to follow it.

## Sections
`.text` code, `.rodata` constant text and tables, `.cmdtab` the shell's command table (in /bin/sh: `PROGRAM_CMDTAB`, user/libc/crt0.inc), `.systab` the system call
table, `.data` variables with a starting
value, `.bss` variables that start at zero. Each file switches to the section its code or data belongs in. In a program of two segments nothing read through DS, ES or SS may be in `.text`, and `alignb` in `.bss` may not ask for more than 2 (docs/EXECUTABLE.md, "Two segments").
`.bss` is not stored in KERNEL.BIN: `kernel_start` zeroes it before anything else runs, so buffers cost no disk.
`.storage` (the kernel only) is the storage segment's code and constant tables, a segment of its own whose offsets
count from 0 (docs/STORAGE.md). `.ktab` (the kernel only) holds large tables that start at zero and need not be in the kernel's 64 KB: it is a segment
of its own, `KTAB_SEG` (physical 90000h; kernel/pm/gdt.inc), with offsets from 0, zeroed by `pm_main`. Its tables
are reached through ES (`[es:table + bx]`), or through DS for a moment around a string instruction, and the
register is put back. A routine that hands out bytes in it says so in its `out:` (`KTAB_SEG:BX`).

## Data instead of code
Repeated structure is a table read by one routine, not repeated code. A shell command is one `COMMAND` line (name,
routine, help text) that adds an entry to `.cmdtab`; `help` and the shell read the table. A system call is one
`SYSCALL` line (number, handler) that adds an entry to `.systab`; `syscall_entry` reads it.

## Failing loudly
A situation that must never happen calls `kernel_panic` with a message: it prints `PANIC:` in red and stops the
machine. Input from outside (typed lines, disk contents) is checked and gets a useful message, never a panic.

## Tests
Every feature has a test in the short check (`ctest`), driven like a person at the machine: typing on COM1 or
the keyboard and reading the serial output and the screen (`tests/boot_test.py`). A test is checked by breaking
the code it guards and seeing it fail.

## C
Decided 2026-12-10 (PLAN.md, "The language"; docs/C.md has the build and the conventions): user programs and
libraries may be written in C, compiled with Open Watcom v2; the kernel, the boot code, the drivers and the window
server stay in NASM. C code follows the rules above where they apply, and these:
- **Every file opens with its job**, as an assembly file does: `/* <path>: <its job>`, then a paragraph for a reader
  new to the PC (what the file is for, what the machine or the kernel gives it). `repo.asm_conventions` checks the
  first line of each `.c` and `.h` file in user/ and tests/.
- **Every function has a comment above it**, starting with its name and saying what it does and gives back, in the
  same impersonal style: `/* strlen: the bytes of S before its terminating zero. */`. Arguments are named in
  capitals in the comment.
- **At most 800 lines a file** (`repo.sizes`), as for assembly.
- **No warnings**: wcc's `-w4 -we`. C89 with Watcom's extensions; no Watcom headers or library (`-x`, `-zl`).
- **System calls** only through `user/include/sys.h`, results tested for < 0 (`-errno`); library routines through
  their `#pragma aux` declarations (`user/include/libc_so.h`).
- Names are C's: lower case with underscores, a structure's type with `_t` when it is a typedef, constants and
  macros in capitals.

## Instruction set
Decided 2026-12-07: perdiaOS is a 286 system (PLAN.md, "The 286 and protected mode"). The boot sector and the kernel
code that runs before the switch to protected mode (kernel_start, kernel/pm/switch.inc's real-mode part,
machine_detect) say `cpu 8086`, so an 8086 can at least be told it needs a 286; everything after the switch is
`cpu 286` and may use the 286's instructions (PUSHA, PUSH imm, shifts by an immediate, the protection instructions).
Programs (user/bin) stay `cpu 8086` code at ring 3. C code is compiled for the 286 (`wcc -2`; docs/C.md), and
user/crt's assembly says `cpu 286`.

Decided 2026-12-07: the FPU's level is enforced the same way. NASM allows a file the FPU instructions of its `cpu`
line: the 8087's under `cpu 8086`, the 287's too under `cpu 286` (FSETPM, FSTSW AX), never the 387's (FSIN, FCOS,
FPREM1, FUCOM). user/libm and the programs that compute use the 8087's only and say so in their headers; a program
calls `fp_has_fpu` before its first FPU instruction (docs/PROCESSES.md, "The FPU").
