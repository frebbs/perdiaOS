/* user/paint/file.c: Paint's file: PIC1, the icons' picture format (docs/ICONS.md).
 *
 * Job: read a picture from a file into the arrays of canvas.c, and write it out. The format is
 *     "PIC1", width, height (one byte each, multiples of 8), height * width / 2 bytes of pixels, height * width / 8
 *     bytes of mask
 * which is what cv_pix and cv_mask hold, so both are read and written as they are. A file is checked whole before
 * the picture is touched: its size must be exactly the format's, its sides in range and the pixels' count one
 * the program holds (cv_fits). A picture whose mask is not all ones is MASKED (it has transparent pixels);
 * a file with none is opened as a picture with no mask, and saved the same, with every mask bit set.
 */
#include <string.h>
#include <errno.h>
#include <sys.h>
#include "paint.h"

unsigned cv_file_size(int w, int h)
{
    return 6 + (unsigned)w * h / 2 + (unsigned)w * h / 8;
}

/* take: read COUNT bytes from FD into BUF; 0, or an errno (EINVAL when the file ends early). */
static int take(int fd, void *buf, unsigned count)
{
    unsigned char *p = buf;
    int n;

    while (count) {
        n = read(fd, p, count);
        if (n < 0)
            return -n;
        if (n == 0)
            return EINVAL;
        p += n;
        count -= n;
    }
    return 0;
}

int cv_load(const char *path)
{
    unsigned char head[6];
    stat_t st;
    unsigned i, bytes;
    int fd = open(path, O_RDONLY, 0), r, w, h, masked = 0;

    if (fd < 0)
        return -fd;
    r = fstat(fd, &st);
    if (r < 0) {
        close(fd);
        return -r;
    }
    r = take(fd, head, sizeof head);
    w = head[4];
    h = head[5];
    if (!r && (memcmp(head, PAINT_MAGIC, 4) || !cv_fits(w, h) || st.size != cv_file_size(w, h)))
        r = EINVAL;
    if (!r)
        r = take(fd, cv_pix, (unsigned)w * h / 2);
    if (!r)
        r = take(fd, cv_mask, (unsigned)w * h / 8);
    close(fd);
    if (r)
        return r;                       /* (a read that failed half way may leave the pixels changed: rare) */
    bytes = (unsigned)w * h / 8;
    for (i = 0; i < bytes; i++)
        if (cv_mask[i] != 0xFF)
            masked = 1;
    cv_adopt(w, h, masked);
    return 0;
}

/* give: write COUNT bytes from BUF to FD; 0, or an errno (ENOSPC when the disk takes less). */
static int give(int fd, const void *buf, unsigned count)
{
    const unsigned char *p = buf;
    int n;

    while (count) {
        n = write(fd, p, count);
        if (n < 0)
            return -n;
        if (n == 0)
            return ENOSPC;
        p += n;
        count -= n;
    }
    return 0;
}

int cv_save(const char *path, unsigned *bytes)
{
    unsigned char head[6];
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644), r;

    if (fd < 0)
        return -fd;
    memcpy(head, PAINT_MAGIC, 4);
    head[4] = (unsigned char)cv_w;
    head[5] = (unsigned char)cv_h;
    r = give(fd, head, sizeof head);
    if (!r)
        r = give(fd, cv_pix, (unsigned)cv_w * cv_h / 2);
    if (!r)
        r = give(fd, cv_mask, (unsigned)cv_w * cv_h / 8);
    if (!r && fsync(fd) < 0)
        r = EIO;                        /* the data did not reach the disk */
    close(fd);
    *bytes = cv_file_size(cv_w, cv_h);
    return r;
}
