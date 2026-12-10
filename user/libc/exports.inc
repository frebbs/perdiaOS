; user/libc/exports.inc: the C library's entry points, numbered: what /lib/libc.so exports and programs import.
;
; Job: give each routine a program may call in the shared C library its ORDINAL, the number by which a program's
; import table names it (docs/LIBRARIES.md). The list is read twice: by the library (user/lib/libc.asm), whose
; EXPORT macro makes a far entry for each routine and its line in the export table, and by programs
; (user/libc/crt0_shared.inc), whose EXPORT macro only names the numbers (ORD_puts ...). One list, so the two
; cannot disagree. An ordinal, once given, is never changed or used again for another routine: a program built
; against an older library keeps working. New routines go at the end.
;   EXPORT ordinal, routine

        section .rodata

%define LIBC_NAME "libc.so"             ; the library's file, in /lib

        EXPORT  1, read
        EXPORT  2, write
        EXPORT  3, open
        EXPORT  4, close
        EXPORT  5, getdents
        EXPORT  6, stat
        EXPORT  7, fstat
        EXPORT  8, lstat
        EXPORT  9, readlink
        EXPORT 10, chdir
        EXPORT 11, getcwd
        EXPORT 12, ioctl
        EXPORT 13, mount
        EXPORT 14, umount
        EXPORT 15, uname
        EXPORT 16, sysinfo
        EXPORT 17, reboot
        EXPORT 18, nanosleep
        EXPORT 19, time
        EXPORT 20, stime
        EXPORT 21, gettimeofday
        EXPORT 22, settimeofday
        EXPORT 23, getpid
        EXPORT 24, getppid
        EXPORT 25, fork
        EXPORT 26, vfork
        EXPORT 27, execve
        EXPORT 28, _exit
        EXPORT 29, wait4
        EXPORT 30, kill
        EXPORT 31, signal
        EXPORT 32, setpgid
        EXPORT 33, tcsetpgrp
        EXPORT 34, sched_yield
        EXPORT 35, puts
        EXPORT 36, putchar
        EXPORT 37, put_newline
        EXPORT 38, put_udec32
        EXPORT 39, put_strerror
        EXPORT 40, complain
        EXPORT 41, str_len
        EXPORT 42, str_skip_spaces
        EXPORT 43, str_match_word
        EXPORT 44, str_equal_nocase
        EXPORT 45, str_copy
        EXPORT 46, char_lower
        EXPORT 47, char_upper
        EXPORT 48, str_parse_uint
        EXPORT 49, math_div32
        EXPORT 50, math_mul32
        EXPORT 51, poll
        EXPORT 52, $times
        EXPORT 53, ferror_stdout
        EXPORT 54, clearerr_stdout
        EXPORT 55, clock_gettime
        EXPORT 56, sigaction
        EXPORT 57, sigprocmask
        EXPORT 58, setsid
        EXPORT 59, fcntl
