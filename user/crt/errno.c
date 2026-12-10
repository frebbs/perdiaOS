/* user/crt/errno.c: errno and strerror for C programs.
 *
 * The kernel's system calls give -errno (user/include/sys.h); C code expects the number in a variable. errno is
 * that variable, one for the program (there are no threads), and perdia_errno() fills it from a call's result.
 * strerror gives the kernel's own words for the numbers a program is likely to meet: the list is the one the
 * assembly library prints errors with (user/libc/errors.inc), without its table of unused numbers.
 */
#include <errno.h>

int errno;

/* perdia_errno: RESULT when it is 0 or more; else set errno to the error it holds (-RESULT) and give -1. */
int perdia_errno(int result)
{
    if (result >= 0)
        return result;
    errno = -result;
    return -1;
}

static const struct {
    int number;
    const char *text;
} messages[] = {
    { ENOENT, "No such file or directory" },
    { EIO, "Input/output error" },
    { E2BIG, "Argument list too long" },
    { ENOEXEC, "Exec format error" },
    { EBADF, "Bad file descriptor" },
    { ECHILD, "No child processes" },
    { EAGAIN, "Resource temporarily unavailable" },
    { ENOMEM, "Cannot allocate memory" },
    { EACCES, "Permission denied" },
    { EFAULT, "Bad address" },
    { ENOTDIR, "Not a directory" },
    { EISDIR, "Is a directory" },
    { EINVAL, "Invalid argument" },
    { EMFILE, "Too many open files" },
    { ENXIO, "No such device or address" },
    { EFBIG, "File too large" },
    { ENOSPC, "No space left on device" },
    { ESPIPE, "Illegal seek" },
    { EROFS, "Read-only file system" },
    { EPIPE, "Broken pipe" },
    { ENOSYS, "Function not implemented" },
    { EPERM, "Operation not permitted" },
    { EBUSY, "Device or resource busy" },
    { EEXIST, "File exists" },
    { EXDEV, "Invalid cross-device link" },
    { EMLINK, "Too many links" },
    { ENOTEMPTY, "Directory not empty" },
    { ENAMETOOLONG, "File name too long" },
    { EFBIG, "File too large" },
    { ELOOP, "Too many levels of symbolic links" },
    { 0, 0 }
};

/* strerror: the text of error NUMBER, or "Unknown error". */
const char *strerror(int number)
{
    int i;

    for (i = 0; messages[i].text; i++)
        if (messages[i].number == number)
            return messages[i].text;
    return "Unknown error";
}
