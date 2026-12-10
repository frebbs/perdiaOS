/* user/include/errno.h: errno for C programs, and the error numbers (perdia_errno.h, made from kernel/syscall/errno.inc).
 *
 * The system calls of sys.h give -errno and leave errno alone. errno is one variable of the program (user/crt/errno.c)
 * that the library's own routines set (malloc: ENOMEM) and that a program may set from a call's result with
 * perdia_errno(): "if (perdia_errno(open(path, O_RDONLY, 0)) < 0) fprintf(stderr, ...errno...)".
 */
#ifndef ERRNO_H
#define ERRNO_H

#include "perdia_errno.h"

extern int errno;

/* perdia_errno: for a system call's RESULT, keep it when it is 0 or more; when it is -errno, set errno and give -1. */
int perdia_errno(int result);

/* strerror: the text of an error number ("No such file or directory"), the kernel's own wording; "Unknown error" for one it has none for. */
const char *strerror(int number);

#endif
