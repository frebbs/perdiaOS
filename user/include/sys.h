/* user/include/sys.h: the system calls, for C programs: INT 80h with the registers docs/CONVENTIONS.md gives.
 *
 * A C program reaches the kernel the way an assembly program does: the call's number in AX, its arguments in BX,
 * CX, DX, SI, DI, the result in AX, an error as a negative number (-ENOENT), as 32-bit Linux returns it. There is
 * no errno variable: a call's result is tested for < 0. Each call is a "#pragma aux" of Open Watcom, which tells the
 * compiler to put the arguments in those registers and to write the call's instructions in place (no routine is
 * called): "parm [bx] [cx] [dx]" names the registers of the arguments, "value [ax]" the result's, "modify exact"
 * the registers the call changes (the kernel keeps every other). The instructions are given as bytes,
 * SYS_CALL(n): B8h n 00h is "mov ax, n" (for a call number below 256) and CDh 80h is "int 80h". A call numbered 256
 * or more has two bytes to write: SYS_CALL16(n) takes them from the NAME_LO and NAME_HI that tools/inc2h.py makes
 * of each SYS_ number. A call with a 32-bit argument takes its two words as two parameters of the raw pragma, and a
 * C routine of the helper library splits the long (lseek, user/crt/lseek.c): the pragma's register pairs for a long
 * put the low word first, the opposite of the kernel's DX:CX.
 *
 * The numbers and constants (SYS_write, O_RDONLY, ENOENT, S_IFDIR ...) are those of the kernel's own files,
 * kernel/syscall/calls.inc and errno.inc, turned into C headers by the build (tools/inc2h.py), and so are the
 * structures of calls.inc (stat_t, dirent_t, utsname_t, sysinfo_t ...: packed, their fields' names those of the
 * kernel's struc blocks, their sizes checked when the header is compiled). A failed call gives -errno; errno.h has
 * errno and perdia_errno() for a program that wants the C way.
 */
#ifndef SYS_H
#define SYS_H

#include <stddef.h>
#include "perdia_calls.h"
#include "perdia_errno.h"

#define SYS_CALL(n) 0xb8 n 0x00 0xcd 0x80       /* mov ax, n; int 80h */
#define SYS_CALL16(n) 0xb8 n##_LO n##_HI 0xcd 0x80  /* the same for a call number of up to 16 bits */

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

extern char **environ;                  /* the environment's list of strings (user/crt/crt0.asm) */

/* stat, fstat and getdents use stat_t and dirent_t (perdia_calls.h, made from the structures of calls.inc). */

/* /dev/blkstat's one record: the block cache's counts (blkstat_t in kernel/syscall/calls.inc; docs/STORAGE.md). */
struct blkstat {
    unsigned long hits;                 /* blocks found in the cache */
    unsigned long misses;               /* blocks not found: each read from a drive with its run */
    unsigned long reads;                /* reads issued to the drives */
    unsigned long sectors;              /* sectors read */
    unsigned long writes;               /* writes issued (none until pfs is written) */
    unsigned long written;              /* sectors written */
    unsigned short buffers;             /* buffers in the cache */
    unsigned short used;                /* buffers holding a block */
    unsigned short dirty;               /* buffers changed and not yet written */
    unsigned short block_size;          /* a buffer's bytes */
};
typedef char sys_blkstat_is_32_bytes[sizeof(struct blkstat) == 32 ? 1 : -1];

/* clock_gettime: Linux's struct timespec on i386, 8 bytes. */
struct timespec {
    unsigned long tv_sec;
    unsigned long tv_nsec;              /* 0 to 999 999 999 */
};

#define S_ISDIR(mode) (((mode) & S_IFMT) == S_IFDIR)
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)

/* wait4's status, as Linux encodes it: the exit code times 256, or the signal that ended the process. */
#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) ((int)((status) >> 8) & 0xff)
#define WTERMSIG(status) ((int)(status) & 0x7f)

