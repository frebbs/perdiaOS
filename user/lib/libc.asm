; user/lib/libc.asm: /lib/libc.so, the C library as a shared library: one copy in memory for every program.
;
; Job: build the routines of user/libc and lib/ (the system-call wrappers, stdio, the error messages, strings and
; 32-bit arithmetic) as a LIBRARY of perdiaOS's executable format (kernel/syscall/exec_format.inc; docs/LIBRARIES.md):
; a version-2 file with the library flag, code and constants only. execve loads it once, into memory of its own,
; when the first program that imports it starts (kernel/proc/lib.inc), and gives every importing program a
; descriptor of it in its LDT: a ring-3 code segment that can be called and read, never written.
;
; A program reaches a routine with a far call (CALL FAR: the CPU pushes CS and IP, and loads the library's selector
; into CS), and the routines of user/libc are written for near calls, ending with RET. So the library starts with a
; FAR ENTRY for each exported routine, "call routine" then "retf", and its EXPORT TABLE lists those entries' offsets
; in ordinal order (user/libc/exports.inc); user/lib/library.inc, shared by every library, makes both. Inside the
; library, routines call each other with near calls as usual.
;
; While it runs, DS, ES and SS are still the calling program's, so whatever it writes goes to the caller's memory, and
; its own constants (the error sentences) are read through CS. Its one variable, stdout's error indicator
; (user/libc/stdio.inc), is INSTANCE DATA: each process has its own copy (docs/LIBRARIES.md, "Instance data").

%define LIBC_SHARED
%define LIBRARY_EXPORTS "user/libc/exports.inc"
%include "user/lib/library.inc"

        section .text                   ; the routines

%include "lib/string.inc"
%include "lib/math.inc"
%include "user/libc/syscalls.inc"
%include "user/libc/stdio.inc"
%include "user/libc/errors.inc"

        LIBRARY_END
