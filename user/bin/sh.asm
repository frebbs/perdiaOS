; user/bin/sh.asm: /bin/sh, the shell, as a program: the first process the kernel starts (pid 1, init).
;
; Job: make a program of the shell, whose code lives in user/sh/ (sh.inc the loop and the command table,
; builtins.inc and files.inc the built-in commands, exec.inc running programs, pipe.inc pipelines and redirections,
; quote.inc quotes and here-documents, jobs.inc jobs and job control, edit.inc the line editor and its history).
; Like every program it runs at ring 3 in a memory block of its own and reaches the kernel only through system calls; the kernel
; starts it at boot as Linux starts init, and panics if it cannot ("No init found"); the kernel starts another for
; each terminal window (docs/GUI.md). The first never exits: it is the parent that adopts every orphan, and the
; kernel refuses to let pid 1 end ("exit" says so); a window's shell ends with "exit", and its window closes.
; The shell's command table is a section of its own (.cmdtab, PROGRAM_CMDTAB in user/libc/crt0.inc), between its
; constants and its data, which the COMMAND macro fills; sh_commands and sh_commands_end mark its ends.

%define PROGRAM_STACK 2048              ; the shell's routines nest deeper than a small program's
%define PROGRAM_CMDTAB
%include "user/libc/crt0.inc"
%include "lib/time.inc"                 ; first: its tm_t sizes ls's buffers
%include "lib/tz.inc"                   ; the zone of /etc/TZ, for the dates of ls -l

ASCII_ESC           equ 0x1B            ; the escape character that starts an ANSI sequence (colours, clear)

        section .cmdtab
sh_commands:

%include "user/sh/sh.inc"
%include "user/sh/builtins.inc"
%include "user/sh/files.inc"
%include "user/sh/mount.inc"
%include "user/sh/exec.inc"
%include "user/sh/pipe.inc"
%include "user/sh/quote.inc"
%include "user/sh/jobs.inc"
%include "user/sh/edit.inc"
%include "user/sh/rc.inc"

        section .cmdtab
sh_commands_end:

        section .text

; main: run the shell. Does not return.
;   in:  SI = argv (its first name says whether it is a login shell)
main:
        jmp sh_main

%include "user/libc/libc.inc"
