; user/libc/syscalls.inc: the system calls, as routines a program calls.
;
; Job: one small routine per system call, so a program writes "call write" rather than loading AX and executing
; INT 80h itself. Each takes the call's arguments in the registers the call uses (BX, CX, DX, ...) and returns its
; result in AX, with CF set when AX is -errno (docs/CONVENTIONS.md, "System calls"). Every other register is kept.
; The names are the C library's. They keep no variables (the shared library has none: docs/LIBRARIES.md).

        section .text

; syscall_return: set CF when AX holds -errno (a negative number), clear it otherwise. Shared tail of the wrappers.
;   in:  AX = what INT 80h returned
;   out: CF set when AX < 0
syscall_return:
        test ax, ax
        js .error
        clc
        ret
.error: stc
        ret

; read: read(fd, buffer, count).
;   in:  BX = fd, CX = buffer, DX = count
;   out: AX = bytes read, or -errno with CF set
read:
        mov ax, SYS_read
        int SYSCALL_VECTOR
        jmp syscall_return

; write: write(fd, buffer, count).
;   in:  BX = fd, CX = buffer, DX = count
;   out: AX = bytes written, or -errno with CF set
write:
        mov ax, SYS_write
        int SYSCALL_VECTOR
        jmp syscall_return

; uname: uname(buffer).
;   in:  BX = a struct utsname (390 bytes)
;   out: AX = 0, or -errno with CF set
uname:
        mov ax, SYS_uname
        int SYSCALL_VECTOR
        jmp syscall_return

; brk: brk(addr): make the program's segment addr bytes long, as UNIX's brk sets the end of its data (the kernel
; zeroes what it adds: kernel/syscall/sys_brk.inc). brk(0) asks for the size. It may not go below the size execve
; gave, nor above 65 520 bytes.
;   in:  BX = the new size (0: only ask)
;   out: AX = the size; or AX = -ENOMEM with CF set when it could not be made BX
brk:
        mov ax, SYS_brk
        int SYSCALL_VECTOR
        test bx, bx
        jz .done                        ; (CF clear)
        cmp ax, bx
        je .done
        mov ax, -ENOMEM
        stc
        ret
.done:  clc
        ret

; sysinfo: sysinfo(buffer).
;   in:  BX = a struct sysinfo (64 bytes)
;   out: AX = 0, or -errno with CF set
sysinfo:
        mov ax, SYS_sysinfo
        int SYSCALL_VECTOR
        jmp syscall_return

