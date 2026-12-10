; kernel/syscall/calls.inc: the system call numbers.
;
; Job: name the calls. The numbers are Linux's (the i386 table), so the same number means the same call; perdiaOS
; has only some of them, and the rest return -ENOSYS. Shared by the kernel and by programs.

        section .text

SYSCALL_VECTOR      equ 0x80            ; a program makes a system call with INT 80h

SYS_exit            equ 1
SYS_fork            equ 2
SYS_read            equ 3
SYS_write           equ 4
SYS_open            equ 5
SYS_close           equ 6
SYS_unlink          equ 10
SYS_execve          equ 11
SYS_chdir           equ 12
SYS_time            equ 13
SYS_stime           equ 25
SYS_ioctl           equ 54
SYS_lseek           equ 19              ; perdiaOS: the offset in DX:CX, whence in SI, the position back in DX:AX
SYS_getpid          equ 20
SYS_kill            equ 37
SYS_rename          equ 38
SYS_dup             equ 41
SYS_pipe            equ 42
SYS_dup2            equ 63
SYS_fchdir          equ 133
SYS_signal          equ 48
SYS_fcntl           equ 55              ; (kernel/fs/files.inc)
SYS_setsid          equ 66
SYS_sigaction       equ 67              ; Linux's old sigaction: struct old_sigaction (sigaction_t)
SYS_sigsuspend      equ 72              ; perdiaOS: BX = the mask's address (rt_sigsuspend's way: a 32-bit mask)
SYS_sigpending      equ 73
SYS_sigreturn       equ 119             ; the end of a handler's frame (docs/PROCESSES.md)
SYS_sigprocmask     equ 126
SYS_getpgid         equ 132
SYS_getsid          equ 147
SYS_pause           equ 29
SYS_setpgid         equ 57
SYS_getppid         equ 64
SYS_sched_yield     equ 158
SYS_poll            equ 168
SYS_mount           equ 21
SYS_umount          equ 22              ; Linux's oldumount: one argument, the target
SYS_readlink        equ 85
SYS_lstat           equ 107
SYS_stat            equ 106
SYS_fstat           equ 108
SYS_getdents        equ 141
SYS_reboot          equ 88
SYS_sysinfo         equ 116
SYS_uname           equ 122
SYS_wait4           equ 114
SYS_vfork           equ 190
SYS_nanosleep       equ 162
SYS_brk             equ 45
SYS_getcwd          equ 183
SYS_gettimeofday    equ 78
SYS_times           equ 43              ; perdiaOS: the jiffies since the start in DX:AX; its struct tms is not written
SYS_settimeofday    equ 79
SYS_clock_gettime   equ 265             ; perdiaOS: CLOCK_MONOTONIC only (kernel/syscall/sys_clock.inc)
CLOCK_MONOTONIC     equ 1               ; clock_gettime's clock: the time since the kernel started
; The calls that change a disk's files (step 11c: pfs written; kernel/fs/vfs_pfs.inc).
SYS_link            equ 9
SYS_chmod           equ 15
SYS_utime           equ 30              ; times: a struct utimbuf of two 32-bit times (actime, modtime), or 0 for now
SYS_sync            equ 36
SYS_mkdir           equ 39
SYS_rmdir           equ 40
SYS_symlink         equ 83
SYS_truncate        equ 92              ; perdiaOS: the length in DX:CX, as lseek's offset
SYS_ftruncate       equ 93              ; perdiaOS: the length in DX:CX
SYS_fsync           equ 118

; ioctl's requests that perdiaOS knows (Linux's numbers).
VT_ACTIVATE         equ 0x5606          ; on a terminal: show virtual terminal n (1: the console, 7: the windows)
VT_WMCONFIG         equ 0x56F0          ; perdiaOS's own: the window server reads the configuration file named
VT_WMWORKSPACE      equ 0x56F1          ; perdiaOS's own: move the caller's command window to workspace n (+ 100h:
                                        ; silent), before the program in it opens its own window (user/wm/rules.inc)
