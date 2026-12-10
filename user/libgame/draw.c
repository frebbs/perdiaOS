/* user/libgame/draw.c: libgame's drawing: rounded rectangles, seven-segment figures, a counter and a face.
 *
 * Job: the shapes a game draws beside its board, in perdia night's look (docs/APPLICATIONS.md, "The look"): flat
 * dark surfaces, thin lines in the line colour (8), rounded where it is cheap. libgfx draws rectangles, lines,
 * ellipses and text, so:
 *   - a ROUNDED RECTANGLE is three rectangles (the middle at full height, a strip at each side between the corners)
 *     and a filled circle in each corner, as libui's pills are (user/libui/paint.inc);
 *   - a FIGURE is up to seven rectangles, the segments of a pocket calculator's display:
 *         aaaa         a top, g middle, d bottom; f and b the upper sides, e and c the lower ones
 *        f    b        (bit 0 a, 1 b, 2 c, 3 d, 4 e, 5 f, 6 g). Any size and any x: the font's text starts only on a
 *         gggg         multiple of 8 pixels and is 16 tall, too big for a cell of 10 pixels. The segments are
 *        e    c        h / 8 thick (at least one pixel).
 *         dddd
 *   - a COUNTER is a dark rounded box with a thin border and its figures in it, the segments that are off drawn dim,
 *     so the display looks lit from behind (and a figure that changes needs no clearing first);
 *   - the FACE is a disc in the warning yellow with eyes and a mouth of lines and discs.
 * Everything goes into the caller's batch (a ui_t's: &ui.gfx), sent at the next ui_next_event or ui_flush; a
 * drawing error (the window gone) is not reported here: the next event is the window's close.
 */
#include <game.h>

/* The segments of 0-9, the minus and the blank. */
static const unsigned char figures[] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F, 0x40, 0x00 };

void game_fill(gfx_t *g, unsigned char colour, int x, int y, int w, int h)
{
    if (w > 0 && h > 0)
        gfx_fill(g, colour, x, y, w, h);
}

static void disc(gfx_t *g, unsigned char colour, int cx, int cy, int r)
{
    gfx_fill_ellipse(g, colour, cx, cy, r, r);
}

static void line(gfx_t *g, unsigned char colour, int x0, int y0, int x1, int y1)
{
    gfx_line(g, colour, x0, y0, x1, y1);
}

void game_round_rect(gfx_t *g, unsigned char colour, int x, int y, int w, int h, int r)
{
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 1) {
        game_fill(g, colour, x, y, w, h);
        return;
    }
    game_fill(g, colour, x + r, y, w - 2 * r, h);
    game_fill(g, colour, x, y + r, r, h - 2 * r);
    game_fill(g, colour, x + w - r, y + r, r, h - 2 * r);
    disc(g, colour, x + r, y + r, r);
    disc(g, colour, x + w - 1 - r, y + r, r);
    disc(g, colour, x + r, y + h - 1 - r, r);
    disc(g, colour, x + w - 1 - r, y + h - 1 - r, r);
}

unsigned char game_segments(int figure)
{
    return figure >= 0 && figure <= GAME_BLANK ? figures[figure] : 0;
}

void game_digit(gfx_t *g, unsigned char colour, int x, int y, int w, int h, unsigned char segments)
{
    int t = h / 8, half = h / 2;

    if (t > w / 3)
        t = w / 3;
    if (t < 1)
        t = 1;
    if (segments & 0x01)
        game_fill(g, colour, x, y, w, t);
    if (segments & 0x02)
        game_fill(g, colour, x + w - t, y, t, half);
    if (segments & 0x04)
        game_fill(g, colour, x + w - t, y + half, t, h - half);
    if (segments & 0x08)
        game_fill(g, colour, x, y + h - t, w, t);
    if (segments & 0x10)
        game_fill(g, colour, x, y + half, t, h - half);
    if (segments & 0x20)
        game_fill(g, colour, x, y, t, half);
    if (segments & 0x40)
        game_fill(g, colour, x, y + half - t / 2, w, t);
}

