/* user/libgame/cards.c: libgame's cards (user/include/cards.h): the deck, the shuffle, piles, a card drawn.
 *
 * Job: the pieces of a card game that are not its rules. A card is a byte (rank, suit, face up); a pile is a count and
 * the cards from the bottom up. Drawing goes into the caller's batch, as libgame's other drawing does, through libgfx
 * (fills and text) and the window server's one-bit pictures (WIN_REQ_BITMAP), whose records this file writes into the
 * batch itself, libgfx having no routine for them.
 *
 * A card's box is CARD_W x CARD_H pixels with its left edge on a multiple of 8; the card covers the box but its first
 * and last columns, and its four corner pixels are left out (a corner rounded by one pixel, for nothing). Drawn:
 *     the FACE    an edge of grey (UI_TEXT) round the face's slate (UI_LINE); the rank in the font at 8 pixels in
 *                 (16 wide for "10"), a small suit of 7 x 8 after it at 24, both in the first 17 rows (CARD_STEP_TEXT,
 *                 what a card over it must leave), and a large suit of 24 x 24 in the middle; a jack, a queen and a
 *                 king have a bar above and below their large suit. Black suits are bright text (UI_BRIGHT), red ones
 *                 rose (UI_ERROR, colour 9: perdia night's red is too dark on slate);
 *     the BACK    a teal edge (6) round the night's black, an indigo frame (4) three pixels in, and a violet crescent
 *                 moon with three stars (UI_ACCENT2) in the middle: perdiaOS's own;
 *     a PLACE     where a pile with no card lies: the outline in the line colour, with an "A" or a ring.
 * The edge and the frame are thin fills (four or five a card: fewer pixels than one fill under another), so a card is
 * at most 200 bytes of requests (CARD_BYTES): with the 256 bytes of a batch, a program that clips its drawing can see
 * to it that no card's requests are split between two writes (the clip ends with the write).
 * The suits were drawn for perdiaOS: shapes of circles and curved sides, sampled four times a pixel and rounded.
 */
#include <cards.h>
#include <string.h>

#define EDGE UI_TEXT
#define INK_RED UI_ERROR
#define INK_BLACK UI_BRIGHT
#define BACK_EDGE 6                     /* teal */
#define BACK_FRAME 4                    /* indigo */
#define BACK_MOON UI_ACCENT2            /* violet */

/* The small suits, 8 x 8 (the eighth column empty), spades, hearts, diamonds, clubs. */
static const unsigned char small_suit[4 * 8] = {
    0x10, 0x38, 0x7C, 0xFE, 0xFE, 0x54, 0x10, 0x38,
    0x6C, 0xFE, 0xFE, 0xFE, 0x7C, 0x38, 0x10, 0x00,
    0x10, 0x38, 0x7C, 0xFE, 0x7C, 0x38, 0x10, 0x00,
    0x38, 0x38, 0xD6, 0xFE, 0xD6, 0x10, 0x38, 0x00,
};

