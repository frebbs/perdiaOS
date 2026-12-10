/* user/paint/tools.c: Paint's drawing tools: a line, a rectangle, an ellipse and a flood fill, in the picture.
 *
 * Job: turn two corners (or a start) and a value into pixels with cv_put (canvas.c), which clips, logs and marks
 * what changed. Nothing here is recursive, and nothing needs more than a few words of stack:
 *   - the LINE is Bresenham's: step along the longer axis, an error term deciding when to step along the other;
 *   - the RECTANGLE is rows of pixels (filled) or two rows and two columns (outline);
 *   - the ELLIPSE is the one inscribed in the corners' rectangle, worked out a ROW at a time: a pixel is in it when
 *     its centre is, so with the rectangle W x H and a row's offset DY from the middle (both doubled, so a centre
 *     of a pixel is a whole number) the row's half width DX satisfies (DX / W)^2 + (DY / H)^2 <= 1, that is
 *     DX^2 <= W^2 * (H^2 - DY^2) / H^2, found with an integer square root; the numbers stay below 2^32 for a
 *     picture of at most 248 x 248 (a row's extent is W * H^2 at most 61504 * 40000). An outline keeps from a row
 *     the pixels that have a neighbour (left, right, above, below) outside the ellipse;
 *   - the FLOOD FILL is the scan-line fill: take a seed from the list, widen it to the run of pixels with the old
 *     value, paint the run, and put one seed on the list for each run of old pixels in the row above and the row
 *     below. The list is PAINT_SEEDS places long; a region so tangled that it overflows is painted as far as
 *     the list allowed, and cv_flood says so.
 */
#include "paint.h"

static int low(int a, int b) { return a < b ? a : b; }
static int high(int a, int b) { return a > b ? a : b; }

void cv_line(int x0, int y0, int x1, int y1, int value)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy, e2;

    for (;;) {
        cv_put(x0, y0, value);
        if (x0 == x1 && y0 == y1)
            return;
        e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/* row: the pixels X0 to X1 of row Y. */
static void row(int x0, int x1, int y, int value)
{
    for (; x0 <= x1; x0++)
        cv_put(x0, y, value);
}

void cv_rect(int x0, int y0, int x1, int y1, int value, int filled)
{
    int x = low(x0, x1), y = low(y0, y1), r = high(x0, x1), b = high(y0, y1);

    for (y0 = y; y0 <= b; y0++)
        if (filled || y0 == y || y0 == b)
            row(x, r, y0, value);
        else {
            cv_put(x, y0, value);
            cv_put(r, y0, value);
        }
}

/* isqrt: the integer square root of N, by the digit-by-digit method (no multiplication). */
static unsigned isqrt(unsigned long n)
{
    unsigned long root = 0, bit = 1UL << 30;

    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else
            root >>= 1;
        bit >>= 2;
    }
    return (unsigned)root;
}

/* span: the ellipse's pixels in row Y, from *L to *R; 0 when the row is outside it. The rectangle is X0..X1 by Y0..Y1. */
static int span(int x0, int y0, int x1, int y1, int y, int *l, int *r)
{
    unsigned long w = x1 - x0 + 1, h = y1 - y0 + 1, dy;
    int reach;

    if (y < y0 || y > y1)
        return 0;
    dy = y * 2 - (y0 + y1) < 0 ? (y0 + y1) - y * 2 : y * 2 - (y0 + y1);
    reach = (int)isqrt(w * w * (h * h - dy * dy) / (h * h));    /* the doubled distance from the middle */
    *r = (reach + x0 + x1) / 2;
    if (*r > x1)
        *r = x1;
    *l = x0 + x1 - *r;
    return 1;
}

void cv_ellipse(int x0, int y0, int x1, int y1, int value, int filled)
{
    int x = low(x0, x1), y = low(y0, y1), r = high(x0, x1), b = high(y0, y1);
    int l, rr, lu, ru, ld, rd, a, z, up, down;

    for (y0 = y; y0 <= b; y0++) {
        span(x, y, r, b, y0, &l, &rr);
        up = span(x, y, r, b, y0 - 1, &lu, &ru);
        down = span(x, y, r, b, y0 + 1, &ld, &rd);
        if (filled || !up || !down) {
            row(l, rr, y0, value);
            continue;
        }
        a = high(high(l + 1, lu), ld);              /* the pixels all four of whose neighbours are inside */
        z = low(low(rr - 1, ru), rd);
        if (a > z)
            row(l, rr, y0, value);
        else {
            row(l, a - 1, y0, value);
            row(z + 1, rr, y0, value);
        }
    }
}

static unsigned short seeds[PAINT_SEEDS];

int cv_flood(int x, int y, int value)
{
    int old, n = 0, l, r, i, ny, overflow = 0;

    if (x < 0 || y < 0 || x >= cv_w || y >= cv_h)
        return 0;
    old = cv_get(x, y);
    if (old == value || (value == PAINT_CLEAR && !cv_masked))
        return 0;
    seeds[n++] = (unsigned)y * cv_w + x;
    while (n) {
        i = seeds[--n];
        x = i % cv_w;
        y = i / cv_w;
        if (cv_get(x, y) != old)
            continue;
        for (l = x; l > 0 && cv_get(l - 1, y) == old; l--)
            ;
        for (r = x; r < cv_w - 1 && cv_get(r + 1, y) == old; r++)
            ;
        row(l, r, y, value);
        for (ny = y - 1; ny <= y + 1; ny += 2) {
            if (ny < 0 || ny >= cv_h)
                continue;
            for (i = l; i <= r; i++)
                if (cv_get(i, ny) == old) {
                    if (n < PAINT_SEEDS)
                        seeds[n++] = (unsigned)ny * cv_w + i;
                    else
                        overflow = 1;
                    while (i <= r && cv_get(i, ny) == old)
                        i++;
                }
        }
    }
    return overflow;
}
