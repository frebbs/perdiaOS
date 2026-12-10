/* user/crt/string.c: strings and memory for C programs: strlen, strcmp, memcpy and their family.
 *
 * Open Watcom's own C library is not linked into perdiaOS programs (it is written for DOS), so the few routines of
 * C's <string.h> a program needs are here, in plain C, in the static helper library (docs/C.md, "The helpers").
 * They are written for size, not speed: a byte at a time. Strings end with a zero byte; a size_t is 16 bits.
 */
#include <string.h>

/* strlen: the bytes of S before its terminating zero. */
size_t strlen(const char *s)
{
    const char *p = s;

    while (*p)
        p++;
    return (size_t)(p - s);
}

/* strcmp: compare A and B a byte at a time, as unsigned chars: below 0, 0 or above 0 as A sorts before, equal to,
 * or after B. */
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

/* strncmp: as strcmp, looking at most at N bytes. */
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        if (!*a)
            break;
    }
    return 0;
}

/* strcpy: copy FROM, its zero included, to TO; gives TO. */
char *strcpy(char *to, const char *from)
{
    char *p = to;

    while ((*p++ = *from++) != 0)
        ;
    return to;
}

/* memcpy: copy N bytes from FROM to TO (which must not overlap); gives TO. */
void *memcpy(void *to, const void *from, size_t n)
{
    char *t = to;
    const char *f = from;

    while (n--)
        *t++ = *f++;
    return to;
}

/* memset: fill N bytes at TO with the byte C; gives TO. */
void *memset(void *to, int c, size_t n)
{
    char *t = to;

    while (n--)
        *t++ = (char)c;
    return to;
}

/* memcmp: compare N bytes, as unsigned chars, as strcmp does. */
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a;
    const unsigned char *y = b;

    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}