/* The large suits, 24 x 24, in the same order. */
static const unsigned char large_suit[4 * 72] = {
    /* spades */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x00, 0xFF, 0x00,
    0x01, 0xFF, 0x80, 0x03, 0xFF, 0xC0, 0x07, 0xFF, 0xE0, 0x0F, 0xFF, 0xF0,
    0x0F, 0xFF, 0xF0, 0x1F, 0xFF, 0xF8, 0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC,
    0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x1F, 0xFF, 0xF8, 0x1F, 0xFF, 0xF8,
    0x0F, 0xFF, 0xF0, 0x07, 0xBD, 0xE0, 0x00, 0x3C, 0x00, 0x00, 0x7E, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* hearts */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x81, 0xE0, 0x1F, 0xE7, 0xF8,
    0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x7F, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFE, 0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x1F, 0xFF, 0xF8,
    0x0F, 0xFF, 0xF0, 0x07, 0xFF, 0xE0, 0x03, 0xFF, 0xC0, 0x03, 0xFF, 0xC0,
    0x01, 0xFF, 0x80, 0x00, 0xFF, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x7E, 0x00,
    0x00, 0x3C, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* diamonds */
    0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x3C, 0x00, 0x00, 0x7E, 0x00,
    0x00, 0x7E, 0x00, 0x00, 0xFF, 0x00, 0x01, 0xFF, 0x80, 0x03, 0xFF, 0xC0,
    0x07, 0xFF, 0xE0, 0x0F, 0xFF, 0xF0, 0x0F, 0xFF, 0xF0, 0x1F, 0xFF, 0xF8,
    0x1F, 0xFF, 0xF8, 0x0F, 0xFF, 0xF0, 0x0F, 0xFF, 0xF0, 0x07, 0xFF, 0xE0,
    0x03, 0xFF, 0xC0, 0x01, 0xFF, 0x80, 0x00, 0xFF, 0x00, 0x00, 0x7E, 0x00,
    0x00, 0x7E, 0x00, 0x00, 0x3C, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00,
    /* clubs */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0xFF, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00,
    0x00, 0xFF, 0x00, 0x0F, 0x7E, 0xF0, 0x1F, 0xBD, 0xF8, 0x3F, 0xFF, 0xFC,
    0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC, 0x3F, 0xFF, 0xFC,
    0x1F, 0xBD, 0xF8, 0x06, 0x3C, 0x60, 0x00, 0x7E, 0x00, 0x00, 0x7E, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

/* The back's crescent moon and three stars, 24 x 24. */
static const unsigned char moon[72] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30,
    0x00, 0x00, 0x78, 0x01, 0x80, 0x78, 0x03, 0x00, 0x30, 0x07, 0x00, 0x00,
    0x0F, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x1F, 0x00, 0x00,
    0x1F, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x1F, 0x80, 0x08, 0x1F, 0xC0, 0x1C,
    0x0F, 0xF0, 0x1C, 0x07, 0xFF, 0x88, 0x03, 0xFF, 0x00, 0x01, 0xFE, 0x00,
    0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

void cards_deck(card_t *deck)
{
    int suit, rank;

    for (suit = 0; suit < 4; suit++)
        for (rank = 1; rank <= CARD_KING; rank++)
            *deck++ = CARD_MAKE(suit, rank);
}

void cards_shuffle(card_t *deck, int n)
{
    int i, j;
    card_t t;

    for (i = n - 1; i > 0; i--) {
        j = game_random(i + 1);
        t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
}

void card_push(card_pile_t *p, card_t c)
{
    p->c[p->n++] = c;
}

void card_move(card_pile_t *from, card_pile_t *to, int n)
{
    from->n -= n;
    memcpy(to->c + to->n, from->c + from->n, n);
    to->n += n;
}

void card_deal(card_pile_t *from, card_pile_t *to, int n, int up)
{
    card_t c;

    while (n-- > 0) {
        c = from->c[--from->n];
        card_push(to, (card_t)(up ? c | CARD_UP : c & ~CARD_UP));
    }
}

char *card_name(card_t c, char *s)
{
    s[0] = "?A23456789TJQK???"[CARD_RANK(c)];
    s[1] = "SHDC"[CARD_SUIT(c)];
    s[2] = 0;
    return s;
}

void card_bitmap(gfx_t *g, unsigned char colour, unsigned char back, int x, int y, int w, int h,
                 const unsigned char *bits)
{
    unsigned n = (w + 7) / 8 * h, size = WIN_REQ_SIZE + n;
    unsigned char *r;

    if (g->used + size > GFX_BATCH)
        gfx_flush(g);
    r = g->batch + g->used;
    r[0] = WIN_REQ_BITMAP;
    r[1] = (unsigned char)size;
    r[2] = colour;
    r[3] = back;
    ((short *)r)[2] = x;
    ((short *)r)[3] = y;
    ((short *)r)[4] = w;
    ((short *)r)[5] = h;
    memcpy(r + WIN_REQ_SIZE, bits, n);
    g->used += size;
}

/* cut: a fill of (X, Y, W, H) less its rows at and below row END. */
static void cut(gfx_t *g, unsigned char colour, int x, int y, int w, int h, int end)
{
    if (y + h > end)
        h = end - y;
    game_fill(g, colour, x, y, w, h);
}

/* outline: the edge of a card's H rows at (X, Y) in COLOUR (its bottom row only when the card is whole). */
static void outline(gfx_t *g, unsigned char colour, int x, int y, int h)
{
    int inside = h >= CARD_H ? h - 2 : h - 1;

    game_fill(g, colour, x + 2, y, CARD_W - 4, 1);
    game_fill(g, colour, x + 1, y + 1, 1, inside);
    game_fill(g, colour, x + CARD_W - 2, y + 1, 1, inside);
    if (h >= CARD_H)
        game_fill(g, colour, x + 2, y + CARD_H - 1, CARD_W - 4, 1);
}

/* base: a card's edge in EDGE round INSIDE, H rows. */
static void base(gfx_t *g, int x, int y, int h, unsigned char edge, unsigned char inside)
{
    outline(g, edge, x, y, h);
    game_fill(g, inside, x + 2, y + 1, CARD_W - 4, h >= CARD_H ? h - 2 : h - 1);
}

static void back(gfx_t *g, int x, int y, int h)
{
    int end = y + h;

    base(g, x, y, h, BACK_EDGE, UI_BACK);
    cut(g, BACK_FRAME, x + 4, y + 3, CARD_W - 8, 1, end);
    cut(g, BACK_FRAME, x + 4, y + 4, 1, CARD_H - 8, end);
    cut(g, BACK_FRAME, x + CARD_W - 5, y + 4, 1, CARD_H - 8, end);
    cut(g, BACK_FRAME, x + 4, y + CARD_H - 4, CARD_W - 8, 1, end);
    if (h >= CARD_H)
        card_bitmap(g, BACK_MOON, UI_BACK, x + 8, y + 16, 24, 24, moon);
}

void card_draw(gfx_t *g, int x, int y, card_t c, int h)
{
    int suit = CARD_SUIT(c), rank = CARD_RANK(c);
    unsigned char ink = CARD_RED(c) ? INK_RED : INK_BLACK;
    char text[3];

    if (h > CARD_H)
        h = CARD_H;
    if (h <= 1)
        return;
    if (!(c & CARD_UP)) {
        back(g, x, y, h);
        return;
    }
    base(g, x, y, h, EDGE, CARD_FACE);
    if (rank == 10) {
        text[0] = '1';
        text[1] = '0';
        text[2] = 0;
    } else {
        card_name(c, text);
        text[1] = 0;
    }
    gfx_text(g, GFX_COLOURS(ink, CARD_FACE), x + 8, y + 1, text);
    card_bitmap(g, ink, CARD_FACE, x + 24, y + 5, 8, 8, small_suit + suit * 8);
    if (h < CARD_H)
        return;
    if (rank > 10) {
        game_fill(g, ink, x + 10, y + 21, CARD_W - 20, 1);
        game_fill(g, ink, x + 10, y + 50, CARD_W - 20, 1);
    }
    card_bitmap(g, ink, CARD_FACE, x + 8, y + 24, 24, 24, large_suit + suit * 72);
}

void card_draw_place(gfx_t *g, int x, int y, int mark)
{
    outline(g, UI_LINE, x, y, CARD_H);
    if (mark == CARD_MARK_ACE)
        gfx_text(g, GFX_COLOURS(UI_LINE, UI_BACK), x + 16, y + 20, "A");
    else if (mark == CARD_MARK_AGAIN)
        gfx_ellipse(g, UI_LINE, x + 19, y + 27, 9, 9);
}
