/* user/solitaire/rules.c: /bin/solitaire's rules: Klondike's deal, the moves it allows, and taking moves back.
 *
 * Job: the game's state, the thirteen piles (solitaire.h), changed only here. KLONDIKE: the shuffled deck is dealt
 * into seven piles of 1 to 7 cards, row by row, the last of each face up; the other 24 are the STOCK. A card goes
 *   - onto a FOUNDATION when it is the ace of an empty one, or the next rank of the foundation's suit;
 *   - onto a TABLEAU pile when it is one rank below that pile's top card and of the other colour, with the cards on
 *     it (a run is always in order: cards only ever arrive in order); onto an empty pile only a king;
 *   - from the stock to the waste, one at a time or three (draw three), turned up; an empty stock takes the waste back,
 *     turned down, as often as the player likes.
 * A tableau pile whose top card is left face down by a move has it turned up, as part of that move.
 *
 * TAKING BACK: each move is remembered (a ring of the last 256) as its two piles, how many cards, and whether a card
 * was turned up. A block moved goes back as a block; cards dealt one at a time (the stock to the waste, or the waste
 * back to the stock) are dealt back the same way, which puts them in their first order (card_deal, cards.h). A move
 * taken back counts as a move. With -v every move is told on standard output ("solitaire: T3>F1 AS, 4 moves"), for
 * the tests.
 */
#include "solitaire.h"
#include <string.h>

#define HISTORY 256
#define TURNED 1                        /* the pile left had its new top card turned up */
#define DEALT 2                         /* one at a time, each turned over: the stock dealt, or the waste taken back */

typedef struct step_t {
    unsigned char from, to, count, flags;
} step_t;

static step_t history[HISTORY];
static unsigned char next_step;         /* where the next move is written (the ring wraps by itself) */
static int kept;                        /* moves that can be taken back, at most HISTORY */

/* pile_name: pile P as the log writes it, into S (4 bytes): S, W, F1-F4, T1-T7. */
void pile_name(int p, char *s)
{
    s[0] = "SWFFFFTTTTTTT"[p];
    s[1] = p < FOUNDATION ? 0 : (char)('1' + p - (p < TABLEAU ? FOUNDATION : TABLEAU));
    s[2] = 0;
}

/* show_pile: pile P on one line of the log, the face-down cards in small letters. */
static void show_pile(int p)
{
    char name[4], card[3];
    int i;

    pile_name(p, name);
    printf("solitaire: %s", name);
    for (i = 0; i < piles[p].n; i++) {
        card_name(piles[p].c[i], card);
        if (!(piles[p].c[i] & CARD_UP)) {
            card[0] |= 0x20;
            card[1] |= 0x20;
        }
        printf(" %s", card);
    }
    putchar('\n');
}

void deal(void)
{
    card_t deck[CARDS_DECK];
    int row, col, next = 0;

    memset(piles, 0, sizeof piles);
    kept = 0;
    cards_deck(deck);
    if (!nearly_won)
        cards_shuffle(deck, CARDS_DECK);
    else {                              /* -t: the aces to the queens home, a king on four piles */
        for (col = 0; col < 4; col++) {
            for (row = 0; row < CARD_KING - 1; row++)
                card_push(&piles[FOUNDATION + col], (card_t)(deck[next++] | CARD_UP));
            card_push(&piles[TABLEAU + col], (card_t)(deck[next++] | CARD_UP));
        }
        next = CARDS_DECK;
    }
    for (row = 0; row < 7 && !nearly_won; row++)
        for (col = row; col < 7; col++, next++)
            card_push(&piles[TABLEAU + col], (card_t)(row == col ? deck[next] | CARD_UP : deck[next]));
    while (next < CARDS_DECK)
        card_push(&piles[STOCK], deck[next++]);
    if (verbose) {
        printf("solitaire: new game, draw %d\n", draw_three ? 3 : 1);
        for (col = 0; col < 7; col++)
            show_pile(TABLEAU + col);
        show_pile(STOCK);
    }
}

/* can_take: may the cards of pile P from I to its top be picked up? */
int can_take(int p, int i)
{
    card_pile_t *s = &piles[p];

    if (p == STOCK || i < 0 || i >= s->n || !(s->c[i] & CARD_UP))
        return 0;
    return IS_TABLEAU(p) || i == s->n - 1;
}

