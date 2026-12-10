# 16-bit protected mode on the 286 (step 8, done in 0.15.0)

Decided 2026-12-07. How perdiaOS moves from real mode into the 286's 16-bit protected mode, and what changes in the kernel
when it has. This is the design for PLAN.md's step 8 (milestone 2); docs/HARDWARE.md has the registers.

## Why
In real mode any program can write anywhere, and the CPU sees only the first megabyte. In protected mode every memory
access goes through a DESCRIPTOR that gives a segment's base, its limit (at most 64 KB on a 286) and who may use it;
the CPU checks each access and raises an exception (a fault) instead of letting a program write over the kernel.
Memory above 1 MB (16 MB on a 286) becomes reachable, and the CPU can switch privilege levels on an interrupt, so
programs run at ring 3 and the kernel at ring 0.

A 286 cannot leave protected mode except by resetting the CPU. So the switch happens once, early, and **the BIOS is
not used after it**: real-mode BIOS code cannot run in protected mode. Everything the kernel still asks the BIOS is
asked before the switch (memory sizes; in the text-mode fallback build, setting the text mode).

## The switch, in order (`kernel/pm/switch.inc`)
1. **Check the CPU** (machine_cpu_type): on an 8086 print "perdiaOS needs an 80286 or later" and stop.
2. **Ask the BIOS what is needed later**, while it can still be asked: conventional memory (int 12h) and extended
   memory (int 15h AH=88h), kept in variables; the keyboard's lock flags from the BIOS data area.
3. **Open the A20 line** through the keyboard controller (command D1h, the output port with bit 1 set), so that
   addresses above 1 MB do not wrap round to 0; check by writing a byte at 0:0500 and reading 1 MB higher.
