/* user/libtext/textio.c: a text read from a file and written to one.
 *
 * Job: text_read fills an empty text from a descriptor, straight into the gap buffer (the gap is at the end then, so
 * each read goes into the gap's bytes), and text_write writes the text's two parts, before and after the gap, to a
 * descriptor. Both report the kernel's error as -errno; a file larger than the text's block is -EFBIG, and the text
 * holds nothing then.
 */
#include <sys.h>
#include "text_int.h"

/* text_read: the text becomes what FD gives to its end, with no history and not modified; 0, or -errno. */
int text_read(text_t *t, int fd)
{
    unsigned i, count = 0;
    char probe;
    int n;

    text_clear(t);
    for (;;) {
        if (t->gap == t->gap_end) {     /* full: is there more? */
            n = read(fd, &probe, 1);
            if (n < 0)
                return n;
            if (n > 0) {
                text_clear(t);
                return -EFBIG;
            }
            break;
        }
        n = read(fd, t->data + t->gap, t->gap_end - t->gap);
        if (n < 0) {
            text_clear(t);
            return n;
        }
        if (n == 0)
            break;
        t->gap += (unsigned)n;
    }
    for (i = 0; i < t->gap; i++)
        if (t->data[i] == '\n')
            count++;
    t->lines = count + 1;
    return 0;
}

/* put: write N bytes from S to FD, all of them; 0, or -errno (-ENOSPC when the file system takes no more). */
static int put(int fd, const char *s, unsigned n)
{
    int done;

    while (n) {
        done = write(fd, s, n);
        if (done < 0)
            return done;
        if (done == 0)
            return -ENOSPC;
        s += done;
        n -= (unsigned)done;
    }
    return 0;
}

/* text_write: the whole text to FD; 0, or -errno. */
int text_write(text_t *t, int fd)
{
    int got = put(fd, t->data, t->gap);

    if (got < 0)
        return got;
    return put(fd, t->data + t->gap_end, t->size - t->gap_end);
}
