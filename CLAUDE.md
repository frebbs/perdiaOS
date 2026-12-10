# CLAUDE.md: perdiaOS

Guidance for Claude (and anyone else) working in this repository.

## Project
**perdiaOS** is a small graphical operating system with a terminal, in the UNIX tradition (its own, not a Linux copy),
for a VGA PC of the 286 era, written from nothing in order to learn how a PC
boots and how an operating system is built. It is written in NASM assembly; the kernel runs in 286 protected mode from step 7.
It is not meant to be a full operating system and copies no code from another one; ideas are taken from UNIX, DOS,
Windows and Linux where they help, and the code is our own. [PLAN.md](PLAN.md) holds the steps (the "ladder") and the
decisions. Comments and documents are written for a reader learning the PC: every file opens with a block saying its job.

**Status:** the version is the `VERSION` of `project()` in CMakeLists.txt; HANDOVER.md says which step is next.
**Layout:** `boot/` the boot sector, `kernel/` the kernel (`drivers/`, the terminal, `syscall/`), `lib/` code shared by
kernel and programs, `user/` user code (`libc/`, `sh/`, and `bin/`: programs, each its own file in /bin), `fonts/` the terminal's font
(drawn as text, built by `tools/mkfont.py`), `disk/`
files copied onto the floppy, `tools/` the image builder and the machine launchers, `tests/` the short check,
`machines/` the 86Box machines, `docs/` (HARDWARE.md: every part to drive; DISK.md: the floppy).

## Machines
- Work is done on a Linux workstation (Arch Linux, see the sibling projects' docs/HARDWARE.md).
- **QEMU** (`qemu-system-i386`) is the fast loop: a headless boot in about a second, the serial port on stdout, a gdb
  stub. It cannot enforce an older CPU (its oldest model is a 486 and its BIOS needs a 386), so QEMU passing proves
  only that the logic is right.
- **86Box** is the real machine: an IBM PS/2 Model 30-286 with its original BIOS, VGA on the motherboard, a hard
  disk (PLAN.md, "Machines"; docs/HARDWARE.md). A step is finished when it boots there.
- **ROMs never enter this repository.** 86Box finds them through `PERDIA_ROMS` (default: `../PerDia_PC_ROMs`, a clone
  of the 86Box ROM set kept beside this repository).

## Working rules
- **The CPU is enforced by the assembler.** Every NASM file states the oldest CPU it targets (`cpu 8086`, `cpu 186`,
  `cpu 286`, `cpu 386`); code for a newer CPU runs only after the kernel has detected that CPU.
- **Every step of the ladder keeps booting.** Later steps add to the system; they never break the 8086 machine.
- **Every step has a test:** a QEMU boot whose serial output is checked by ctest.
- **The kernel stays small** ([docs/CONVENTIONS.md](docs/CONVENTIONS.md), "The kernel's 64 KB"): applications add no
  kernel code (their needs go in shared libraries or server programs); `kernel.layout` keeps a free reserve and
  refuses new large tables in the kernel's segment.
- **Everything installed has a manual page** (decided 2026-12-10): every program in /bin, every file in /etc that a
  person may edit, every library a program may use, and every feature or setting a person can change gets a short
  page under /usr/share/man, written for a person using the machine (not for a developer: docs/ is theirs), read with
  `man`. It is written in the same branch as the thing it describes; `repo.manpages` fails when one is missing or
  too long. Programs that exist only for the tests go on the test images, not in the system's /bin.
- **Write by [docs/CONVENTIONS.md](docs/CONVENTIONS.md)** (modules, names, the calling convention, comment blocks,
  sections, tables, panics); `repo.asm_conventions` checks part of it. Known gaps go in TECH_DEBT.md.
- **Comment for a learner:** what the BIOS left in each register, what a segment holds, why an address is where it is.
- Size limits (to be enforced by a test once there is code): a source file at most 800 lines.
- A change is **done** when the short check passes once its code is finished: the build has no warnings and `ctest`
  passes. 86Box runs are for the end of a step, not every change.

## What goes in the repository
Everything tracked is written to be read by the public: code, comments and documents are **impersonal**. No records of
conversations between people or with an AI agent, no "who asked for what", no private circumstances. State decisions
and their reasons as facts ("Decided 2026-12-07: ..."). Session notes that are not meant for the public stay out of the repository
(a gitignored `NOTES.local.md`).
No ROM, BIOS or other copyrighted binary is ever committed.

## Documentation
- **With every change:** the file's header comment, and one CHANGELOG.md entry once there is a CHANGELOG.
- **At the end of a step:** PLAN.md (decisions are written when they are made), README.md and docs/.
- **HANDOVER.md is short:** the state, the open branches, the next steps and the open questions. History is in git.

## Git workflow
- **Never work on `main` directly.** Each step or change gets its own branch (`step/0-boot-sector`, `fix/...`).
- **A branch that passes the short check and whose diff was read is merged to `main` at once** (`git merge --no-ff`),
  and the branch is deleted.
- Commit messages end with the Co-Authored-By attribution line.
- No remote yet. Don't push anywhere unless asked.

## Build and run
```sh
cmake -S . -B build -G Ninja
cmake --build build                  # build/perdia.img: one 720 KB FAT12 floppy for every machine
ctest --test-dir build --output-on-failure   # the short check (about two minutes at -j32): QEMU boots; tests type and read the screen
tools/run-qemu.sh                    # a window; --gdb waits for gdb on :1234
tools/run-86box.sh ibmps2_m30_286    # the real machine (machines/<id>/86box.cfg); closes its earlier window
```