4. **Remap the 8259s**: the BIOS puts IRQ 0-7 on vectors 08h-0Fh, which in protected mode are CPU exceptions
   (#DF is 8, #GP is 13). IRQ 0-7 move to 20h-27h and IRQ 8-15 to 28h-2Fh (ICW1-ICW4, keeping the masks).
5. **Load the GDT and the IDT** (LGDT, LIDT: a 24-bit base and a 16-bit limit each).
6. **Set PE** in the machine status word (SMSW / OR 1 / LMSW), then a far jump to the kernel's code selector, which
   loads CS with a descriptor and empties the prefetch queue.
7. **Load DS, ES, SS** with the kernel's data selector, the task register (LTR) with the TSS, and enable interrupts.

## The descriptors (`kernel/pm/gdt.inc`)
A 286 descriptor is 8 bytes: limit (16 bits), base (24 bits), access byte (present, privilege level DPL, kind), and
two bytes the 386 later used (zero here). A SELECTOR is the descriptor's offset in the table, with the requested
privilege level (RPL) in its low two bits.

| Selector | Base | Limit | DPL | For |
|---|---|---|---|---|
| `SEL_KCODE` 08h | 10000h | 64 KB | 0 | the kernel's code (readable, so tables in .rodata can be read through CS) |
| `SEL_KDATA` 10h | 10000h | 64 KB | 0 | the kernel's data and stack: the same bytes as the code, so offsets do not change |
| `SEL_TSS` 18h | the TSS | 44 bytes | 0 | the task state segment: SS0:SP0, the kernel stack an interrupt from ring 3 switches to |
| `SEL_BDA` 20h | 00400h | 256 bytes | 0 | the BIOS data area (the cursor the text fallback keeps, the warm-boot flag) |
| `SEL_GRID` 28h | 08000h | 4800 bytes | 0 | the terminal's cell grid (kernel/vt.inc) |
| `SEL_VGA` 30h | A0000h | 64 KB | 0 | the VGA's planes (drivers/vga_gfx.inc) |
| `SEL_TEXT` 38h | B8000h | 4000 bytes | 0 | VGA text memory (the fallback) |
| `SEL_SLOT` 40h | a memory block | 64 KB | 0 | the kernel's window onto any block of memory (kernel/proc/mem.inc: fork copies through it and `SEL_COPY`) |
| `SEL_PROC` 48h | 80000h | 64 KB | 0 | the process area: each process's kernel stack and view of the files |
| `SEL_KTAB` 50h | 90000h | the section .ktab's size | 0 | the kernel's tables: the IDT, the floppy's track buffer (docs/STORAGE.md), the memory map, the terminals' lines and histories, the pseudo-terminals' rings, the serial device's buffer, the font (kept out of the kernel's 64 KB; zeroed at start; must end below 9FC00h, which the kernel.layout test checks) |
| `SEL_RAMFS` 58h | a memory block | 64 KB | 0 | /tmp's files (kernel/fs/ramfs.inc): its base set when /tmp first takes its block |
| `SEL_COPY` 60h | a memory block | 64 KB | 0 | the kernel's second window, for copying one block into another (added 2026-12-10) |
| `SEL_LDT_FIRST` 68h, then every 8 bytes | each process's LDT, in the process area | 160 bytes | 0 | the local descriptor tables (code, data, LIB_MAX (8) shared libraries and their instance data: docs/LIBRARIES.md, and /dev/fb0's two entries), one per process table entry |
| `SEL_STORAGE` E8h | the storage segment's block | its size | 0 | the storage segment's code (kernel/storage/; docs/STORAGE.md): the disks, the block cache, FAT and pfs, reached by far calls (added 2026-12-10) |
| `SEL_BCACHE` F0h | the block cache's block | its headers' size | 0 | the block cache's hash table and headers |
| `SEL_BCACHE_BUF` F8h, then every 8 bytes | each 64 KB of the cache's buffers | 64 KB (the last: what is left) | 0 | the block cache's buffers, at most 16 descriptors (1 MB) |

Decided 2026-12-07 (step 14d): the window terminals' grids (`SEL_GRIDS`, 90000h) left the kernel with its window
manager; the kernel's tables moved down from 98400h to 90000h and the selectors after them moved down by 8.

Programs are not in the GDT. Since step 10 (docs/PROCESSES.md) each process has a LOCAL descriptor table of two
descriptors, code (selector 07h) and data and stack (0Fh), based at its image in its own memory block (decided 2026-12-10: just the image's size, docs/PROCESSES.md), with the size its
header gives (text + data + bss + stack) as their limit, so a pointer past its end faults. The scheduler loads the
running process's LDT (LLDT) at each switch. Until step 10 the GDT had `SEL_UCODE` 43h and `SEL_UDATA` 4Bh, one
program segment at 20000h, which execve rewrote.

## Interrupts (`kernel/pm/idt.inc`)
The IDT holds 256 gates (8 bytes: offset, selector, access). It is in the kernel's tables (`SEL_KTAB`), so its
physical address is a constant LIDT is given before the switch; `pm_main` zeroes the tables and fills the gates in
before it enables interrupts (TECH_DEBT.md, TD-140). Vectors 0-31 are the CPU's exceptions: #DE, #DB, NMI,
#BP, #OF, #BR, #UD, #NM, #DF, #TS, #NP, #SS, #GP and the rest; each has a handler that names the fault, shows CS:IP,
the error code and the registers. A fault at ring 3 ends the program as Linux ends it on SIGSEGV (wait status
signal 11; `$?` 139) or SIGILL (#UD, signal 4) or SIGFPE (#DE, signal 8); a fault at ring 0 is a kernel panic.
IRQ handlers sit at 20h-2Fh, installed by pic_set_handler, which now writes an IDT gate. `int 80h` is a gate with
DPL 3, so ring 3 may call it; every other gate has DPL 0.

**What changes in the handlers.** In real mode several handlers write their variables through CS (`[cs:var]`); in
protected mode a code segment can be read but never written. Every handler loads DS with `SEL_KDATA` instead. A
handler no longer chains to the BIOS: the timer keeps its own count, and nothing needs the BIOS's 18.2 Hz tick or
its floppy motor count once the BIOS is gone (TD-019 paid).

## System calls and user memory
`int 80h` from ring 3: the CPU switches to the kernel stack named in the TSS (SS0:SP0), pushes the caller's SS, SP,
FLAGS, CS and IP, and enters syscall_entry at ring 0. Since step 10 every process has its own kernel stack, and the
scheduler points SP0 at the running one's (docs/PROCESSES.md); the shell is a program, /bin/sh, at ring 3.

`copy_from_user` and `copy_to_user` check before they copy, as Linux's access_ok does: VERR or VERW says whether
the caller may read or write through its selector, and LSL gives the segment's limit, so offset + length - 1 must be
within it. A pointer that fails is `-EFAULT` from the call, not a fault inside the kernel.

## What else changes
- **The BIOS's disk calls go**: hard disks have no driver until step 11 (`disk.inc` answers EIO, ENXIO for a drive
  with none); floppies already use our own driver. Its DMA address is the kernel's base (10000h) plus the offset.
- **Memory sizes** come from the values asked before the switch.
- **Reboot**: the 8042's reset line, as now; where there is none, a triple fault (an empty IDT and an interrupt)
  resets the CPU. The warm-boot flag is written through `SEL_BDA`.
- **The screen**: `SEL_VGA`, `SEL_GRID` and `SEL_TEXT` in place of A000h, 0800h and B800h.
- **Code that runs after the switch** says `cpu 286` (the kernel's main file switches after the real-mode start);
  the boot sector and the start before the switch stay `cpu 8086`.

## As built (0.15.0)
- The kernel's base is read from CS before the switch (gdt_init), so the kernel runs wherever the boot sector put it
  (the `boot.chain` test starts it at 1080h). Programs' memory starts at 20000h (kernel/proc/mem.inc), so the
  kernel must still end below it.
- Everything asked of the BIOS is asked before the switch, in kernel_start: the CPU (machine_detect: in protected mode
  FLAGS bits 12-14 can be set at ring 0 even on a 286, so the real-mode test would mistake it for a 386), the memory
  sizes, and where the clock keeps its century (cmos_init). The text-mode kernel no longer asks the BIOS to set mode 3:
  the BIOS leaves the screen in it at boot.
- `SEL_GRID` covers 8000h up to the kernel (32 KB); tty1's grid is its first 4800 bytes.
- The system-call frame (`user_frame_t`) ends with SS:SP, present when the caller ran at ring 3. execve builds a
  program's first frame at the top of its process's kernel stack (step 10); its own system calls land there too.
- A bad pointer is caught by `user_check` (VERR/VERW and LSL) in copy_from_user, copy_to_user and
  copy_string_from_user; it marks the call, which returns `-EFAULT` whatever its handler did.
- QEMU's CPU emulation does not check the limit of a data segment on an ordinary access, so a read past a program's
  segment (`segv limit`) faults on the PS/2 in 86Box but not in QEMU; the tests check the other faults, and the
  limit is checked through LSL by the pointer test.

## Tests
- Everything that passes in real mode passes in protected mode.
- The kernel says so at boot (`protected mode: 286, A20 on`), and the machine status word's PE bit is set.
- A program that loads a kernel selector, or writes past its own segment's end, is ended with SIGSEGV (`$?` 139) and
  the shell carries on; a system call given a pointer past the program's end returns `-EFAULT`.
- `/bin/segv` does each misdeed on purpose (`selector`, `cli`, `limit`, `efault`); `pm.segv` checks the results.
- A ring-0 fault panics with the fault's name.
