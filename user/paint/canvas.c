/* user/paint/canvas.c: Paint's picture, its undo log and its dirty rectangle (user/paint/paint.h).
 *
 * Job: keep a picture of at most PAINT_PIXELS pixels as PIC1 holds it and let the tools change it one pixel at a
 * time while remembering how to take each change back. Everything outside the window's own code goes through cv_put,
 * so the rules are in one place: a pixel outside the picture is ignored, a pixel that would not change is not logged
 * and does not widen the dirty rectangle, and a transparent pixel needs a masked picture.
 *
 * The picture is 4 bits a pixel, the first pixel of a byte in the high nibble, row after row with no padding (the
 * width is a multiple of 8, so a row is a whole number of bytes and so is its row of mask), so the pixel at (x, y)
 * is number n = y * w + x: nibble n of cv_pix and bit 7 - n % 8 of byte n / 8 of cv_mask. A transparent pixel is
 * kept as colour 0 with its mask bit clear, as docs/ICONS.md says.
 *
 * The undo log is two parallel arrays, a pixel's number and its old value (colour, plus 16 when it was transparent),
 * and a list of where each stroke starts in them. Undo pops the newest stroke and writes the old values back from
 * the newest to the oldest (a pixel changed twice in one stroke gets its first value last). When a stroke needs room
 * and the log is full the OLDEST stroke is forgotten; when the stroke being drawn is the only one left and still
 * does not fit, the whole log is dropped, since a half-kept stroke could not be taken back correctly.
 */
#include <string.h>
#include "paint.h"

unsigned char cv_pix[PAINT_PIXELS / 2];
unsigned char cv_mask[PAINT_PIXELS / 8];
int cv_w, cv_h, cv_masked;

static unsigned short log_pixel[PAINT_LOG];     /* the pixel's number */
static unsigned char log_old[PAINT_LOG];        /* its value before the stroke changed it */
static int log_n;                               /* entries in use */
static int stroke_at[PAINT_STROKES];            /* where each stroke's entries start */
static int strokes;                             /* strokes in the log (the open one included) */
static int open_stroke, too_big;                /* a stroke is being drawn; it has outgrown the log */
static int dirty_on, dx0, dy0, dx1, dy1;

int cv_fits(int w, int h)
{
    return w >= 8 && h >= 8 && w <= PAINT_SIDE && h <= PAINT_SIDE && !(w & 7) && !(h & 7)
        && (unsigned long)w * h <= PAINT_PIXELS;
}

static void forget(void)
{
    log_n = strokes = open_stroke = too_big = 0;
}

void cv_new(int w, int h, int masked)
{
    forget();
    dirty_on = 0;
    cv_w = w;
    cv_h = h;
    cv_masked = masked;
    memset(cv_pix, 0, (unsigned)w * h / 2);        /* (unsigned: 200 x 200 is past what a signed int holds) */
    memset(cv_mask, masked ? 0 : 0xFF, (unsigned)w * h / 8);
}

void cv_adopt(int w, int h, int masked)
{
    forget();
    dirty_on = 0;
    cv_w = w;
    cv_h = h;
    cv_masked = masked;
}

int cv_get(int x, int y)
{
    unsigned n = (unsigned)y * cv_w + x;

    if (!(cv_mask[n >> 3] & (0x80 >> (n & 7))))
        return PAINT_CLEAR;
    return (n & 1 ? cv_pix[n >> 1] : cv_pix[n >> 1] >> 4) & 15;
}

/* store: write a value at pixel number N with no checks and no log. */
static void store(unsigned n, int value)
{
    unsigned char bit = 0x80 >> (n & 7), *p = &cv_pix[n >> 1];
    int colour = value == PAINT_CLEAR ? 0 : value;

    if (value == PAINT_CLEAR)
        cv_mask[n >> 3] &= ~bit;
    else
        cv_mask[n >> 3] |= bit;
    if (n & 1)
        *p = (*p & 0xF0) | colour;
    else
        *p = (*p & 0x0F) | colour << 4;
}

static void widen(int x, int y)
{
    if (!dirty_on) {
        dirty_on = 1;
        dx0 = dx1 = x;
        dy0 = dy1 = y;
        return;
    }
    if (x < dx0) dx0 = x;
    if (x > dx1) dx1 = x;
    if (y < dy0) dy0 = y;
    if (y > dy1) dy1 = y;
}

/* drop_oldest: forget the oldest stroke, to make room. */
static void drop_oldest(void)
{
    int k = strokes > 1 ? stroke_at[1] : log_n, i;

    memmove(log_pixel, log_pixel + k, (unsigned)(log_n - k) * sizeof log_pixel[0]);
    memmove(log_old, log_old + k, (unsigned)(log_n - k));
    log_n -= k;
    for (i = 1; i < strokes; i++)
        stroke_at[i - 1] = stroke_at[i] - k;
    strokes--;
}

int cv_put(int x, int y, int value)
{
    unsigned n;
    int old;

    if (x < 0 || y < 0 || x >= cv_w || y >= cv_h)
        return 0;
    if (value == PAINT_CLEAR && !cv_masked)
        return 0;
    old = cv_get(x, y);
    if (old == value)
        return 0;
    n = (unsigned)y * cv_w + x;
    if (open_stroke && !too_big) {
        if (log_n == PAINT_LOG) {
            if (strokes > 1)
                drop_oldest();
            else
                too_big = 1;
        }
        if (!too_big) {
            log_pixel[log_n] = n;
            log_old[log_n++] = old;
        }
    }
    store(n, value);
    widen(x, y);
    return 1;
}

void cv_begin(void)
{
    if (strokes == PAINT_STROKES)
        drop_oldest();
    stroke_at[strokes++] = log_n;
    open_stroke = 1;
    too_big = 0;
}

int cv_end(void)
{
    int changed;

    if (!open_stroke)
        return 0;
    open_stroke = 0;
    if (too_big) {
        forget();
        return -1;
    }
    changed = log_n - stroke_at[strokes - 1];
    if (!changed)
        strokes--;
    return changed;
}

int cv_undo(void)
{
    int from, n, k;

    if (!strokes || open_stroke)
        return 0;
    from = stroke_at[--strokes];
    n = log_n - from;
    for (k = log_n - 1; k >= from; k--) {
        store(log_pixel[k], log_old[k]);
        widen(log_pixel[k] % cv_w, log_pixel[k] / cv_w);
    }
    log_n = from;
    return n;
}

int cv_undo_strokes(void)
{
    return strokes;
}

int cv_dirty(int *x0, int *y0, int *x1, int *y1)
{
    if (!dirty_on)
        return 0;
    *x0 = dx0;
    *y0 = dy0;
    *x1 = dx1;
    *y1 = dy1;
    dirty_on = 0;
    return 1;
}
