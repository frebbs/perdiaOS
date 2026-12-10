/* user/include/cards.h: the card library (part of libgame): a deck, its shuffle, piles, and cards drawn.
 *
 * Decided 2026-12-10 (step solitaire): what any game of patience or of cards needs is here, in libgame's static
 * library (user/libgame/cards.c; docs/C.md, "Static libraries"), so a second card game starts from it:
 *   - A CARD is a byte: its rank (1 the ace to 13 the king) in the low four bits, its suit in the next two (spades,
 *     hearts, diamonds, clubs: hearts and diamonds are red), and CARD_UP when it lies face up.
 *   - A PILE is a count and up to 52 cards, the first at the bottom. Cards go from one pile to another either as a
 *     block that keeps its order (a run moved in patience) or one at a time, each turned over (cards dealt from a
 *     stock): the second, done twice, puts the cards back as they were, which is how a game takes a deal back.
 *   - THE SHUFFLE is Fisher and Yates's, with libgame's random numbers (game_seed: a test gives the seed, and the same
 *     deal comes every time).
 *   - DRAWING: a card is CARD_W x CARD_H pixels, a size for a 640 x 480 screen of 16 colours with room for seven
 *     piles side by side in a window of 300 pixels. Its box's left edge is put on a multiple of 8 pixels, because
 *     the font's text and the window server's one-bit pictures (WIN_REQ_BITMAP) start only there: the rank is text,
 *     the suits are pictures of the library's own (a small one beside the rank, a large one in the middle). A card
 *     may be drawn as a strip of its top rows only, for a card half covered in a fanned pile.
 * The look is perdia night's (docs/APPLICATIONS.md, "The look"): a face is the line colour's dark slate with a grey
 * edge, the black suits in bright text and the red ones in rose; the back is the night itself, a teal edge, an indigo
 * frame, and a violet crescent moon with its stars.
 */
#ifndef CARDS_H
#define CARDS_H

#include <game.h>

typedef unsigned char card_t;

#define CARD_RANK(c) ((c) & 0x0F)               /* 1 the ace ... 13 the king */
#define CARD_SUIT(c) (((c) >> 4) & 3)           /* CARD_SPADES ... CARD_CLUBS */
#define CARD_UP 0x40                            /* lies face up */
#define CARD_RED(c) ((CARD_SUIT(c) + 1) & 2)    /* not 0 for hearts and diamonds */
#define CARD_MAKE(suit, rank) ((card_t)((suit) << 4 | (rank)))
#define CARD_SPADES 0
#define CARD_HEARTS 1
#define CARD_DIAMONDS 2
#define CARD_CLUBS 3
#define CARD_KING 13
#define CARDS_DECK 52

/* A pile: N cards, C[0] at the bottom and C[N - 1] on top. */
typedef struct card_pile_t {
    unsigned char n;
    card_t c[CARDS_DECK];
} card_pile_t;

/* cards_deck: the 52 cards into DECK, face down, in order (the spades' ace first). */
void cards_deck(card_t *deck);
/* cards_shuffle: the N cards of DECK in an order of chance (game_random). */
void cards_shuffle(card_t *deck, int n);
/* card_push: C on top of P (a pile holds 52 at most: the caller keeps the count). */
void card_push(card_pile_t *p, card_t c);
/* card_move: the top N cards of FROM onto TO as a block, in their order. */
void card_move(card_pile_t *from, card_pile_t *to, int n);
/* card_deal: the top N cards of FROM onto TO one at a time, each turned face up when UP, else face down. */
void card_deal(card_pile_t *from, card_pile_t *to, int n, int up);
/* card_name: the card as two characters and a zero into S ("AS", "TD", "QH"); gives S. */
char *card_name(card_t c, char *s);

/* Drawing, into a batch (a ui_t's: &ui.gfx). X is a multiple of 8: the card's box, of which the card covers all but
 * the first and the last column (a gap of two pixels between two boxes side by side). */
#define CARD_W 40
#define CARD_H 56
#define CARD_BYTES 200                  /* the most one card's drawing adds to a batch */
#define CARD_FACE UI_LINE               /* a face's colour */
#define CARD_STEP_TEXT 18               /* the rows of a covered card that show its rank and small suit whole */
/* card_draw: C, its face or its back, at (X, Y); H: the rows drawn from its top (CARD_H: all of it; less: the strip
 * a card over it leaves to be seen, without the large suit or the moon). */
void card_draw(gfx_t *g, int x, int y, card_t c, int h);
/* card_draw_place: the place of a pile with no card, an outline, with a MARK in it. */
void card_draw_place(gfx_t *g, int x, int y, int mark);
#define CARD_MARK_NONE 0
#define CARD_MARK_ACE 1                 /* "A": where an ace starts a foundation */
#define CARD_MARK_AGAIN 2               /* a ring: the stock is empty, and a click turns the waste over */
/* card_bitmap: a one-bit picture of W x H (rows of whole bytes, the leftmost pixel in bit 7) at (X rounded down to
 * a multiple of 8, Y), its 1s in COLOUR and its 0s in BACK: WIN_REQ_BITMAP (docs/WINDOWS.md), which libgfx has no
 * routine for, written into the batch (sent first when the record does not fit). */
void card_bitmap(gfx_t *g, unsigned char colour, unsigned char back, int x, int y, int w, int h,
                 const unsigned char *bits);

#endif
