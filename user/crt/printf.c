/* user/crt/printf.c: formatted output for C programs: printf, dprintf, snprintf, and numbers as text.
 *
 * One routine, format(), reads the format string and hands each character it makes to a SINK: either a 64-byte
 * buffer on the stack that is written to a descriptor whenever it fills and at the end (printf, dprintf), or the
 * caller's buffer, filled up to its size less one byte and always ended with a zero (snprintf). Numbers are made
 * by ultoa, which divides by the base: a long's division is the compiler's helper __U4D (user/crt/i4.asm), so a
 * 32-bit number prints as easily as a 16-bit one. The formats are listed in user/include/stdio.h.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

#define SINK_BUFFER 64                  /* a descriptor's output is written in pieces of this many bytes */

typedef struct sink {
    int fd;                             /* the descriptor written to, or -1: a string */
    char *buf;                          /* where the characters go */
    unsigned size;                      /* the room at buf (a string's: less one, for its zero) */
    unsigned used;                      /* the characters at buf now */
    int total;                          /* every character made, written or not */
    int failed;                         /* a write failed */
} sink_t;

/* flush: write a descriptor sink's buffer out, and empty it. */
static void flush(sink_t *s)
{
    if (s->fd >= 0 && s->used) {
        if (write(s->fd, s->buf, s->used) != (int)s->used)
            s->failed = 1;
        s->used = 0;
    }
}

/* put: give the sink one character. A full descriptor buffer is written first; a full string drops it. */
static void put(sink_t *s, char c)
{
    if (s->used == s->size)
        flush(s);
    if (s->used < s->size)
        s->buf[s->used++] = c;
    s->total++;
}

/* put_padded: give the sink TEXT (LENGTH bytes) in a field of WIDTH, with FILL on the left, or spaces on the right
 * when LEFT is set. Zeros go after a sign. */
static void put_padded(sink_t *s, const char *text, int length, int width, char fill, int left)
{
    int pad = width > length ? width - length : 0;

    if (fill == '0' && *text == '-') {
        put(s, *text++);
        length--;
    }
    if (!left)
        while (pad--)
            put(s, fill);
    while (length--)
        put(s, *text++);
    if (left)
        while (pad-- > 0)
            put(s, ' ');
}

/* upper: hexadecimal digits a-f in TEXT made capitals. */
static void upper(char *text)
{
    for (; *text; text++)
        if (*text >= 'a')
            *text -= 'a' - 'A';
}

char *ultoa(unsigned long value, char *buf, int base)
{
    char digits[33];
    char *p = digits + sizeof digits;
    char *out = buf;

    *--p = 0;
    do {
        *--p = "0123456789abcdef"[(int)(value % (unsigned)base)];
        value /= (unsigned)base;
    } while (value);
    while ((*out++ = *p++) != 0)
        ;
    return buf;
}

/* format: make the text FORMAT describes, with ARGS, into the sink. */
static void format(sink_t *s, const char *fmt, va_list args)
{
    char number[34];

    for (; *fmt; fmt++) {
        int left = 0, is_long = 0, width = 0, base = 10;
        char fill = ' ';
        const char *text = number;
        unsigned long value;

        if (*fmt != '%') {
            put(s, *fmt);
            continue;
        }
        for (fmt++; *fmt == '-' || *fmt == '0'; fmt++)
            if (*fmt == '-')
                left = 1;
            else
                fill = '0';
        if (*fmt == '*') {
            width = va_arg(args, int);
            fmt++;
        }
        for (; *fmt >= '0' && *fmt <= '9'; fmt++)
            width = width * 10 + (*fmt - '0');
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
        }
        switch (*fmt) {
        case 'd':
        case 'i':
            value = is_long ? (unsigned long)va_arg(args, long) : (unsigned long)(long)va_arg(args, int);
            if ((long)value < 0) {
                number[0] = '-';
                ultoa(0 - value, number + 1, 10);
            } else
                ultoa(value, number, 10);
            break;
        case 'x':
        case 'X':
        case 'u':
            base = *fmt == 'u' ? 10 : 16;
            value = is_long ? va_arg(args, unsigned long) : va_arg(args, unsigned);
            ultoa(value, number, base);
            if (*fmt == 'X')
                upper(number);
            break;
        case 'c':
            number[0] = (char)va_arg(args, int);
            number[1] = 0;
            break;
        case 's':
            text = va_arg(args, const char *);
            if (!text)
                text = "(null)";
            fill = ' ';
            break;
        case 0:
            return;                     /* a "%" at the very end */
        default:                        /* "%%", and anything not known: the character itself */
            number[0] = *fmt;
            number[1] = 0;
            break;
        }
        put_padded(s, text, (int)strlen(text), width, fill, left);
    }
}

/* vdprintf: format to descriptor FD; the characters written, or -1 when a write failed. */
int vdprintf(int fd, const char *fmt, va_list args)
{
    char buf[SINK_BUFFER];
    sink_t s;

    s.fd = fd;
    s.buf = buf;
    s.size = sizeof buf;
    s.used = 0;
    s.total = 0;
    s.failed = 0;
    format(&s, fmt, args);
    flush(&s);
    return s.failed ? -1 : s.total;
}

/* vsnprintf: format into BUF of SIZE bytes, always ended with a zero (when SIZE is not 0); the characters the whole
 * text has, which is SIZE or more when it was cut. */
int vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
    sink_t s;

    s.fd = -1;
    s.buf = buf;
    s.size = size ? size - 1 : 0;
    s.used = 0;
    s.total = 0;
    s.failed = 0;
    format(&s, fmt, args);
    if (size)
        buf[s.used] = 0;
    return s.total;
}

/* printf: format to standard output. */
int printf(const char *fmt, ...)
{
    va_list args;
    int n;

    va_start(args, fmt);
    n = vdprintf(STDOUT_FILENO, fmt, args);
    va_end(args);
    return n;
}

/* dprintf: format to descriptor FD. */
int dprintf(int fd, const char *fmt, ...)
{
    va_list args;
    int n;

    va_start(args, fmt);
    n = vdprintf(fd, fmt, args);
    va_end(args);
    return n;
}

/* snprintf: format into BUF of SIZE bytes. */
int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list args;
    int n;

    va_start(args, fmt);
    n = vsnprintf(buf, size, fmt, args);
    va_end(args);
    return n;
}