/* A counter's measures for its height: the padding round the figures, a figure's height and width, the gap. */
#define PAD(h) ((h) / 5)
#define FIGURE_H(h) ((h) - 2 * PAD(h))
#define FIGURE_W(h) (FIGURE_H(h) / 2 + 1)
#define GAP(h) (FIGURE_H(h) / 6 + 1)

int game_counter_width(int h, int digits)
{
    return 2 * PAD(h) + digits * FIGURE_W(h) + (digits - 1) * GAP(h);
}

int game_counter(gfx_t *g, unsigned char colour, int x, int y, int h, long value, int digits)
{
    int w = game_counter_width(h, digits), i, fx;
    long most = 1;
    unsigned long n;
    unsigned char seg;

    game_round_rect(g, UI_LINE, x, y, w, h, h / 4);
    game_round_rect(g, UI_BACK, x + 1, y + 1, w - 2, h - 2, h / 4 - 1);
    for (i = 0; i < digits; i++)
        most *= 10;
    if (value >= most)
        value = most - 1;
    if (value < 0 && -value >= most / 10)
        value = -(most / 10 - 1);
    n = value < 0 ? -value : value;
    fx = x + w - PAD(h) - FIGURE_W(h);
    for (i = digits - 1; i >= 0; i--) {
        seg = game_segments(n % 10);
        if (i == 0 && value < 0)
            seg = game_segments(GAME_MINUS);
        n /= 10;
        game_digit(g, UI_LINE, fx, y + PAD(h), FIGURE_W(h), FIGURE_H(h), (unsigned char)(GAME_SEG_ALL & ~seg));
        game_digit(g, colour, fx, y + PAD(h), FIGURE_W(h), FIGURE_H(h), seg);
        fx -= FIGURE_W(h) + GAP(h);
    }
    return w;
}

/* The mouth: a smile (or, upside down, a frown) of three lines, two pixels thick. */
static void mouth(gfx_t *g, int cx, int cy, int r, int frown)
{
    int i, side = cy + r / 5, low = cy + r / 2;

    if (frown) {
        side = low;
        low = cy + r / 4;
    }
    for (i = 0; i < 2; i++) {
        line(g, UI_BACK, cx - r / 2, side + i, cx - r / 5, low + i);
        line(g, UI_BACK, cx - r / 5, low + i, cx + r / 5, low + i);
        line(g, UI_BACK, cx + r / 5, low + i, cx + r / 2, side + i);
    }
}

void game_face(gfx_t *g, int cx, int cy, int r, int mood)
{
    int ex = r / 3, ey = cy - r / 4, e = r / 7 + 1, i;

    disc(g, UI_WARN, cx, cy, r);
    if (mood == GAME_FACE_LOST) {
        for (i = -1; i <= 1; i += 2) {
            line(g, UI_BACK, cx + i * ex - e, ey - e, cx + i * ex + e, ey + e);
            line(g, UI_BACK, cx + i * ex - e, ey + e, cx + i * ex + e, ey - e);
        }
        mouth(g, cx, cy, r, 1);
        return;
    }
    if (mood == GAME_FACE_WON) {
        game_fill(g, UI_BACK, cx - ex - e - 1, ey - 1, 2 * (ex + e + 1) + 1, 2);
        disc(g, UI_BACK, cx - ex, ey, e + 1);
        disc(g, UI_BACK, cx + ex, ey, e + 1);
    } else {
        disc(g, UI_BACK, cx - ex, ey, e);
        disc(g, UI_BACK, cx + ex, ey, e);
    }
    if (mood == GAME_FACE_OH)
        disc(g, UI_BACK, cx, cy + r / 3, r / 5 + 1);
    else
        mouth(g, cx, cy, r, 0);
}