/* can_drop: may the cards of pile P from I go onto pile TO? */
static int can_drop(int p, int i, int to)
{
    card_pile_t *d = &piles[to];
    card_t c = piles[p].c[i], t = d->n ? d->c[d->n - 1] : 0;

    if (to == p || to < FOUNDATION)
        return 0;
    if (IS_FOUNDATION(to))
        return i == piles[p].n - 1 && (d->n ? CARD_SUIT(t) == CARD_SUIT(c) && CARD_RANK(c) == CARD_RANK(t) + 1
                                            : CARD_RANK(c) == 1);
    if (!d->n)
        return CARD_RANK(c) == CARD_KING;
    return !CARD_RED(t) != !CARD_RED(c) && CARD_RANK(t) == CARD_RANK(c) + 1;
}

/* remember: a move for taking back. */
static void remember(int from, int to, int count, int flags)
{
    step_t *s = &history[next_step++];

    s->from = (unsigned char)from;
    s->to = (unsigned char)to;
    s->count = (unsigned char)count;
    s->flags = (unsigned char)flags;
    if (kept < HISTORY)
        kept++;
}

/* counted: a move made: the counter, the clock at the first, the log (FROM>TO and the card at AT of pile TO, or
 * WHAT), and the end when every card is home. */
static void counted(int from, int to, int at, const char *what)
{
    char a[4], b[4], card[3];
    int f, home = 0;

    moves++;
    if (state == PLAYING && !timer.running)
        game_timer_start(&timer, &ui);
    draw_counters(1);
    if (verbose) {
        if (what)
            printf("solitaire: %s, %d moves\n", what, moves);
        else {
            pile_name(from, a);
            pile_name(to, b);
            printf("solitaire: %s>%s %s, %d moves\n", a, b, card_name(piles[to].c[at], card), moves);
        }
    }
    for (f = FOUNDATION; f < TABLEAU; f++)
        home += piles[f].n;
    if (home == CARDS_DECK && state == PLAYING) {
        state = WON;
        game_timer_stop(&timer, &ui);
        draw_counters(2);
        if (verbose)
            printf("solitaire: won in %d moves, %u s\n", moves, game_timer_seconds(&timer));
        anim_start();
    }
}

int move(int p, int i, int to)
{
    card_pile_t *s = &piles[p];
    int k, at = piles[to].n, flags = 0;

    if (state != PLAYING || !can_take(p, i) || !can_drop(p, i, to))
        return -1;
    k = s->n - i;
    card_move(s, &piles[to], k);
    if (IS_TABLEAU(p) && s->n && !(s->c[s->n - 1] & CARD_UP)) {
        s->c[s->n - 1] |= CARD_UP;
        flags = TURNED;
    }
    remember(p, to, k, flags);
    shown(p, i - 1);
    shown(to, at);
    counted(p, to, at, 0);
    return 0;
}

int draw_stock(void)
{
    int k = piles[STOCK].n;

    if (state != PLAYING || (!k && !piles[WASTE].n))
        return -1;
    if (k) {
        if (k > (draw_three ? 3 : 1))
            k = draw_three ? 3 : 1;
        card_deal(&piles[STOCK], &piles[WASTE], k, 1);
        remember(STOCK, WASTE, k, DEALT);
    } else {
        k = piles[WASTE].n;
        card_deal(&piles[WASTE], &piles[STOCK], k, 0);
        remember(WASTE, STOCK, k, DEALT);
    }
    shown(STOCK, 0);
    shown(WASTE, 0);
    if (piles[WASTE].n)
        counted(STOCK, WASTE, piles[WASTE].n - 1, 0);
    else
        counted(WASTE, STOCK, 0, "W>S");
    return 0;
}

int undo(void)
{
    step_t *s;
    card_pile_t *from, *to;
    int at;

    if (state != PLAYING || !kept)
        return -1;
    s = &history[--next_step];
    kept--;
    from = &piles[s->from];
    to = &piles[s->to];
    at = to->n - s->count;
    if (s->flags & DEALT)
        card_deal(to, from, s->count, s->from == WASTE);
    else {
        if (s->flags & TURNED)
            from->c[from->n - 1] &= ~CARD_UP;
        card_move(to, from, s->count);
    }
    shown(s->from, from->n - s->count - 1);
    shown(s->to, at - 1);
    counted(0, 0, 0, "undo");
    return 0;
}

int to_foundation(int p)
{
    int f, i = piles[p].n - 1;

    if (p < WASTE || IS_FOUNDATION(p) || i < 0)
        return -1;
    for (f = FOUNDATION; f < TABLEAU; f++)
        if (can_take(p, i) && can_drop(p, i, f))
            return move(p, i, f);
    return -1;
}