VT_WMSPAWN          equ 0x56F2          ; perdiaOS's own: the window server starts a command (its text; an exec
                                        ; rule in brackets before it, or none) in a window of its own (user/wm/spawn.inc)
VT_WMSTART          equ 0x56F3          ; perdiaOS's own: show screen 7, starting /bin/wm itself (no login screen)
                                        ; when nothing owns /dev/fb0: the console's "wm" (kernel/fs/fb.inc)

; ioctl's request on /dev/hda and its partitions (kernel/fs/blk.inc): Linux's HDIO_GETGEO and its struct hd_geometry,
; 8 bytes: the disk's heads, sectors per track and cylinders as its controller gives them (cylinders at most 65535),
; and the partition's first sector (0 for /dev/hda).
HDIO_GETGEO         equ 0x0301
struc hd_geometry_t
    .heads      resb 1
    .sectors    resb 1
    .cylinders  resw 1
    .start      resd 1
endstruc

; reboot's command, in BX. Linux passes two 32-bit "magic" numbers and a 32-bit command; a 16-bit register holds
; neither, so perdiaOS takes the low 16 bits of Linux's command and no magic numbers.
REBOOT_CMD_RESTART  equ 0x4567          ; LINUX_REBOOT_CMD_RESTART is 01234567h
REBOOT_CMD_HALT     equ 0x0123          ; LINUX_REBOOT_CMD_HALT is CDEF0123h

; mount's flags, in SI (Linux's).
MS_RDONLY           equ 1               ; mount read-only (a pfs volume is mounted read-write when it is clean)

; open's flags: the access mode in the low two bits.
O_ACCMODE           equ 3
O_RDONLY            equ 0
O_WRONLY            equ 1
O_RDWR              equ 2
O_CREAT             equ 0o100           ; make the file if it is not there (in /tmp, or on a pfs volume mounted read-write)
O_TRUNC             equ 0o1000          ; empty a file opened for writing
O_APPEND            equ 0o2000          ; every write goes to the file's end (a file of /tmp or of pfs)
O_CLOEXEC           equ 0x8000          ; perdiaOS: the descriptor is closed by execve. Linux's (0o2000000) is beyond the
                                        ; 16 bits of CX; this one is the place of O_LARGEFILE, which means nothing here

; fcntl's commands (kernel/fs/files.inc).
F_DUPFD             equ 0               ; the lowest free descriptor from arg on names the same open file
F_GETFD             equ 1               ; the descriptor's flags: FD_CLOEXEC
F_SETFD             equ 2
F_GETFL             equ 3               ; the open file's flags (the access mode, O_APPEND)
FD_CLOEXEC          equ 1

; lseek's whence: where the offset counts from.
SEEK_SET            equ 0               ; the file's start
SEEK_CUR            equ 1               ; the position
SEEK_END            equ 2               ; the file's end

; The longest path and name, as on Linux (whose PATH_MAX, 4096, would not fit here).
PATH_MAX            equ 256
NAME_MAX            equ 255