int read(int fd, void *buf, unsigned count);
#pragma aux read = SYS_CALL(SYS_read) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int write(int fd, const void *buf, unsigned count);
#pragma aux write = SYS_CALL(SYS_write) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int open(const char *path, int flags, int mode);
#pragma aux open = SYS_CALL(SYS_open) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int close(int fd);
#pragma aux close = SYS_CALL(SYS_close) parm [bx] value [ax] modify exact [ax];

int ioctl(int fd, int request, void *arg);
#pragma aux ioctl = SYS_CALL(SYS_ioctl) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int getdents(int fd, void *buf, unsigned count);
#pragma aux getdents = SYS_CALL(SYS_getdents) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int stat(const char *path, stat_t *st);
#pragma aux stat = SYS_CALL(SYS_stat) parm [bx] [cx] value [ax] modify exact [ax];

int fstat(int fd, stat_t *st);
#pragma aux fstat = SYS_CALL(SYS_fstat) parm [bx] [cx] value [ax] modify exact [ax];

int clock_gettime(int clock, struct timespec *tp);   /* CLOCK_MONOTONIC: the time since the start */
#pragma aux clock_gettime = SYS_CALL16(SYS_clock_gettime) parm [bx] [cx] value [ax] modify exact [ax];

int fork(void);
#pragma aux fork = SYS_CALL(SYS_fork) value [ax] modify exact [ax];

/* poll: wait until one of N descriptors has what FDS asks (POLLIN...), or TIMEOUT milliseconds (-1: for ever). Gives
 * how many have something, 0 at the timeout, or -errno. */
int poll(pollfd_t *fds, unsigned n, int timeout);
#pragma aux poll = SYS_CALL(SYS_poll) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int execve(const char *path, char *const argv[], char *const envp[]);
#pragma aux execve = SYS_CALL(SYS_execve) parm [bx] [cx] [dx] value [ax] modify exact [ax];

/* waitpid: wait4(pid, status, options, no rusage). The kernel writes the status as 4 bytes: a long. */
int waitpid(int pid, long *status, int options);
#pragma aux waitpid = 0x31 0xf6 SYS_CALL(SYS_wait4) parm [bx] [cx] [dx] value [ax] modify exact [ax si];

/* lseek: move a descriptor's position: the new position comes back, or -errno as a long. The kernel takes the offset
 * in DX:CX (DX the high word) and whence in SI, and gives the position in DX:AX (an error is -errno in AX and -1 in
 * DX). The routine is in user/crt/lseek.c, which splits the long into the two words the raw call takes, since
 * Open Watcom's "parm [dx cx]" for a long puts the LOW word in the first register named, whichever way round they
 * are written. */
long lseek(int fd, long offset, int whence);
long lseek_words(int fd, unsigned high, unsigned low, int whence);
#pragma aux lseek_words = SYS_CALL(SYS_lseek) parm [bx] [dx] [cx] [si] value [dx ax] modify exact [ax dx];

/* brk: set the break (the segment's size, kernel/syscall/sys_brk.inc); 0 asks for it. Gives the break now: the new
 * one, or the old when it could not be moved. */
unsigned brk(unsigned addr);
#pragma aux brk = SYS_CALL(SYS_brk) parm [bx] value [ax] modify exact [ax];

int getpid(void);
#pragma aux getpid = SYS_CALL(SYS_getpid) value [ax] modify exact [ax];

void _exit(int status);
#pragma aux _exit = SYS_CALL(SYS_exit) parm [bx] aborts;

int kill(int pid, int sig);
#pragma aux kill = SYS_CALL(SYS_kill) parm [bx] [cx] value [ax] modify exact [ax];

/* sigaction: a signal's action as Linux's struct old_sigaction: the handler (a function of the program, void
   h(int sig): Watcom passes SIG in AX), then the mask, the flags (SA_RESTART ...) and an unused restorer, as longs. */
