/* user/bin/cmem.c: /bin/cmem, a test program for the C runtime's memory, error and stream routines.
 *
 * Job: check what a C program can rely on (docs/C.md, "The heap" and "System calls"): malloc, calloc, realloc and free
 * over brk (blocks kept apart, a freed block used again, a block grown with its bytes kept, a request the segment
 * cannot meet failing with ENOMEM), errno and strerror, fprintf and fputs on descriptors 1 and 2 (the shell's "2>"
 * sends the second to a file), lseek's 32-bit offset and result, a structure made from calls.inc (stat_t) and a
 * system call written with the two-byte form of SYS_CALL (SYS_CALL16). It prints a line "cmem: NAME ok" for each
 * thing that works, or "cmem: NAME FAILED" on descriptor 2 and goes on, and exits with the number of failures.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys.h>

int getpid16(void);
#pragma aux getpid16 = SYS_CALL16(SYS_getpid) value [ax] modify exact [ax];

static int failures;

/* check: report the thing NAME as working when OK is not 0, else as failed on the error stream. */
static void check(const char *name, int ok)
{
    if (ok) {
        printf("cmem: %s ok\n", name);
    } else {
        fprintf(stderr, "cmem: %s FAILED\n", name);
        failures++;
    }
}

/* filled: are the COUNT bytes at P all VALUE? */
static int filled(const unsigned char *p, unsigned count, int value)
{
    while (count--)
        if (*p++ != (unsigned char)value)
            return 0;
    return 1;
}

int main(void)
{
    unsigned char *a, *b, *c, *d;
    unsigned short *z;
    stat_t st;
    long end;
    int fd;
    unsigned i;

    a = malloc(100);
    b = malloc(3000);
    c = malloc(50);
    check("malloc", a && b && c && a != b && b != c && a != c);
    memset(a, 0xa1, 100);
    memset(b, 0xb2, 3000);
    memset(c, 0xc3, 50);
    check("blocks apart", filled(a, 100, 0xa1) && filled(b, 3000, 0xb2) && filled(c, 50, 0xc3));
    free(b);
    d = malloc(2000);
    check("reuse", d == b || (d >= b && d < b + 3000));
    a = realloc(a, 5000);
    check("realloc", a && filled(a, 100, 0xa1) && filled(c, 50, 0xc3));
    memset(a, 0x5a, 5000);
    z = calloc(100, 2);
    check("calloc", z && filled((unsigned char *)z, 200, 0));
    for (i = 0; i < 40; i++) {
        d = malloc(500);
        if (!d)
            break;
        free(d);
    }
    check("free and again", i == 40);
    errno = 0;
    d = malloc(60000u);
    check("too much", d == 0 && errno == ENOMEM);
    check("strerror", !strcmp(strerror(ENOMEM), "Cannot allocate memory") && !strcmp(strerror(ENOENT), "No such file or directory"));

    fd = open("/etc/motd", O_RDONLY, 0);
    errno = 0;
    check("perdia_errno", perdia_errno(open("/nope", O_RDONLY, 0)) == -1 && errno == ENOENT && perdia_errno(5) == 5);
    check("stat_t", fd >= 0 && stat("/etc/motd", &st) == 0 && st.size > 0 && S_ISREG(st.mode));
    end = fd >= 0 ? lseek(fd, 0L, SEEK_END) : -1L;
    check("lseek end", end == (long)st.size);
    check("lseek set", lseek(fd, 3L, SEEK_SET) == 3L && lseek(fd, 2L, SEEK_CUR) == 5L);
    check("lseek error", lseek(-1, 0L, SEEK_SET) == -(long)EBADF);
    close(fd);
    fd = open("/tmp/cmem.big", O_WRONLY | O_CREAT | O_TRUNC, 0);
    check("lseek past 64 KB", fd >= 0 && lseek(fd, 70000L, SEEK_SET) == 70000L && lseek(fd, -10L, SEEK_CUR) == 69990L);
    close(fd);
    check("SYS_CALL16", getpid16() == getpid() && getpid() > 0);
    fputs("cmem: fputs ok\n", stdout);
    puts("cmem: puts ok");
    fprintf(stderr, "cmem: to the error stream\n");
    return failures;
}