; Signals (docs/PROCESSES.md, "Signals"): Linux's numbers, 1 to NSIG - 1. A process keeps a 32-bit mask of each kind (pending,
; blocked, ignored); a signal's ACTION is its default one, SIG_IGN or a handler (sigaction, signal). Default actions:
; SIGCHLD, SIGURG and SIGWINCH are ignored, SIGCONT continues a stopped process, the four stop signals (SIGSTOP,
; SIGTSTP, SIGTTIN, SIGTTOU) stop it, and every other ends it.
SIGHUP              equ 1               ; the terminal hung up (its master closed)
SIGINT              equ 2               ; the terminal's INTR character, Ctrl+C
SIGQUIT             equ 3               ; the terminal's QUIT character, Ctrl+\ (1Ch)
SIGILL              equ 4               ; an invalid instruction (#UD)
SIGTRAP             equ 5
SIGABRT             equ 6
SIGBUS              equ 7
SIGFPE              equ 8               ; a divide error (#DE) or a coprocessor error (#MF)
SIGKILL             equ 9               ; cannot be caught, blocked or ignored
SIGUSR1             equ 10
SIGSEGV             equ 11              ; a protection fault
SIGUSR2             equ 12
SIGPIPE             equ 13              ; a write to a pipe whose read end is closed (kernel/fs/pipe.inc)
SIGALRM             equ 14
SIGTERM             equ 15              ; kill's default
SIGCHLD             equ 17              ; a child ended or stopped (default: ignored)
SIGCONT             equ 18              ; go on, if stopped
SIGSTOP             equ 19              ; stop: cannot be caught, blocked or ignored
SIGTSTP             equ 20              ; the terminal's SUSP character, Ctrl+Z: stop
SIGTTIN             equ 21              ; a background process read its terminal: stop
SIGTTOU             equ 22              ; a background process wrote to it (TOSTOP) or set its modes: stop
SIGURG              equ 23              ; (default: ignored)
SIGWINCH            equ 28              ; the terminal's size changed (default: ignored)
NSIG                equ 32
SIG_DFL             equ 0
SIG_IGN             equ 1

; sigaction(sig, act, oldact) (67) reads and writes Linux's struct old_sigaction for i386, 16 bytes; perdiaOS's handler
; is the low word of the first field, an offset in the program's code (docs/PROCESSES.md, "Signals").
struc sigaction_t
    .handler    resd 1                  ; SIG_DFL, SIG_IGN or the handler's offset (the low word)
    .mask       resd 1                  ; signals blocked while the handler runs (besides the signal itself)
    .flags      resd 1                  ; SA_*
    .restorer   resd 1                  ; not used: the kernel writes the frame's own return (docs/PROCESSES.md)
endstruc
SA_NOCLDSTOP        equ 0x00000001      ; SIGCHLD: not for a child that stops
SA_RESTART          equ 0x10000000      ; a system call the handler interrupted starts again, not -EINTR
SA_NODEFER          equ 0x40000000      ; the signal is not blocked while its handler runs
SA_RESETHAND        equ 0x80000000      ; the action goes back to SIG_DFL once taken
SIG_BLOCK           equ 0               ; sigprocmask's how: add the set to the blocked mask,
SIG_UNBLOCK         equ 1               ;   take it off,
SIG_SETMASK         equ 2               ;   or make the set the mask

WNOHANG             equ 1               ; wait4's option: do not wait when no child has ended yet
WUNTRACED           equ 2               ;   also report a child that has stopped (status: the signal << 8 | 7Fh)
WAIT_STOPPED        equ 0x7F            ; the wait status's low byte for a stopped child

; ioctl's requests on a terminal: get and set its foreground process group (an int, 4 bytes, at the argument).
TIOCGPGRP           equ 0x540F
TIOCSPGRP           equ 0x5410
; Pseudo-terminals and window sizes (kernel/fs/pty.inc), Linux's numbers (the low word of TIOCGPTN's).
TIOCSCTTY           equ 0x540E          ; on a terminal: make it the caller's controlling terminal
TIOCGWINSZ          equ 0x5413          ; on a terminal or a master: its size, a winsize_t at the argument
TIOCSWINSZ          equ 0x5414          ; set it (a master, or a pseudo-terminal's other side)
FIONREAD            equ 0x541B          ; on a master: the bytes waiting to be read, an int at the argument
TIOCGPTN            equ 0x5430          ; on a master: n of its terminal, /dev/ttyn (Linux: /dev/pts/n), an int

; poll (kernel/syscall/sys_poll.inc): Linux's struct pollfd (8 bytes) and the bits of its events and revents.
struc pollfd_t
    .fd         resd 1                  ; the descriptor (its low word is read)
    .events     resw 1                  ; what the caller waits for: POLLIN, POLLOUT
    .revents    resw 1                  ; what there is: those, and POLLHUP and POLLNVAL whatever was asked
endstruc
POLLIN              equ 0x0001          ; a read would not wait
POLLOUT             equ 0x0004          ; a write would not wait (perdiaOS: always said so)
POLLERR             equ 0x0008
POLLHUP             equ 0x0010          ; the other end is gone: a hung-up terminal, a window that is closed
POLLNVAL            equ 0x0020          ; not an open descriptor

; /dev/fb0's requests (kernel/fs/fb.inc), perdiaOS's own in the range of Linux's framebuffer ioctls (46xxh).
FBIOMAP             equ 0x46F0          ; give the caller the VGA: a selector for its planes (returned), and its ports
FBIORELEASED        equ 0x46F1          ; the owner has stopped drawing after FB_EV_RELEASE (as Linux's VT_RELDISP)
FBIOMEM             equ 0x46F2          ; a second segment for the owner, of DX bytes (0: 64 KB): its selector (returned)
FBIOGMODS           equ 0x46F3          ; the keyboard's modifiers held now (returned): what a mouse click is made with
FB_EV_ACQUIRE       equ 1               ; /dev/fb0's events: the screen is the owner's: draw all of it
FB_EV_RELEASE       equ 2               ;   the screen is wanted back: stop drawing, then FBIORELEASED
FB_EV_KEY           equ 3               ;   a key: a = the character and the key code, mods = KBD_MOD_*

; One of /dev/fb0's events: 8 bytes, as /dev/win's.
struc fb_event_t
    .type       resb 1
    .mods       resb 1
    .a          resw 1
    .b          resw 1
    .c          resw 1
endstruc

; Linux's struct winsize: 8 bytes.
struc winsize_t
    .row        resw 1
    .col        resw 1
    .xpixel     resw 1
    .ypixel     resw 1
endstruc

; ioctl's requests on a terminal: get and set its modes (a termios_t at the argument), as tcgetattr and tcsetattr do
; (kernel/syscall/sys_tty.inc). TCSETSW waits for the output (perdiaOS's is never queued: as TCSETS), TCSETSF also
; throws away the input not yet read.
TCGETS              equ 0x5401
TCSETS              equ 0x5402
TCSETSW             equ 0x5403
TCSETSF             equ 0x5404
TCSANOW             equ 0               ; tcsetattr's actions: TCSETS + the action is the request
TCSADRAIN           equ 1
TCSAFLUSH           equ 2
ISIG                equ 0x0001          ; termios_t.lflag: the INTR, QUIT and SUSP characters send their signals
ICANON              equ 0x0002          ;   canonical: read gives whole lines, edited (off: bytes as VMIN and VTIME say)
ECHO                equ 0x0008          ;   what is typed is shown
ECHOE               equ 0x0010          ;   erase rubs the character out (perdiaOS: always, with ECHO)
ECHOK               equ 0x0020          ;   kill rubs the line out (perdiaOS: always, with ECHO)
TOSTOP              equ 0x0100          ;   a background process that writes is sent SIGTTOU
IEXTEN              equ 0x8000
ICRNL               equ 0x0100          ; termios_t.iflag: CR typed is read as NL (Enter reads as 0Ah)
OPOST               equ 0x0001          ; termios_t.oflag: output is processed,
ONLCR               equ 0x0004          ;   a newline going out as CR LF
CBAUD               equ 0o010017        ; termios_t.cflag: the speed's bits (Linux's B* numbers)
B1200               equ 0o000011
B2400               equ 0o000013
B4800               equ 0o000014
B9600               equ 0o000015
B19200              equ 0o000016
B38400              equ 0o000017
B57600              equ 0o010001
B115200             equ 0o010002
CS8                 equ 0o000060        ;   eight bits a character
CREAD               equ 0o000200        ;   the receiver is on
CLOCAL              equ 0o004000        ;   no modem lines
; termios_t.cc: the special characters (0 turns one off) and the non-canonical read's VMIN and VTIME.
VINTR               equ 0               ; Ctrl+C: SIGINT to the foreground group
VQUIT               equ 1               ; Ctrl+\ (1Ch): SIGQUIT
VERASE              equ 2               ; Backspace (08h): erase a character
VKILL               equ 3               ; Ctrl+U: erase the line
VEOF                equ 4               ; Ctrl+D: end of file (a read of what is typed, without waiting for Enter)
VTIME               equ 5               ; tenths of a second a non-canonical read waits (below)
VMIN                equ 6               ; bytes a non-canonical read waits for
VSUSP               equ 10              ; Ctrl+Z: SIGTSTP
TTY_CC_KEPT         equ 11              ; perdiaOS keeps c_cc[0] to c_cc[10] (VSTART, VSTOP and VSWTC are not used)

; Linux's struct termios (i386): 36 bytes.
struc termios_t
    .iflag      resd 1
    .oflag      resd 1
    .cflag      resd 1
    .lflag      resd 1
    .line       resb 1
    .cc         resb 19
endstruc

; A process as /dev/procs gives it (docs/PROCESSES.md): one record per process, read by /bin/ps and /bin/btop. The
; first record is the idle one, pid 0: its ticks are those the CPU rested (no process runnable); ps leaves it out.
PROC_NAME_MAX       equ 16              ; the program's name (its file's last name), its zero included
PROC_IDLE_PID       equ 0               ; the idle record's pid
struc procinfo_t
    .pid        resw 1
    .ppid       resw 1
    .pgid       resw 1
    .state      resb 1                  ; 'R' runnable or running, 'S' sleeping, 'T' stopped, 'Z' ended, not yet waited for
    .tty        resb 1                  ; its controlling terminal: n of /dev/ttyn (0: none)
    .name       resb PROC_NAME_MAX
    .ticks      resd 1                  ; the CPU time it has had, in jiffies (HZ a second): Linux's utime + stime
    .mem        resw 1                  ; its memory in KB, rounded up (0 for a zombie): the block of its image
endstruc

; The memory map as /dev/memmap gives it (kernel/proc/mem.inc; docs/PROCESSES.md, "Memory"): one record per block,
; in address order, covering all of memory from 0. A UNIT is 256 bytes: a block's first unit is its physical
; address >> 8. Its owner is a process's pid (1 to 7FFFh), or one of these:
MEM_UNIT_BYTES      equ 256
MEM_OWNER_FREE      equ 0               ; free memory
MEM_OWNER_LIBS      equ 0xFFF0          ; a shared library (kernel/proc/lib.inc)
MEM_OWNER_TMP       equ 0xFFF1          ; the files of /tmp (kernel/fs/ramfs.inc)
MEM_OWNER_STORAGE   equ 0xFFF2          ; the storage segment's code (kernel/storage/gate.inc)
MEM_OWNER_CACHE     equ 0xFFF3          ; the block cache's buffers (kernel/storage/bcache.inc)
MEM_OWNER_LOW       equ 0xFFF8          ; the interrupt vectors, the BIOS's data, tty1's grid
MEM_OWNER_KERNEL    equ 0xFFF9          ; the kernel's segment
MEM_OWNER_PROCS     equ 0xFFFA          ; the process area: kernel stacks, LDTs
MEM_OWNER_TABLES    equ 0xFFFB          ; the kernel's tables, and the BIOS's last KB
MEM_OWNER_ROM       equ 0xFFFC          ; video memory and the ROMs
MEM_OWNER_NONE      equ 0xFFFD          ; no memory there
struc memblock_t
    .base       resw 1                  ; its first unit
    .size       resw 1                  ; units
    .owner      resw 1
endstruc

; The block cache's counts, as /dev/blkstat gives them (kernel/storage/bcache.inc, bcache_stat; docs/STORAGE.md,
; "The counts"; /bin/blkstat prints them). The 32-bit counts run from the start.
struc blkstat_t
    .hits       resd 1                  ; blocks asked for and found in the cache
    .misses     resd 1                  ; blocks asked for and not found: each read from a drive with its run
    .reads      resd 1                  ; reads issued to the drives (a run of sectors is one)
    .sectors    resd 1                  ; sectors read
    .writes     resd 1                  ; writes issued (step 11c)
    .written    resd 1                  ; sectors written
    .buffers    resw 1                  ; buffers in the cache
    .used       resw 1                  ; buffers holding a block
    .dirty      resw 1                  ; buffers changed and not yet written
    .block_size resw 1                  ; a buffer's bytes
endstruc

; struct sysinfo, as Linux lays it out on i386 (64 bytes; "long" is 32 bits). The structures are named with "_t"
; so that their names stay free for the C library's routines (user/libc: sysinfo, uname).
struc sysinfo_t
    .uptime     resd 1                  ; seconds since boot
    .loads      resd 3
    .totalram   resd 1                  ; perdiaOS: conventional memory, in mem_unit
    .freeram    resd 1
    .sharedram  resd 1                  ; perdiaOS: the shared libraries' memory, in mem_unit
    .bufferram  resd 1
    .totalswap  resd 1
    .freeswap   resd 1
    .procs      resw 1
    .pad        resw 1
    .totalhigh  resd 1                  ; perdiaOS: extended memory (above 1 MB), in mem_unit
    .freehigh   resd 1
    .mem_unit   resd 1                  ; the size of the units above, in bytes (perdiaOS: 1024)
    .fpu        resb 1                  ; perdiaOS: 1 when the machine has a floating-point unit (Linux: padding)
    .reserved   resb 7
endstruc

; struct timespec, as Linux lays it out on i386 (8 bytes): a time, or a length of time.
struc timespec_t
    .tv_sec     resd 1                  ; seconds
    .tv_nsec    resd 1                  ; and nanoseconds (0 to 999 999 999)
endstruc
NSEC_PER_SEC        equ 1000000000

; struct timeval, as Linux lays it out on i386 (8 bytes): a time, in seconds and microseconds (gettimeofday).
struc timeval_t
    .tv_sec     resd 1                  ; seconds since 1970-01-01 00:00:00 UTC
    .tv_usec    resd 1                  ; and microseconds (0 to 999 999)
endstruc
USEC_PER_SEC        equ 1000000

; struct timezone (8 bytes): gettimeofday fills it with zeros (perdiaOS keeps UTC); settimeofday ignores it.
struc timezone_t
    .tz_minuteswest resd 1
    .tz_dsttime resd 1
endstruc

; stat's st_mode: the kind of file (the bits of S_IFMT), then the permissions; Linux's values.
S_IFMT              equ 0o170000
S_IFSOCK            equ 0o140000
S_IFLNK             equ 0o120000
S_IFREG             equ 0o100000
S_IFBLK             equ 0o060000
S_IFDIR             equ 0o040000
S_IFCHR             equ 0o020000
S_IFIFO             equ 0o010000

; getdents' d_type: the kind of file, from the entry alone (Linux's values).
DT_UNKNOWN          equ 0
DT_FIFO             equ 1
DT_CHR              equ 2
DT_DIR              equ 4
DT_BLK              equ 6
DT_REG              equ 8
DT_LNK              equ 10
DT_SOCK             equ 12