int sigaction(int sig, const void *act, void *oldact);
#pragma aux sigaction = SYS_CALL(SYS_sigaction) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int sigprocmask(int how, const long *set, long *oldset);
#pragma aux sigprocmask = SYS_CALL(SYS_sigprocmask) parm [bx] [cx] [dx] value [ax] modify exact [ax];

int setsid(void);
#pragma aux setsid = SYS_CALL(SYS_setsid) value [ax] modify exact [ax];

/* fcntl: F_DUPFD, F_GETFD and F_SETFD (FD_CLOEXEC), F_GETFL. */
int fcntl(int fd, int cmd, int arg);
#pragma aux fcntl = SYS_CALL(SYS_fcntl) parm [bx] [cx] [dx] value [ax] modify exact [ax];

/* The calls that change a disk's files (a pfs volume mounted read-write: docs/PFS.md; kernel/fs/vfs_pfs.inc). */
int unlink(const char *path);
#pragma aux unlink = SYS_CALL(SYS_unlink) parm [bx] value [ax] modify exact [ax];

int rename(const char *from, const char *to);
#pragma aux rename = SYS_CALL(SYS_rename) parm [bx] [cx] value [ax] modify exact [ax];

int mkdir(const char *path, int mode);
#pragma aux mkdir = SYS_CALL(SYS_mkdir) parm [bx] [cx] value [ax] modify exact [ax];

int rmdir(const char *path);
#pragma aux rmdir = SYS_CALL(SYS_rmdir) parm [bx] value [ax] modify exact [ax];

int link(const char *from, const char *to);
#pragma aux link = SYS_CALL(SYS_link) parm [bx] [cx] value [ax] modify exact [ax];

int symlink(const char *target, const char *path);
#pragma aux symlink = SYS_CALL(SYS_symlink) parm [bx] [cx] value [ax] modify exact [ax];

int chmod(const char *path, int mode);
#pragma aux chmod = SYS_CALL(SYS_chmod) parm [bx] [cx] value [ax] modify exact [ax];

/* utime: a file's access and modification times (UNIX times), or both now when TIMES is 0. */
struct utimbuf {
    unsigned long actime;
    unsigned long modtime;
};
int utime(const char *path, const struct utimbuf *times);
#pragma aux utime = SYS_CALL(SYS_utime) parm [bx] [cx] value [ax] modify exact [ax];

/* truncate_words: truncate(path, length) with the length's two words, the high one in DX as lseek takes it. */
int truncate_words(const char *path, unsigned high, unsigned low);
#pragma aux truncate_words = SYS_CALL(SYS_truncate) parm [bx] [dx] [cx] value [ax] modify exact [ax];

/* mount: mount the pfs volume on the block device SOURCE on the directory TARGET (TYPE "pfs"; FLAGS MS_RDONLY or 0);
 * umount: take the volume mounted on TARGET out (written and marked clean first). kernel/fs/vfs_mount.inc. */
int mount(const char *source, const char *target, const char *type, int flags);
#pragma aux mount = SYS_CALL(SYS_mount) parm [bx] [cx] [dx] [si] value [ax] modify exact [ax];

int umount(const char *target);
#pragma aux umount = SYS_CALL(SYS_umount) parm [bx] value [ax] modify exact [ax];

/* time: the time now, in UNIX time (seconds since 1970-01-01 UTC); also at T when T is not 0. */
unsigned long time(unsigned long *t);
#pragma aux time = SYS_CALL(SYS_time) parm [bx] value [dx ax] modify exact [ax dx];

int sync(void);
#pragma aux sync = SYS_CALL(SYS_sync) value [ax] modify exact [ax];

/* reboot: restart (REBOOT_CMD_RESTART) or halt (REBOOT_CMD_HALT) once the pfs volumes are written and marked clean;
 * it comes back only with -EINVAL, for another command. */
int reboot(int command);
#pragma aux reboot = SYS_CALL(SYS_reboot) parm [bx] value [ax] modify exact [ax];

int fsync(int fd);
#pragma aux fsync = SYS_CALL(SYS_fsync) parm [bx] value [ax] modify exact [ax];

#endif