; ioctl: ioctl(fd, request, argument): a request to the device behind a descriptor.
;   in:  BX = the descriptor, CX = the request (TIOCGPGRP, TIOCSPGRP, VT_ACTIVATE ...), DX = its argument
;   out: AX = 0 (or the request's result), or -errno with CF set
ioctl:
        mov ax, SYS_ioctl
        int SYSCALL_VECTOR
        jmp syscall_return

; reboot: reboot(command); does not return when it works.
;   in:  BX = REBOOT_CMD_RESTART or REBOOT_CMD_HALT
;   out: AX = -errno with CF set
reboot:
        mov ax, SYS_reboot
        int SYSCALL_VECTOR
        jmp syscall_return

; nanosleep: nanosleep(req, rem): wait for the time in a struct timespec.
;   in:  BX = the time (struct timespec: seconds, nanoseconds), CX = rem (not written by perdiaOS)
;   out: AX = 0, or -errno with CF set
nanosleep:
        mov ax, SYS_nanosleep
        int SYSCALL_VECTOR
        jmp syscall_return

; poll: poll(fds, nfds, timeout): wait until one of some descriptors is ready (a read would not wait), or for a
; time. A timeout of 0 only looks, and never sleeps.
;   in:  BX = a table of NFDS struct pollfd (each: the descriptor, the events wanted; the kernel writes revents),
;        CX = nfds, DX = the timeout in milliseconds (negative: no timeout)
;   out: AX = how many entries have events (0: the time ran out), or -errno with CF set
poll:
        mov ax, SYS_poll
        int SYSCALL_VECTOR
        jmp syscall_return

; times: times(buffer): the kernel's count of clock ticks (jiffies, HZ a second) since it started. The count has
; 32 bits and comes back in DX:AX, as time's does; perdiaOS does not fill the struct tms (TECH_DEBT.md, TD-084). It
; never fails, so CF is always clear. TIMES is also NASM's word for repeating a line: the label is written $times,
; the "$" telling NASM that a name follows, and is called as "call $times".
;   in:  BX = a struct tms, or 0
;   out: DX:AX = the jiffies
$times:
        mov ax, SYS_times
        int SYSCALL_VECTOR
        clc
        ret

; clock_gettime: clock_gettime(clock, tp): the time since the kernel started, to about a microsecond, as a struct
; timespec (seconds, nanoseconds); CLOCK_MONOTONIC is the only clock (kernel/syscall/sys_clock.inc).
;   in:  BX = the clock (CLOCK_MONOTONIC), CX = tp
;   out: AX = 0, or -errno with CF set
clock_gettime:
        mov ax, SYS_clock_gettime
        int SYSCALL_VECTOR
        jmp syscall_return

; open: open(path, flags).
;   in:  BX = the path, CX = the flags (O_RDONLY ...)
;   out: AX = the new descriptor, or -errno with CF set
open:
        mov ax, SYS_open
        int SYSCALL_VECTOR
        jmp syscall_return

; close: close(fd).
;   in:  BX = the descriptor
;   out: AX = 0, or -errno with CF set
close:
        mov ax, SYS_close
        int SYSCALL_VECTOR
        jmp syscall_return

; getdents: getdents(fd, buffer, count): directory entries as struct linux_dirent records.
;   in:  BX = the descriptor, CX = the buffer, DX = its size
;   out: AX = the bytes filled (0 at the end), or -errno with CF set
getdents:
        mov ax, SYS_getdents
        int SYSCALL_VECTOR
        jmp syscall_return

; stat: stat(path, buffer).
;   in:  BX = the path, CX = a struct stat (64 bytes)
;   out: AX = 0, or -errno with CF set
stat:
        mov ax, SYS_stat
        int SYSCALL_VECTOR
        jmp syscall_return

; fstat: fstat(fd, buffer).
;   in:  BX = the descriptor, CX = a struct stat (64 bytes)
;   out: AX = 0, or -errno with CF set
fstat:
        mov ax, SYS_fstat
        int SYSCALL_VECTOR
        jmp syscall_return

; chdir: chdir(path): make a directory the current one.
;   in:  BX = the path
;   out: AX = 0, or -errno with CF set
chdir:
        mov ax, SYS_chdir
        int SYSCALL_VECTOR
        jmp syscall_return

; getcwd: getcwd(buffer, size): the current directory's absolute path, as the system call gives it.
;   in:  BX = the buffer, CX = its size
;   out: AX = the bytes written with the zero, or -errno with CF set (-ERANGE: the buffer is too small)
getcwd:
        mov ax, SYS_getcwd
        int SYSCALL_VECTOR
        jmp syscall_return

; getpid: getpid(): the calling process's number.
;   in:  nothing
;   out: AX = the pid
getpid:
        mov ax, SYS_getpid
        int SYSCALL_VECTOR
        jmp syscall_return

; fork: fork(): a new process, this one's child, with a copy of its memory, going on from here too.
;   in:  nothing
;   out: AX = 0 in the child, the child's pid in the parent; or -errno with CF set (-EAGAIN: the process table is
;        full; -ENOMEM: no memory)
fork:
        mov ax, SYS_fork
        int SYSCALL_VECTOR
        jmp syscall_return

; getppid: getppid(): the parent's pid.
;   in:  nothing
;   out: AX = the parent's pid
getppid:
        mov ax, SYS_getppid
        int SYSCALL_VECTOR
        jmp syscall_return

; kill: kill(pid, sig): send a signal to a process (pid > 0), to this one's process group (0), to a group (-group)
; or to every process but init and this one (-1).
;   in:  BX = pid, CX = the signal (SIGTERM, SIGKILL, SIGINT ...; 0 only checks that the process is there)
;   out: AX = 0, or -errno with CF set (-ESRCH: no such process)
kill:
        mov ax, SYS_kill
        int SYSCALL_VECTOR
        jmp syscall_return

; signal: signal(sig, handler): ignore a signal (SIG_IGN), take its default action again (SIG_DFL), or have a
; routine of the program called for it, once (a handler: kernel/syscall/sig_deliver.inc says how it is called).
;   in:  BX = the signal, CX = SIG_DFL, SIG_IGN or the handler
;   out: AX = the handler it had, or -errno with CF set
signal:
        mov ax, SYS_signal
        int SYSCALL_VECTOR
        jmp syscall_return

