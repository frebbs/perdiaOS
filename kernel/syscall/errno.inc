; kernel/syscall/errno.inc: the error numbers a system call can return (as -errno in AX).
;
; Job: name the errors. The numbers are Linux's (decided 2026-12-07; PLAN.md), so a program, or a person, that knows
; Linux knows what -2 (ENOENT) or -9 (EBADF) means. Shared by the kernel and by programs: every errno any part of
; the kernel returns is named here and nowhere else, so user/libc/errors.inc has a message for each.

        section .text

EPERM               equ 1               ; not allowed
ENOENT              equ 2               ; no such file or directory
ESRCH               equ 3               ; no such process (kill, setpgid)
EINTR               equ 4               ; interrupted: a signal, or the terminal's INTR character (Ctrl+C), stopped the call
EIO                 equ 5               ; the hardware failed
ENXIO               equ 6               ; no such device (no pseudo-terminal free)
E2BIG               equ 7               ; execve's arguments do not fit
ENOEXEC             equ 8               ; not an executable file: its header is wrong (docs/EXECUTABLE.md)
EBADF               equ 9               ; not an open file descriptor
ECHILD              equ 10              ; wait4: no child to wait for
EAGAIN              equ 11              ; try again later (fork: the process table is full)
ENOMEM              equ 12              ; not enough memory
EACCES              equ 13              ; permission denied (execve of a directory or a device)
EFAULT              equ 14              ; a bad address
ENOTBLK             equ 15              ; mount: the source is not a block device
EBUSY               equ 16              ; mount, umount: the target or the device is in use
EEXIST              equ 17              ; the name is there already (mkdir, link, symlink)
EXDEV               equ 18              ; rename: the new name is on another file system than the old
ENODEV              equ 19              ; mount: no such kind of file system
ENOTDIR             equ 20              ; a name in the middle of a path is not a directory
EISDIR              equ 21              ; a directory where a file is wanted (read, open for writing)
EINVAL              equ 22              ; an argument makes no sense
ENFILE              equ 23              ; every open file of the system is in use (kernel/fs/files.inc)
EMFILE              equ 24              ; every file descriptor is in use
EFBIG               equ 27              ; a file too large for the buffer the kernel reads it into (/etc/wm.conf)
ENOTTY              equ 25              ; not a terminal
ENOSPC              equ 28              ; no room left on the file system (/tmp)
ESPIPE              equ 29              ; lseek on what has no position: a terminal, a pipe, a socket
EROFS               equ 30              ; the file system is read-only (the floppy)
EMLINK              equ 31              ; too many links to one inode (pfs counts them in 16 bits)
ERANGE              equ 34              ; a result does not fit the buffer given (getcwd)
ENAMETOOLONG        equ 36              ; a name or a path past NAME_MAX or PATH_MAX
ENOSYS              equ 38              ; no such system call
ENOTEMPTY           equ 39              ; rmdir, rename: the directory still holds names
ELOOP               equ 40              ; too many symbolic links in one path (a loop)
ELIBACC             equ 79              ; execve: a library the program imports is not in /lib (docs/LIBRARIES.md)
ELIBBAD             equ 80              ; execve: a file in /lib that a program imports is not a library, or is damaged
ELIBMAX             equ 86              ; execve: the program needs a library and LIB_MAX are loaded already
EPIPE               equ 32              ; writing to a pipe no one reads, or (docs/NETWORK.md) a connection that is closed
EMSGSIZE            equ 90              ;   a datagram too long to send
EADDRINUSE          equ 98              ;   the port is another socket's
ENETDOWN            equ 100             ;   no network stack runs (/bin/netd), or the interface has no address
ENETUNREACH         equ 101             ;   no route to that network (no gateway)
ECONNRESET          equ 104             ;   the peer ended the connection abruptly (a TCP RST)
EISCONN             equ 106             ;   the socket is connected already
ENOTCONN            equ 107             ;   the socket is not connected (or is not a socket yet)
ETIMEDOUT           equ 110             ;   no answer in time
ECONNREFUSED        equ 111             ;   nothing listens on that port
EHOSTUNREACH        equ 113             ;   the host does not answer (no ARP reply)
