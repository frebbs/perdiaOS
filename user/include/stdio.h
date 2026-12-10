/* user/include/stdio.h: formatted output for C programs: printf and its family (user/crt/printf.c).
 *
 * There are no FILE streams: a "stream" is a descriptor, an int, and stdin, stdout and stderr are 0, 1 and 2, so
 * fprintf(stderr, "...") and fputs("...", stdout) read as C's do. printf writes to descriptor 1 (standard output)
 * and dprintf and fprintf to any descriptor, through the write system call, in pieces of up to 64 bytes; snprintf
 * writes into a buffer. The formats are C's for what a
 * 16-bit program needs: %d %i %u %x %X %c %s %%, with "l" for a long (%ld %lu %lx), a width, "-" to align left and
 * "0" to fill with zeros. Each returns the characters it wrote (snprintf: that it would have written), or -1 when
 * a write failed. A "\n" reaches the terminal as a new line (the terminal adds the carriage return).
 */
#ifndef STDIO_H
#define STDIO_H

#include <stdarg.h>
#include <stddef.h>

#define stdin 0
#define stdout 1
#define stderr 2
#define EOF (-1)

int printf(const char *format, ...);
int fprintf(int fd, const char *format, ...);
int fputs(const char *s, int fd);                       /* gives 0, or EOF when the write failed */
int fputc(int c, int fd);                               /* gives the character, or EOF */
int puts(const char *s);                                /* S and a new line on standard output (C's puts) */
int putchar(int c);
int dprintf(int fd, const char *format, ...);
int snprintf(char *buf, size_t size, const char *format, ...);
int vdprintf(int fd, const char *format, va_list args);
int vsnprintf(char *buf, size_t size, const char *format, va_list args);

/* ultoa: VALUE as digits in BASE (2 to 16, lower-case) into BUF, which has room for 33 bytes; gives BUF. */
char *ultoa(unsigned long value, char *buf, int base);

#endif