; sigaction: sigaction(sig, act, oldact): read and set a signal's action, as a struct sigaction (sigaction_t:
; the handler, the signals to block while it runs, SA_ flags). A handler is a routine of the program's own code: it
; gets the signal in AX (and on the stack, as C's cdecl passes it), may change any register, and returns with RET.
;   in:  BX = the signal, CX = the new action (0: none), DX = where the old one goes (0: nowhere)
;   out: AX = 0, or -errno with CF set
sigaction:
        mov ax, SYS_sigaction
        int SYSCALL_VECTOR
        jmp syscall_return

; sigprocmask: sigprocmask(how, set, oldset): block or unblock signals (a 32-bit mask, bit n for signal n).
;   in:  BX = SIG_BLOCK, SIG_UNBLOCK or SIG_SETMASK, CX = the set (0: none), DX = where the old mask goes (0: nowhere)
;   out: AX = 0, or -errno with CF set
sigprocmask:
        mov ax, SYS_sigprocmask
        int SYSCALL_VECTOR
        jmp syscall_return

; setsid: setsid(): a new session and process group, led by this process, with no controlling terminal.
;   in:  nothing
;   out: AX = the session, or -errno with CF set (-EPERM: this process leads a group already)
setsid:
        mov ax, SYS_setsid
        int SYSCALL_VECTOR
        jmp syscall_return

; fcntl: fcntl(fd, cmd, arg): F_DUPFD, F_GETFD and F_SETFD (FD_CLOEXEC), F_GETFL.
;   in:  BX = the descriptor, CX = the command, DX = its argument
;   out: AX = the answer, or -errno with CF set
fcntl:
        mov ax, SYS_fcntl
        int SYSCALL_VECTOR
        jmp syscall_return

; setpgid: setpgid(pid, pgid): put this process (pid 0) or a child in a process group (0: the process's own pid).
;   in:  BX = pid, CX = pgid
;   out: AX = 0, or -errno with CF set
setpgid:
        mov ax, SYS_setpgid
        int SYSCALL_VECTOR
        jmp syscall_return
; tcsetpgrp: tcsetpgrp(fd, pgrp): make a process group the terminal's foreground group (the one Ctrl+C reaches),
; through ioctl(TIOCSPGRP), as the C library does.
;   in:  BX = the terminal's descriptor, CX = the group
;   out: AX = 0, or -errno with CF set
tcsetpgrp:
        push cx
        push dx
        xor dx, dx
        push dx                         ; the int ioctl reads, on the stack: its high word 0,
        push cx                         ; its low word the group (SS = DS: SP is its address)
        mov dx, sp
        mov cx, TIOCSPGRP
        call ioctl
        pop dx                          ; (POP keeps CF)
        pop dx
        pop dx
        pop cx
        ret

; tcgetattr: tcgetattr(fd, termios): the terminal's modes, through ioctl(TCGETS), as the C library does.
;   in:  BX = the terminal's descriptor, CX = a termios_t (36 bytes)
;   out: AX = 0, or -errno with CF set (-ENOTTY: not a terminal)
tcgetattr:
        push cx
        push dx
        mov dx, cx
        mov cx, TCGETS
        call ioctl
        pop dx
        pop cx
        ret

; tcsetattr: tcsetattr(fd, action, termios): set the terminal's modes, through ioctl(TCSETS + action).
;   in:  BX = the terminal's descriptor, CX = the action (TCSANOW, TCSADRAIN, TCSAFLUSH), DX = a termios_t
;   out: AX = 0, or -errno with CF set
tcsetattr:
        push cx
        add cx, TCSETS
        call ioctl
        pop cx
        ret

; sched_yield: sched_yield(): let the other processes run first.
;   in:  nothing
;   out: AX = 0
sched_yield:
        mov ax, SYS_sched_yield
        int SYSCALL_VECTOR
        jmp syscall_return

; vfork: vfork(): as fork, but this process (the parent) sleeps until the child calls execve or _exit. On Linux
; the child borrows the parent's memory and stack, so it must not return from the routine that called vfork: this
; routine keeps its own return address in DX, not on the stack. (perdiaOS gives the child a copy, so it would not
; matter there; the habit is kept.)
;   in:  nothing
;   out: AX = 0 in the child, the child's pid in the parent; or -errno with CF set. DX is lost.
vfork:
        pop dx                          ; the return address: the child will write over this stack slot
        mov ax, SYS_vfork
        int SYSCALL_VECTOR
        push dx
        jmp syscall_return

; execve: execve(path, argv, envp): replace this process's program with the one in a file.
;   in:  BX = the path, CX = argv, DX = envp (each a list of string offsets ending with 0)
;   out: only when it failed: AX = -errno with CF set
execve:
        mov ax, SYS_execve
        int SYSCALL_VECTOR
        jmp syscall_return

; _exit: _exit(code): end this process; its parent's wait4 gets the code. Does not return.
;   in:  BX = the exit code (0 to 255; 0 means success)
_exit:
        mov ax, SYS_exit
        int SYSCALL_VECTOR
        jmp _exit                       ; (exit does not come back)

; wait4: wait4(pid, status, options, rusage): collect a child that has ended.
;   in:  BX = the child's pid (-1: any), CX = an int (4 bytes) for its status, or 0; DX = options; SI = rusage, or 0
;   out: AX = the child's pid, or -errno with CF set
wait4:
        mov ax, SYS_wait4
        int SYSCALL_VECTOR
        jmp syscall_return

; time: time(t): the seconds since 1970-01-01 00:00:00 UTC. The number has 32 bits: it comes back in DX:AX (DX the
; high word, as a 16-bit C compiler returns a long), and is also stored at t when t is not 0. It never fails, so CF
; is always clear (a time whose low word looks negative is not an error).
;   in:  BX = t (a 4-byte time_t), or 0
;   out: DX:AX = the time
time:
        mov ax, SYS_time
        int SYSCALL_VECTOR
        clc
        ret

; stime: stime(t): set the clock to the time at t.
;   in:  BX = t (a 4-byte time_t: seconds since 1970-01-01 00:00:00 UTC)
;   out: AX = 0, or -errno with CF set
stime:
        mov ax, SYS_stime
        int SYSCALL_VECTOR
        jmp syscall_return

; gettimeofday: gettimeofday(tv, tz): the time, as a struct timeval (and a struct timezone of zeros).
;   in:  BX = tv (or 0), CX = tz (or 0)
;   out: AX = 0, or -errno with CF set
gettimeofday:
        mov ax, SYS_gettimeofday
        int SYSCALL_VECTOR
        jmp syscall_return

; settimeofday: settimeofday(tv, tz): set the clock to the time in a struct timeval (tz is ignored).
;   in:  BX = tv (or 0: nothing is set), CX = tz
;   out: AX = 0, or -errno with CF set
settimeofday:
        mov ax, SYS_settimeofday
        int SYSCALL_VECTOR
        jmp syscall_return

; lstat: lstat(path, buffer): stat, but of a symbolic link itself when the path ends in one.
;   in:  BX = the path, CX = a struct stat (64 bytes)
;   out: AX = 0, or -errno with CF set
lstat:
        mov ax, SYS_lstat
        int SYSCALL_VECTOR
        jmp syscall_return

; readlink: readlink(path, buffer, size): a symbolic link's target (no zero is added).
;   in:  BX = the path, CX = the buffer, DX = its size
;   out: AX = the bytes written, or -errno with CF set
readlink:
        mov ax, SYS_readlink
        int SYSCALL_VECTOR
        jmp syscall_return

; mount: mount(source, target, type, flags, data): mount a file system (perdiaOS: a pfs floppy, read-only).
;   in:  BX = the source (a block device: "/dev/fd1"), CX = the target directory, DX = the type ("pfs");
;        SI = flags, DI = data (not read by perdiaOS)
;   out: AX = 0, or -errno with CF set
mount:
        mov ax, SYS_mount
        int SYSCALL_VECTOR
        jmp syscall_return

; umount: umount(target): unmount the file system mounted on a directory.
;   in:  BX = the directory
;   out: AX = 0, or -errno with CF set
umount:
        mov ax, SYS_umount
        int SYSCALL_VECTOR
        jmp syscall_return

; dup: dup(fd): another descriptor, the lowest free, for the same open file.
;   in:  BX = the descriptor
;   out: AX = the new descriptor, or -errno with CF set
dup:
        mov ax, SYS_dup
        int SYSCALL_VECTOR
        jmp syscall_return

; dup2: dup2(oldfd, newfd): newfd becomes another descriptor for oldfd's open file (what it named is closed first).
;   in:  BX = oldfd, CX = newfd
;   out: AX = newfd, or -errno with CF set
dup2:
        mov ax, SYS_dup2
        int SYSCALL_VECTOR
        jmp syscall_return

; pipe: pipe(fds): a pipe; fds[0] its read end, fds[1] its write end (two ints, 4 bytes each).
;   in:  BX = fds
;   out: AX = 0, or -errno with CF set
pipe:
        mov ax, SYS_pipe
        int SYSCALL_VECTOR
        jmp syscall_return
