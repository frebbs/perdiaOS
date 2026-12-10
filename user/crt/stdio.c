/* user/crt/stdio.c: the one-string output routines of C's <stdio.h>, over descriptors (there are no FILE streams).
 *
 * fputs, fputc, puts and putchar write straight through the write system call; fprintf is printf's formatter
 * (user/crt/printf.c, vdprintf) aimed at a descriptor. A "stream" is a descriptor's number: stdout is 1, stderr 2.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

/* fputs: the string S on descriptor FD, whole (a write that stops short is tried again). Gives 0, or EOF when a
 * write failed. */
int fputs(const char *s, int fd)
{
    unsigned left = strlen(s);
    int done;

    while (left) {
        done = write(fd, s, left);
        if (done <= 0)
            return EOF;
        s += done;
        left -= done;
    }
    return 0;
}

/* fputc: the character C on descriptor FD. Gives C, or EOF when the write failed. */
int fputc(int c, int fd)
{
    char byte = (char)c;

    return write(fd, &byte, 1) == 1 ? (unsigned char)c : EOF;
}

/* putchar: the character C on standard output. */
int putchar(int c)
{
    return fputc(c, stdout);
}

/* puts: the string S and a new line on standard output. Gives 0, or EOF when a write failed. */
int puts(const char *s)
{
    return fputs(s, stdout) == EOF || fputc('\n', stdout) == EOF ? EOF : 0;
}

/* fprintf: printf's formats on descriptor FD. Gives the characters written, or -1 when a write failed. */
int fprintf(int fd, const char *format, ...)
{
    va_list args;
    int count;

    va_start(args, format);
    count = vdprintf(fd, format, args);
    va_end(args);
    return count;
}