; Linux's struct linux_dirent, as getdents fills it: then the name, its zero, padding, and d_type in the last byte.
struc dirent_t
    .ino        resd 1
    .off        resd 1
    .reclen     resw 1
    .name       resb 1
endstruc

; Linux's struct stat on i386: 64 bytes (stat, lstat, fstat).
struc stat_t
    .dev        resd 1                  ; the device the file is on (major * 256 + minor)
    .ino        resd 1
    .mode       resw 1
    .nlink      resw 1
    .uid        resw 1
    .gid        resw 1
    .rdev       resd 1                  ; a device file: the device it stands for
    .size       resd 1
    .blksize    resd 1
    .blocks     resd 1                  ; in 512-byte units, as on Linux
    .atime      resd 1                  ; last read, last written and last changed, in UNIX time (seconds since
    .atime_nsec resd 1                  ; 1970-01-01 UTC); each with its nanoseconds, always 0 here
    .mtime      resd 1
    .mtime_nsec resd 1
    .ctime      resd 1
    .ctime_nsec resd 1
    .unused     resd 2
endstruc

; struct new_utsname, as Linux lays it out: six strings of 65 bytes.
UTS_FIELD           equ 65
struc utsname_t
    .sysname    resb UTS_FIELD
    .nodename   resb UTS_FIELD
    .release    resb UTS_FIELD
    .version    resb UTS_FIELD
    .machine    resb UTS_FIELD
    .domainname resb UTS_FIELD
endstruc
