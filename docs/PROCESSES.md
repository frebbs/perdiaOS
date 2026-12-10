# Processes (step 10)

Decided 2026-12-07. How perdiaOS runs several programs at once on the 286 in protected mode: the process table,
memory, the scheduler, sleeping and waking, signals, and the shell as the first process. This is the design of
PLAN.md's step 10; the code is `kernel/proc/` and `kernel/syscall/sys_proc.inc`, `sys_signal.inc`, `sys_exec.inc`,
`sys_tty.inc`.

## What a process is
An entry of the **process table** (`proc_t`, `kernel/proc/proc.inc`), `PROC_MAX` = 16 of them:

| Field | What |
|---|---|
| `state` | FREE, RUNNABLE (running or ready), SLEEPING (in the kernel, waiting), ZOMBIE (ended, its status not collected) |
| `pid`, `ppid`, `pgid` | its number, its parent's, its process group's |
| `channel` | what it sleeps on |
| `status` | a zombie's wait status: exit code << 8, or the signal's number |
| `pending`, `ignored` | a bit per signal (1-15): sent and not yet acted on; ignored (SIG_IGN) |
| `mem`, `inst`, `size`, `heap` | its memory block's first unit; the bytes of its libraries' instance data at the block's start; its image's size after them (its segments' limit + 1); the size execve gave, below which brk may not go |
| `ldt_sel` | the GDT selector of its local descriptor table (the LDT itself is in the process area, after its view of the files) |
| `libs` | the shared libraries it imports, a bit each (`kernel/proc/lib.inc`; docs/LIBRARIES.md) |
| `kstack_top`, `ksp` | its kernel stack, and the stack pointer saved while it does not run |
| `ticks` | the CPU time it has had, in ticks of the timer (100 a second): counted by `sched_tick` against the running process; execve keeps it, a new entry starts at 0 |
| `name` | its program's name, for ps |
| `tty` | its controlling terminal (`kernel/tty.inc`: 0 is tty1); fork copies it; `/dev/tty` opens it |
| `ctx` | where its open files and current directory (`vfs_ctx_t`, `kernel/fs/vfs.inc`) are kept, in the process area |

pids count up from 1 and start again at 2 after 32767 (they stay positive, since `wait4` and `kill` give -1 and 0
meanings), skipping any still in use.

## Memory: a block and an LDT each
Decided 2026-12-10 (TECH_DEBT.md TD-080, paid in part): memory is given in **blocks** of just the size asked for, in
**units** of 256 bytes, from a **memory map** with an owner for every block (`kernel/proc/mem.inc`). Until then it was
cut into 64 KB slots, one per process whatever its size (/bin/true used 2 KB of its 64). A unit is named by its number,
the physical address >> 8, so that every address a 286 can reach (16 MB, 65 536 units) fits a word.

The map is a list of records (a block's first unit, its size, its owner) in address order, which covers all of memory
from 0 with no gap. `mem_init` makes the fixed records from the constants of `kernel/pm/gdt.inc`, the ones the
`kernel.layout` test checks for overlaps (tests/check_layout.py): 00000h-0FFFFh the interrupt vectors, the BIOS's
data and tty1's grid; 10000h-1FFFFh the kernel; 80000h-8FFFFh the process area; 90000h-9FFFFh the kernel's tables and
the BIOS's last KB; A0000h-FFFFFh video memory and the ROMs. The rest is free: conventional memory from 20000h to the
process area (384 KB), and extended memory from 100000h, as int 15h AH=88h reported (the PS/2's 2 MB: 1024 KB more).
An owner is a process's pid, the shared libraries (each library a block of its own: docs/LIBRARIES.md), /tmp, the
storage segment's code or the block cache (docs/STORAGE.md). Since 2026-12-10 pm_main makes the map (`mem_init`)
before the disks start, and those two blocks are the first taken, above 1 MB when there is memory there
(`mem_alloc_high`: on 2 MB, 5 KB and 326 KB; on 4 MB, 5 KB and 1041 KB), else at the start of conventional memory
(38 KB on QEMU's 1 MB).

- **First fit**: `mem_alloc` takes the first free block big enough, from the lowest address (conventional memory
  first), and cuts it; `mem_free` gives a block back and merges it with a free neighbour on either side, so two free
  records are never neighbours; `mem_resize` grows a block into the free block after it, or shrinks it, in place.
- **A process's block** holds first the instance data of the libraries it imports (`proc_t.inst` bytes, in the
  library table's order: docs/LIBRARIES.md, "Instance data"), then its image (`proc_t.size`): text, data, bss and
  stack as its header says (docs/EXECUTABLE.md), so a process is just its size. fork takes a block of the parent's
  size and copies the whole of it (`mem_copy`, 32 KB at a time through the kernel's windows `SEL_SLOT` and
  `SEL_COPY`); execve makes the block the new program's size, where it is if it can (`mem_resize`), else in a new
  block, the old one given back; exit gives it back. The window server's second segment (FBIOMEM: docs/GUI.md) is a
  block of its own, owned by the server's pid. A program of two segments has its code first, in the image's place, then its data segment after it.
- **brk** (45, `kernel/syscall/sys_brk.inc`) makes a program's segment longer or shorter, as UNIX's brk moves the
  end of a program's data: the break is the image's size, so brk(addr) makes the segment addr bytes long (a heap
  above the stack), the new bytes zeroed. It grows in place when the memory after the block is free; else the block
  is copied to a new one and the process's descriptors written again, the program seeing the same offsets. It may
  not go below the size execve gave (the stack is there), nor above FFF0h; as Linux's, it returns the break, the old
  one when it could not move it (the C library's `brk` turns that into -ENOMEM). No program needs it yet;
  /bin/memtest is its test.
- **Nothing is swapped**: fork, execve and brk give -ENOMEM when no free block is big enough. The map has 64 records
  (`MEM_BLOCKS_MAX`); a cut that needs one more fails the same way (TECH_DEBT.md TD-310).
- **What fits**: on QEMU's 1 MB, the console's shell (13 KB), the window server (about 50 KB in all, in two segments: docs/EXECUTABLE.md; and its grids' 33 KB), libc
  and a shell in each of the seven terminal windows leave about 190 KB free (the `wm.memory_1mb` test; about 150 KB
  since 2026-12-10, when the storage segment and the block cache took 38 KB of it); with 64 KB
  slots the same machine held the server and two terminal windows.
- **Who sees it**: sysinfo's free memory is the free blocks below and above 1 MB (whole KB), its `sharedram` the
  shared libraries' blocks; /dev/procs gives each process's KB (`procinfo_t.mem`: /bin/ps, /bin/btop); /dev/memmap
  gives the map's records (`memblock_t`, `kernel/syscall/calls.inc`), which /bin/memmap prints. Decided
  2026-12-10: /dev/memmap is a second unit of /dev/procs' kind of node, so the VFS needs no new kind.

Each process has a **local descriptor table** (LDT), as the 286 intends: code (selector 07h) and data and stack
(0Fh), both based at its image in its block, with its image's size as their limit and DPL 3; then one entry per
shared library (LIB_MAX of them, 8: 17h for the first), present for the libraries it imports, and one per library's
instance data (57h for the first), present for those it imports that have data (docs/LIBRARIES.md); last the
framebuffer's two (97h, 9Fh: docs/GUI.md). 160 bytes in all. The LDTs are in the process
area, each after its process's view of the files. Every program uses
the same two selectors; which memory they reach depends on the LDT the CPU has loaded, and the scheduler loads the
running process's (LLDT) at each switch. A program cannot name another's memory at all. The GDT holds one
descriptor per process table entry for its LDT (`SEL_LDT_FIRST` = 68h on; 50h is the kernel's tables, `SEL_KTAB`,
58h /tmp's block, `SEL_RAMFS`, and 60h `SEL_COPY`), `SEL_SLOT` (40h) and `SEL_COPY`, the kernel's windows onto any block, through which fork copies, and `SEL_PROC` (48h),
the process area. The kernel reaches the running process's memory through 0Ch, the
same LDT descriptor asked for at ring 0. Decided 2026-12-07: the GDT's former `SEL_UCODE` and `SEL_UDATA` (one
program segment at 20000h) are gone.

## The process area: kernel stacks and views of the files
Decided 2026-12-07: what is big per process is kept out of the kernel's 64 KB segment, which is nearly full, in a
**process area** of its own, 80000h-8FFFFh (`SEL_PROC`): each entry's **kernel stack** of 1 KB from offset 0, and
from 4000h its **view of the files** (`vfs_ctx_t`: its descriptors, its current directory as a node and as text,
312 bytes). The TSS's SS0:SP0 is `SEL_PROC`:the running process's `kstack_top`, so an interrupt or `int 80h` from
ring 3 lands on its stack, and a system call runs on it (syscall_entry no longer moves to a stack of its own); in
the kernel SS is therefore `SEL_PROC` while DS and ES are the kernel's data, and no kernel code may reach a stack
variable through DS. The VFS works on one view in the kernel's data (`proc_vfs`); the scheduler copies the
running process's out to the area and the next one's in at each switch (twice 312 bytes), so the VFS's code needs
no segment of its own. The open files themselves are not in a view: see "Open files" below. A call can therefore sleep halfway and another process run on its own stack.
The deepest use measured under the short check's workload (disk reads, execve, fork, signals) is about 150 bytes.
After each entry's view of the files come its LDT and its **FPU save area** (94 bytes, `PROC_FPU`; "The FPU" below).

## Open files: one table for the system
Decided 2026-12-10 (TD-081 paid; `kernel/fs/files.inc`): an open file (a node, a position, open's flags and a
reference count) is an entry of one table for the whole system, `ofile_table` (OFILE_MAX, 44 entries of 22 bytes,
in the kernel's data); a process's descriptors are pointers into it. open makes an entry and points the lowest free
descriptor at it; `dup` (41) and `dup2` (63) point another descriptor at the same entry; fork counts every
entry its child now names once more (`vfs_ctx_share`); close and a process's end count down. So parent and child
share positions, as on UNIX, and what an open file holds belongs to the open file: the close hook (`dev_close`)
runs when its LAST descriptor is closed, whichever process closes it: /dev/ttyS0 is given back, a master hangs its
terminal up, a window closes, a socket ends, a pipe's end is closed. A descriptor opened with O_CLOEXEC (perdiaOS's
0x8000: Linux's is beyond 16 bits), or given FD_CLOEXEC by `fcntl` (55: F_DUPFD, F_GETFD, F_SETFD, F_GETFL), is closed
by execve (TD-301 in part); a program may still close its own before execve, as Files and the window server do.
`pipe` (42; `kernel/fs/pipe.inc`) makes two entries, a read end and a write end, over a ring of 512 bytes; the
shell joins commands with them (user/sh/pipe.inc). `lseek` (19) takes its 32-bit offset in DX:CX and whence in SI,
and gives the position in DX:AX.
Decided 2026-12-10: **execve runs one process at a time** (`exec_busy`, kernel/syscall/sys_exec.inc). Its work is in
variables of its own and it sleeps reading the disk, so two processes in execve at once (a pipeline's children start
together) would mix them; and a process that ends meanwhile no longer forgets the libraries an execve has loaded and
not yet counted (`exec_collect`).

## The scheduler
Round robin (`kernel/proc/sched.inc`). The timer's tick (HZ 100) counts the running process's **quantum** down
from 5 (50 ms); when it is used up, the process gives way the next time it is about to return to ring 3: at the
end of a system call, or straight away when the tick interrupted it at ring 3 (`pit.inc` calls the user hook,
`proc_user_return`, after its EOI). **The kernel itself is never preempted**: a switch happens only where kernel
code sleeps or returns to ring 3, so kernel data needs no locks; only what interrupt handlers change (states,
pending signals) is touched with interrupts off.

`sched_switch` pushes the flags, the registers (PUSHA) and the system call's per-call variables
(`syscall_user_ds`, `syscall_user_ss`, `syscall_user_sp`, `syscall_faulted`) on the running process's kernel
stack (a `switch_frame_t`), keeps SP in the entry, picks the next RUNNABLE entry after it (the running one last),
copies the views of the files (out, then in), and loads the next one's SP, LDT and SP0, and sets the TS bit unless
that process owns the FPU ("The FPU" below); then it pops what that process pushed when it last switched
away. When nothing is RUNNABLE it rests the CPU (STI, HLT) until an interrupt wakes someone: the idle loop.

## Sleep and wakeup
As in UNIX: `proc_sleep(channel)` marks the process SLEEPING on a channel and switches; `proc_wakeup(channel)`
makes every sleeper on it RUNNABLE; the woken process looks again at what it waited for. A caller turns interrupts
off before its first look, so nothing it waits for can happen between the look and the sleep. Channels:

| Channel | Who sleeps | Who wakes it |
|---|---|---|
| `CHAN_TICK` | nanosleep, until its jiffy | the timer, every tick |
| `CHAN_POLL` | poll, until one of its descriptors has something | whoever makes a descriptor readable: a key or a screen event for /dev/fb0's owner, a message for the window server, an event for a window, a pseudo-terminal's first byte of output, a key for a terminal, a change of the processes (`proc_changed`: /dev/procs) |
| a window's record (kernel/fs/win.inc) | the reader of that window's events | the window server's event for it |
| `CHAN_TTY` | a terminal reader with no key; a reader waiting for another's line on the same terminal | each key that reaches a terminal or COM1 byte (the console's notify hook); every tick in any case (a byte COM1 held without an interrupt) |
| the parent's entry | wait4; a vfork parent | a child's exit; a vfork child's execve |

A signal sent to a sleeper makes it RUNNABLE too; the call it is in then gives up with -EINTR (vfork's wait does
not: it waits for its child whatever happens).

Decided 2026-12-07: **timed sleeps and hand-offs**, for a system that answers at once.
- `proc_sleep_timed(channel, jiffies)` is a sleep on a channel that also ends by itself: the entry keeps the jiffy to
  wake at (`proc_t.wake_at`, flag PROC_TIMED) and the tick wakes those whose time has come. poll with a timeout and
  a window's reader with a timer sleep so: they cost nothing until their event or their time (before, such waits
  slept on CHAN_TICK and woke a hundred times a second to look; nanosleep still does).
- `sched_hand_to(entry)` lets a process run next, ahead of the round, when the running one returns to ring 3. It
  is used where one process's work is another's cue: a program's drawing message (the window server), a key or a
  screen event (/dev/fb0's owner), a master's write (the process editing a line on that terminal: the shell's echo),
  a pseudo-terminal's first byte of output (its master's owner, at most once a jiffy so that a flood is still read
  in large pieces). So a typed key is echoed within a few milliseconds even while other programs keep the CPU busy
  (measured: docs/GUI.md, "Speed"), where round robin alone made each step wait for a quantum. A hand-off is out
  of turn: the round goes on from the process it chose last (`sched_round`), not from the one handed the CPU, so two
  processes that hand the CPU to each other (a program drawing and the window server) never keep a third (the
  network's stack, /bin/netd) from its turn.

## System calls
| Call | Number | perdiaOS |
|---|---|---|
| `exit` | 1 | closes the files, frees the block, gives the children to init, becomes a zombie, wakes the parent; init (pid 1) exiting is a kernel panic |
| `fork` | 2 | a child with a copy of the parent's block (the image and its libraries' instance data, into a new block of that size), the files, the current directory, the process group and the ignored signals; its own copy of the parent's system-call frame, so it returns 0 from the same call. -EAGAIN when the table is full, -ENOMEM when no block of the size is free |
| `brk` | 45 | makes the caller's segment longer or shorter ("Memory", above): returns the break, the old one when it could not move |
| `execve` | 11 | makes the caller's block the new program's size (in place if it can, else a new block) and loads it there, its LDT's limits the new image's size; the name becomes the file's last name; a vfork parent is woken |
| `getpid`, `getppid` | 20, 64 | |
| `kill` | 37 | pid n, 0 (the caller's group), -1 (all but init and the caller), -n (group n); signal 0 only checks; -ESRCH |
| `signal` | 48 | SIG_DFL or SIG_IGN only; not for SIGKILL |
| `ioctl` | 54 | on the terminal: TIOCGPGRP, TIOCSPGRP (its foreground process group) |
| `setpgid` | 57 | the caller or its child; 0 for either argument means the process's own pid |
| `wait4` | 114 | sleeps until a matching child (pid, -1 any, 0 the caller's group, -n group n) is a zombie and frees it; WNOHANG; -ECHILD; -EINTR |
| `sched_yield` | 158 | |
| `poll` | 168 | Linux's: a table of `pollfd` (descriptor, events, revents; 8 bytes each, at most 16), a timeout in milliseconds (negative: none; 16 bits). POLLIN: /dev/fb0 (an event), /dev/win (a message for the server, an event for a window), a master (output), a terminal (a key or the rest of a line), /dev/mouse (a packet), /dev/procs (once after each change of the processes: one ended, became another program, or a terminal's foreground group changed; as Linux's /proc/mounts is polled); other files are always ready, POLLOUT is always given, POLLHUP for a hung-up master or a closed window, POLLNVAL for a descriptor that is not open, a negative one is skipped. -EINTR; -EINVAL over 16 entries (kernel/syscall/sys_poll.inc; /bin/polltest) |
| `vfork` | 190 | fork, then the parent sleeps until the child calls execve or exits (Linux's semantics); the child has a copy of the memory, not the parent's own |

## Signals
Decided 2026-12-10 (TECH_DEBT.md TD-021, paid): UNIX's signals as Linux's i386 has them, in 16 bits
(`kernel/syscall/sys_signal.inc` sends them and sets their actions, `kernel/syscall/sig_deliver.inc` acts on them).
Each process keeps three 32-bit masks (pending, blocked, ignored) and an action per signal (`sigact_k_t`, in the
process area: SIG_DFL, SIG_IGN or a handler with its sa_mask and SA_ flags). `kill` sends; `signal` and `sigaction`
(Linux's struct old_sigaction) set an action; `sigprocmask` blocks and unblocks; `sigpending`, `sigsuspend` and
`pause` are there too. Sending one sets its pending bit (unless it is ignored, SIG_IGN or a default of "ignore": SIGCHLD,
SIGCONT, SIGURG, SIGWINCH) and wakes a sleeper if the signal is not blocked; a pending signal that is not blocked is
**acted on when the process is about to return to ring 3**, after a system call or when the timer (or the mouse's
interrupt) interrupts it there: so even a loop that makes no system call (`/bin/spin`) is reached within a tick.
- **Default actions:** the process ends (its wait status the signal's number; the shell's `$?` is 128 + n), or STOPS
  (SIGSTOP, SIGTSTP, SIGTTIN, SIGTTOU: state T in ps), or nothing happens. SIGCONT continues a stopped process and
  forgets a pending stop; a stop forgets a pending SIGCONT; SIGKILL wakes a stopped process to end it. SIGKILL and
  SIGSTOP cannot be caught, blocked or ignored. A stopped child is told to its parent with SIGCHLD (unless
  SA_NOCLDSTOP) and seen once by `wait4` with WUNTRACED (status: the signal << 8 | 7Fh); an ended child sends SIGCHLD
  too.
- **Handlers.** Decided 2026-12-10: the kernel writes a FRAME on the program's stack (`sigframe_t`) and returns to ring
  3 at its start. Linux keeps the interrupted registers in the frame; here the timer's, the mouse's and a system
  call's ways into the kernel leave them in different places, so the kernel saves only what it changes (IP, CS, the
  flags, SP and the blocked mask) and the frame starts with 34 bytes of the kernel's own code (`sig_code`), which a
  program's code selector can run because its code and data segments cover the same memory: PUSHA, DS, ES; DS = ES =
  SS; the handler called near with the signal in AX and on the stack (Watcom's convention and cdecl's both), and for
  SIGFPE the FPU's status word in DX and on the stack; POPA; then `sigreturn` (119), which gives back IP, CS (checked:
  a ring-3 code segment), the arithmetic flags and DF, SP and the mask, and AX as its result. As Linux's early i386
  did, the program needs no "restorer". The handler runs with its signal blocked (unless SA_NODEFER) and its sa_mask;
  SA_RESETHAND gives SIG_DFL back once taken. A frame that does not fit the stack ends the process with SIGSEGV.
- **Calls a signal interrupts.** A sleeping call gives up with -EINTR. It STARTS AGAIN (its INT 80h run once more, as
  Linux's -ERESTARTSYS) when the signal stopped the process (it goes on after SIGCONT) or its handler has
  SA_RESTART; `pause` and `sigsuspend` never do. `nanosleep` writes the time left in rem (to the jiffy); started
  again, it sleeps its whole time.
- **Faults** at ring 3 (`kernel/pm/idt.inc`: SIGSEGV, SIGILL, SIGFPE) go to the program's handler when it has one and
  does not block the signal; otherwise the process ends at once, with the kernel's line. An FPU error that is not
  masked is SIGFPE for the FPU's owner ("The FPU" below): ignored (the program goes on, its flags cleared), handled
  (with the status word), or the end of the program; an FPU instruction on a machine with no FPU is SIGILL.
- Ignored signals stay ignored across fork and execve; handlers stay across fork and are SIG_DFL again after execve;
  the blocked mask stays across both. init (pid 1) gets only the signals it has a handler for, as Linux's init: it
  cannot be killed.

**The terminal's signals.** Each terminal (tty1-tty8, `kernel/tty.inc`) has a **foreground process group**
(`tty_t.fg_pgrp`), set and read with `ioctl(TIOCSPGRP/TIOCGPGRP)` on the caller's controlling terminal, as on UNIX.
With ISIG set (the default), Ctrl+C (VINTR), Ctrl+\ (VQUIT) and Ctrl+Z (VSUSP) send SIGINT, SIGQUIT and SIGTSTP to
every process in the group of the terminal they reached: from COM1's interrupt for tty1, from the kernel's step for
the keyboard (to the terminal whose window has the focus), from a master's write for a pseudo-terminal. The character
is then the terminal's pending one until a call gives up for it (a read, a write that wrote nothing, a sleep of a
foreground process) or the signal is acted on: either takes it, which shows "^C" (or "^\", "^Z"). A character still
pending when a group is given the terminal is sent to that group.

**Sessions and job control.** Decided 2026-12-10 (TD-178, TD-083, paid): a SESSION (`proc_t.sid`) is a login's
processes; `setsid` makes the caller (not a group's leader) the leader of a new one with no controlling terminal,
and only such a leader may take a terminal (TIOCSCTTY), one that is no other session's (`tty_t.session`): a terminal
window's shell is so made (`user/wm/term.inc`). A process of a BACKGROUND group that reads its controlling terminal is
sent SIGTTIN, and one that sets its modes or its foreground group (or writes, with TOSTOP), SIGTTOU: its group stops
and the call starts again once it is continued; a process that ignores or blocks the signal gets -EIO for a read and
goes on for the rest. The shell (`user/sh/jobs.inc`) runs each job in a group of its own, gives it the terminal in
the foreground, waits with WUNTRACED, and has `jobs`, `fg` and `bg`; it ignores SIGINT, SIGQUIT, SIGTSTP, SIGTTIN and
SIGTTOU itself and gives its children the defaults back before execve. When a terminal HANGS UP (its master closed),
its processes are sent SIGHUP and SIGCONT and lose it as their controlling terminal, their open files of it give 0 to
read and -EIO to write, and the unit is free for a new terminal (TD-111, paid).

**Orphans.** A process whose parent ends is given to init; a zombie so given sends init SIGCHLD, and a stopped one
is sent SIGHUP and SIGCONT. The console's shell collects its children on SIGCHLD while it waits at its prompt
(TD-177, paid).

## The first process and the shell
The kernel no longer contains the shell. After its start-up, `proc_start_init` makes entry 0 (pid 1, its own
group), moves onto its kernel stack and calls execve itself with "/bin/sh" (which gives it its block); the frame execve lays
out sends it to ring 3. If that fails the kernel panics ("No init found"), as Linux does. `/bin/sh`
(`user/bin/sh.asm`, the code still in `user/sh/`) runs a program with fork, setpgid, tcsetpgrp, execve and wait4.
A line ending in "&" runs the program in the background: the shell prints "[job] pid" and prompts again at once,
and before each prompt collects ended jobs with wait4(WNOHANG), saying "[1]+ Done", "[1]+ Exit 3",
"[1]+ Terminated" as bash does. Built-in commands stay built in ("&" after one is ignored).
"<", ">" and ">>" redirect a command's standard input and output (files can be written in /tmp), "2>" and "2>>" its
standard error and "2>&1" joins the error to the output (the library's error messages, `complain`, go to descriptor 2),
and "|" joins up to eight commands with pipes, all in one process group in the terminal's foreground; in a pipeline
every command, a built-in one too, runs in a child (user/sh/pipe.inc). Single and double quotes keep a word's
spaces and signs ("$?" is still replaced inside double quotes), and "<< WORD" reads the lines typed next, up to
WORD, into /tmp/h as the command's input (user/sh/quote.inc). Decided 2026-12-10: a quoted character is hidden as a
code from 1 to 8 until the word is used, so the line is split, redirected and piped as if it were not there; one
here-document is read for a line, and none in a script (/etc/rc has no terminal to answer).
The shell's script language is three built-in commands (user/sh/rc.inc): `rc [FILE]` runs the lines of a file as
/etc/rc is run (default /etc/rc; not from inside a script), `ifexists FILE COMMAND...` runs the command when the
file can be opened, and `ifmissing FILE COMMAND...` when it cannot (decided 2026-12-10, step 11e: /etc/rc mounts the
applications disk only when /apps/bin is not there already: docs/INSTALL.md). Decided 2026-12-10: no variables; a
line is a command, and these cover a start-up that depends on
what the disk has.

## The window server's processes and the kernel's step
Decided 2026-12-07 (0.35.0; docs/GUI.md, "The window server"): the kernel starts one program of its own besides init:
the window server, `/bin/wm`, the first time screen 7 is asked for (`fb_start_server`, kernel/fs/fb.inc, through
`proc_spawn`, kernel/proc/proc.inc: a new entry whose kernel stack starts in `proc_spawn_start`, which sets its
descriptors 0-2 on tty1 and calls execve as the kernel's own call). Its parent is the kernel (ppid 0): when it ends,
the kernel's step collects it. Each terminal window's shell is the server's child, forked by it on a pseudo-terminal
(docs/GUI.md, "A shell in every window"); the server collects it (wait4) when it ends and closes its window. When a
window closes, the server closes its master, its terminal hangs up and its processes are sent SIGHUP (number 1; its
default action ends the process) by the kernel's step until none is left.
The kernel's **step** (`tty_step`, `kernel/syscall/tty_session.inc`) is the work done outside interrupts and outside
any one call: taking the keyboard's keys to the screens and the terminals (or to /dev/fb0's owner), sending SIGHUP to
the processes of hung-up terminals, closing the graphical windows of ended programs (`win_step`), collecting the
window server. It runs at every return to ring 3 (`proc_user_return`), in the scheduler's idle loop
(`sched_idle_hook`) and before each look for a key (`console_getkey`); it never sleeps and is never nested.
Decided 2026-12-07: the scheduler is round robin with one exception, `sched_hand_to`: a program that hands work to
the window server (a drawing message on /dev/win) lets the server run next, as a call into it would, so the server is
not starved by programs that keep the CPU busy.

## /dev/procs and ps
Decided 2026-12-07: the process table is read from a device, `/dev/procs`: one `procinfo_t` record (pid, ppid,
pgid, state letter, controlling terminal, name, CPU ticks) per process, as `proc_info` fills them; `/bin/ps` prints
`PID PPID STAT TTY NAME`. A device
of records needs no new kind of file system (Linux's /proc) and no call of perdiaOS's own; the calls stay Linux's.

## CPU time
Decided 2026-12-07: each tick of the timer (10 ms) is counted against the process running when it comes
(`proc_t.ticks`, a 32-bit count: user and kernel time together, Linux's utime + stime), or against the idle count
(`sched_idle_ticks`) while the scheduler's idle loop runs because no process is runnable (`sched_idle`), as early
UNIX counted time: a process that runs between two ticks and sleeps before the next is not charged. `/dev/procs`
gives the counts: each process's in its record (`ticks`), and the idle count as a first record of its own, **pid 0**
named "idle" (UNIX's process 0; the idle field of Linux's /proc/stat), which `ps` leaves out. A monitor reads the
device twice and divides the differences: a process's share is its ticks over all the ticks (the idle ones
included), and the CPU's use is 100 % less the idle share (`/bin/btop`, docs/PROGRAMS.md). The cost: 4 bytes per
process in the table and about 250 bytes of the kernel's segment in all.

## The FPU: one coprocessor, a state for each process that uses it
Decided 2026-12-07 (`kernel/proc/fpu.inc`; the chip itself is in docs/HARDWARE.md, "The floating-point unit").
The FPU's state is 94 bytes (FNSAVE). Saving and loading it at every switch would make every process pay for the
few that compute, so the switch is **lazy**, as on UNIX systems for the 286 and 386:
- `fpu_owner` names the process whose numbers are in the FPU now (or none). A switch (`sched_load`) only sets
  the machine status word's **TS** bit, and clears it again (CLTS) when the process switched to is that owner.
- The first FPU instruction (or WAIT: the MP bit) a process executes with TS set traps with **interrupt 7 (#NM)**.
  The handler (`fpu_nm`) clears TS, stores the owner's state in the owner's save area (FNSAVE, then FWAIT: a 287
  writes while the CPU goes on), loads the running process's (FRSTOR), or gives it a fresh FPU (FNINIT) the first
  time, makes it the owner and returns to the instruction, which now runs. A process alone on the FPU traps once.
- **Where the states are.** Decided 2026-12-07: in the process area (`SEL_PROC`), 94 bytes after each process's
  LDT: 1 504 bytes for the 16 entries, none of them in the kernel's 64 KB. (A place in the process's own memory
  slot was the other choice; a slot's 64 KB can all be the program's, so there is no fixed room the kernel owns.)
  `proc_t.fpu` (a byte that was spare) says whether a process has a state to keep.
- **fork** gives the child a copy of the parent's state (the parent's is first brought from the FPU to its area,
  and the FPU is then no one's: the parent loads it again at its next use). **exit** and **execve** drop the
  state: a new program's first FPU instruction finds the FPU as FNINIT leaves it, never its maker's numbers.
- **Errors.** With every mask set (as after FNINIT) nothing is reported: 1/0 is infinity, sqrt(-1) is NaN. A
  program that clears a mask asks to be told: the 287 raises IRQ 13 (#MF on a CPU that has it), and the kernel
  ends the FPU's owner with **SIGFPE**: at once, with the fault's line on the console ("[pid 6] killed: coprocessor
  error (#MF) at ..."), when the interrupt found the owner running its own code and SIGFPE's action is the default; by posting the signal when it
  found the kernel or another process running. An error can also still be unreported when another process takes
  the FPU (a 287 still computing at the switch; a 486 reports only at the owner's next FPU instruction): `fpu_nm`
  finds it in the state it saves (the status word's ES bit) and posts SIGFPE to the old owner there, and the
  interrupt, if it still comes, finds no error in the FPU and blames no one. A program that ignores SIGFPE goes on
  (its error flags cleared); one with a handler gets the status word in DX ("Signals" above) at its next return to
  ring 3, and may repair the error and go on (TD-242, paid).
- **No FPU.** The kernel sets EM: an FPU instruction ends the program with **SIGILL** ("[pid 3] killed: no
  coprocessor (#NM) at ..."; the shell says "Illegal instruction"). Decided 2026-12-07: no emulator in the kernel
  (it would be several KB of the kernel's 64 KB for a machine that has the chip); programs ask sysinfo first and
  fall back or refuse (`/bin/mandel` draws in fixed point, `/bin/fcalc` says why it cannot run). An emulator is not a goal (PLAN.md, "Not goals").
- **The cost.** About 450 bytes of the kernel's segment; a switch costs SMSW, LMSW and a compare; a process that never
  touches the FPU pays nothing else.

## Programs for the tests
The test programs among these (spin, sigtest, ttytest, forktest, polltest and the others of `PERDIA_TEST_PROGRAMS` in
CMakeLists.txt) are in /bin of build/perdia_tests.img only, not on the system's floppy. `/bin/spin` loops without system calls (`spin sleep`: sleeps in nanosleep); `/bin/ps`; `/bin/kill`
(`kill [-INT|-KILL|-TERM|-STOP|-CONT|-name|-n] pid...`); `/bin/sigtest` (handlers and their registers, from a system
call and from the timer; masks; -EINTR and SA_RESTART; nanosleep's rem; SIGCHLD; stop and continue; the faults to
handlers; an FPU error to a handler and under SIG_IGN; close-on-exec; sessions; `sigtest orphan` leaves init an
orphan); `/bin/ttytest` (a terminal's termios through a pseudo-terminal: the modes, poll, ECHO, VMIN and VTIME,
ICRNL, ISIG, TCSETSF, SIGWINCH, the hangup; `ttytest serial`: /dev/ttyS0's); `/bin/forktest` (fork, wait4 statuses, vfork + execve, -ECHILD, SIG_IGN;
`forktest bomb` forks until refused, then ends its children); `/bin/memtest` (brk, and `memtest fill`: copies of
a 60000-byte program until memory runs out); `/bin/memmap` (the memory map); `/bin/polltest` (poll: a timeout alone, a table with
a skipped and a bad descriptor, /dev/procs after a child's end, the terminal after a key); `/bin/filetest` (open
files shared by dup and fork, lseek, O_APPEND, unlink while open, rename, a pipe's end of file, SIGPIPE, /dev/fd0
read at 510, fchdir). `/bin/fptest` (docs/PROGRAMS.md) checks the FPU: the
mathematics library's numbers, two processes counting at once in all eight registers, fork, execve, SIGFPE, and
SIGILL without an FPU.

## Tests
- Every test from before passes with the shell at ring 3 (only the selector in `pm.segv`'s message, 0007h, the
  free memory in `shell.free` and badcalls' vfork line changed).
- `proc.background`: `spin &` runs while a foreground program and the shell answer; ps shows R and S; kill ends
  jobs and the shell reports them; a sleeping job leaves the CPU to the others.
- `proc.intr_spin`: Ctrl+C from the keyboard and COM1 ends a loop without system calls; `$?` is 130.
- `sys.poll`: `polltest`.
- `shell.syntax`: quotes, "2>", "2>&1", eight-command pipelines and here-documents; `shell.rc_script`: `rc` and
  `ifexists`. `fs.open_files`: `filetest`. `shell.pipes`: pipelines of two, three and four commands, a built-in one among
  them, one redirected; `shell.redirect`: ">", ">>", "<" into /tmp, the errors, rm and mv.
- `proc.fork`: `forktest`. `proc.fork_bomb` (2 MB, as every test unless it says otherwise: decided 2026-12-10,
  TD-085): fork refused with EAGAIN at the table's limit (16), the system goes on, the free memory as before.
  `proc.memory` (1 MB): twenty programs in a row, and copies of `memtest` grown to 60000 bytes until fork gives
  ENOMEM, leave the free memory as it was (boot_test's `--same`: the same text as before, whatever the programs'
  sizes). `mem.brk`: `memtest` (brk refused below the image and past FFF0h; grown, zeroed, written; grown again with
  a child's block after it, so moved, its bytes kept; shrunk back). `mem.map`: `memmap` shows the fixed records,
  the shell's block and the free memory above 1 MB. Both were checked by breaking the code: without brk's copy
  memtest fails; without merging a freed block with the free one after it, `proc.memory`'s memory map ends in
  several free pieces (its last step: one free block from the last block in use to the process area).
- `fpu.fptest`: fptest's numbers digit for digit, its steps, and `fptest divide` from the shell ("Floating point
  exception", status 136). `fpu.fptest_slow`: the same at about a 286's speed (QEMU counting instructions,
  tests/boot_test.py `--slow`). `fpu.shared`: two fptest in the background and fcalc in the foreground, three
  users of one FPU. `fpu.none`, on the image whose kernel has no FPU: the boot line, SIGILL, fcalc's refusal,
  cmos and fetch, and forktest unharmed. Each kernel path was checked by breaking it: without TS at a switch,
  without fork's copy, without execve's drop and without the look at a saved state's error, fptest fails at that
  step.

## Not done yet
There is no FPU emulator (not a goal: PLAN.md, "Not goals"); code and data are one segment and nothing is swapped (TD-080); one execve at a
time (TD-301); the floppy driver still waits with HLT in the kernel (TD-082); an orphaned process group is not told
(TD-400); no priorities, and no TIME column in ps; times() gives only the jiffies since the start (TD-084).
