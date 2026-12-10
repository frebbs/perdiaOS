/* user/solitaire/table.c: /bin/solitaire's table: where each card lies in the window, and drawing it.
 *
 * Job: the piles' places for the window's size then, and every picture of the game: the cards (cards.h), the
 * counters (libgame), the frames the keys and the pointer show, and the cards' leap when the game is won.
 *
 * THE LAYOUT: seven columns, PITCH pixels apart (48, 40 or 32: the most the table's width allows, always a multiple
 * of 8, the cards' boxes being on multiples of 8, cards.h). On the top row the stock (column 0), the waste (1, and
 * with draw three its top three cards fanned to the right by FAN pixels) and the four foundations (3-6); below them
 * the seven tableau piles, each fanned downwards: 6 rows of a face-down card show and 18 of a face-up one (its rank
 * and suit), fewer when the pile would pass the table's foot (down to 8 and 3 rows). At a pitch of 32 the columns
 * overlap by 8 pixels; the one to the right lies on top. layout() is run at every expose: the window's size can
 * change at any time (a tile split, a floating window resized).
 *
 * DRAWING A PART: draw_area(x, y, w, h) draws the part of the table in that rectangle again: a CLIP request
 * (docs/WINDOWS.md) limits the drawing to it, and every card that meets it is drawn, bottom to top, as a strip when a
 * card lies over it. A clip lasts until the batch is written, so before each card the batch is written if the card
 * might not fit (CARD_BYTES), and the clip is asked again. Every change goes through it: a pile changed is drawn from
 * its first changed card down (shown), and a frame taken off is its four sides drawn again, a few pixels wide each.
 *
 * FRAMES (overlays): the keys' cursor (the accent), the cards the keys picked up (violet), and the pointer's drag.
 * Decided 2026-12-10 (step solitaire): a drag moves an OUTLINE of the cards, not the cards, as the window server
 * moves windows (user/wm/pointer.inc): each step of the mouse draws four thin sides and draws again what the old ones
 * covered, a few strips of cards, where drawing the cards themselves would draw a column of them twice a step on a
 * 16 MHz 286. The cards move once, when the button is released.
 *
 * THE WIN: each card in turn leaps from its foundation (the kings first) and bounces along the table's foot, drawn at
 * every step of a fast timer (3 jiffies) and never rubbed out, so it leaves a trail; 8 pixels a step sideways, so its
 * text and pictures stay on their multiples of 8. A click or a key ends it and draws the table again.
 */
#include "solitaire.h"

#define DOWN_STEP 6                     /* rows of a face-down card under another */
#define DOWN_LEAST 3
#define UP_LEAST 8
#define FRAME 2                         /* a frame's sides, in pixels */

static int pitch, left, top, tab_y, bottom, fan;
static int told_w, told_h;
static int drawn_step[7];               /* each tableau pile's steps when it was last drawn (up * 16 + down) */
static int clipping, clip_x, clip_y, clip_w, clip_h;

static struct over_t {
    int shown, x, y, w, h;
} over[3];
static const unsigned char over_colour[3] = { UI_ACCENT, UI_ACCENT2, UI_ACCENT };

int anim_on;
static int anim_card, anim_x, anim_y, anim_dx, anim_dy;
static card_t anim_face;

void layout(void)
{
    int w = TABLE->w;

    pitch = w >= 6 * 48 + CARD_W ? 48 : w >= 6 * 40 + CARD_W ? 40 : 32;
    left = (TABLE->x + (w - 6 * pitch - CARD_W) / 2) & ~7;
    top = TABLE->y;
    tab_y = top + CARD_H + pitch / 4;
    bottom = TABLE->y + TABLE->h;
    fan = draw_three ? (pitch - CARD_W / 2) & ~7 : 0;
    if (verbose && (ui.win.w != told_w || ui.win.h != told_h)) {
        told_w = ui.win.w;
        told_h = ui.win.h;
        printf("solitaire: window %ux%u, pitch %d, cards at %d,%d\n", ui.win.w, ui.win.h, pitch, left, top);
    }
}

/* column_x: the left edge of pile P's column. */
static int column_x(int p)
{
    return left + pitch * (p == STOCK ? 0 : p == WASTE ? 1 : IS_FOUNDATION(p) ? p + 1 : p - TABLEAU);
}

/* steps: the rows a face-down (*DOWN) and a face-up (*UP) card of tableau pile P show under the next card. */
static void steps(int p, int *down, int *up)
{
    card_pile_t *s = &piles[p];
    int i, downs = 0, ups = 0, room = bottom - tab_y - CARD_H;

    for (i = 0; i < s->n - 1; i++)
        if (s->c[i] & CARD_UP)
            ups++;
        else
            downs++;
    *down = DOWN_STEP;
    *up = CARD_STEP_TEXT;
    if (downs * DOWN_STEP + ups * CARD_STEP_TEXT <= room)
        return;
    if (ups) {
        *up = (room - downs * DOWN_STEP) / ups;
        if (*up < UP_LEAST)
            *up = UP_LEAST;
    }
    if (downs && downs * DOWN_STEP + ups * *up > room) {
        *down = (room - ups * *up) / downs;
        if (*down < DOWN_LEAST)
            *down = DOWN_LEAST;
    }
}

void steps_drawn(void)
{
    int k, down, up;

    for (k = 0; k < 7; k++) {
        steps(TABLEAU + k, &down, &up);
        drawn_step[k] = up * 16 + down;
    }
}

/* visible_from: the lowest card of pile P that shows (on the top row only the top card, or the fan's three). */
static int visible_from(int p)
{
    int n = piles[p].n;

    if (IS_TABLEAU(p))
        return 0;
    n -= p == WASTE && fan ? 3 : 1;
    return n < 0 ? 0 : n;
}

void card_at(int p, int i, int *x, int *y, int *h)
{
    card_pile_t *s = &piles[p];
    int j, down, up, first;

    *x = column_x(p);
    *y = top;
    *h = CARD_H;
    if (p == WASTE && fan) {
        first = visible_from(p);
        if (i > first)
            *x += (i - first) * fan;
    }
    if (!IS_TABLEAU(p))
        return;
    steps(p, &down, &up);
    *y = tab_y;
    for (j = 0; j < i; j++)
        *y += s->c[j] & CARD_UP ? up : down;
    if (i < s->n - 1)
        *h = s->c[i] & CARD_UP ? up : down;
}

int first_up(int p)
{
    int i;

    for (i = 0; i < piles[p].n; i++)
        if (piles[p].c[i] & CARD_UP)
            return i;
    return piles[p].n - 1;
}

int hit(int px, int py, int *index)
{
    int p, i, x, y, h;

    for (p = PILES - 1; p >= 0; p--) {         /* the right-hand column first: it lies on top */
        for (i = piles[p].n - 1; i >= visible_from(p); i--) {
            card_at(p, i, &x, &y, &h);
            if (px > x && px < x + CARD_W - 1 && py >= y && py < y + h) {
                *index = i;
                return p;
            }
        }
        x = column_x(p);
        y = IS_TABLEAU(p) ? tab_y : top;
        if (!piles[p].n && px > x && px < x + CARD_W - 1 && py >= y && py < y + CARD_H) {
            *index = -1;
            return p;
        }
    }
    return -1;
}

int drop_target(int px, int py)
{
    int col;

    if (px < left)
        return -1;
    col = (px - left) / pitch;
    if (col > 6 || py < top)
        return -1;
    if (py >= tab_y - pitch / 4)
        return TABLEAU + col;
    return col >= 3 ? FOUNDATION + col - 3 : -1;
}

void run_rect(int p, int i, int *x, int *y, int *w, int *h)
{
    int bx, by, bh;

    *w = CARD_W;
    *h = CARD_H;
    if (i < 0 || !piles[p].n) {
        *x = column_x(p);
        *y = IS_TABLEAU(p) ? tab_y : top;
        return;
    }
    card_at(p, i, x, y, &bh);
    if (IS_TABLEAU(p)) {
        card_at(p, piles[p].n - 1, &bx, &by, &bh);
        *h = by + CARD_H - *y;
    }
}

/* ---- Drawing ---- */

/* meets: does the rectangle meet the clip's? */
static int meets(int x, int y, int w, int h)
{
    return x < clip_x + clip_w && x + w > clip_x && y < clip_y + clip_h && y + h > clip_y;
}

/* room: write the batch when a card might not fit in it, and ask for the clip again in the next. */
static void room(void)
{
    if (G->used + CARD_BYTES > GFX_BATCH) {
        gfx_flush(G);
        if (clipping)
            gfx_clip(G, clip_x, clip_y, clip_w, clip_h);
    }
}

static void frame(int k)
{
    struct over_t *o = &over[k];
    unsigned char c = over_colour[k];

    game_fill(G, c, o->x, o->y, o->w, FRAME);
    game_fill(G, c, o->x, o->y + o->h - FRAME, o->w, FRAME);
    game_fill(G, c, o->x, o->y + FRAME, FRAME, o->h - 2 * FRAME);
    game_fill(G, c, o->x + o->w - FRAME, o->y + FRAME, FRAME, o->h - 2 * FRAME);
}

/* draw_pile: the cards of pile P that meet the clip, bottom to top (or its place when it has none). */
static void draw_pile(int p)
{
    card_pile_t *s = &piles[p];
    int i, x = column_x(p), y, h, down, up;

    if (!s->n) {
        y = IS_TABLEAU(p) ? tab_y : top;
        if (meets(x, y, CARD_W, CARD_H)) {
            room();
            card_draw_place(G, x, y, IS_FOUNDATION(p) ? CARD_MARK_ACE : p == STOCK ? CARD_MARK_AGAIN : CARD_MARK_NONE);
        }
        return;
    }
    if (!IS_TABLEAU(p)) {
        for (i = visible_from(p); i < s->n; i++) {
            card_at(p, i, &x, &y, &h);
            if (meets(x, y, CARD_W, h)) {
                room();
                card_draw(G, x, y, s->c[i], h);
            }
        }
        return;
    }
    steps(p, &down, &up);
    for (i = 0, y = tab_y; i < s->n; i++, y += h) {
        h = i == s->n - 1 ? CARD_H : s->c[i] & CARD_UP ? up : down;
        if (meets(x, y, CARD_W, h)) {
            room();
            card_draw(G, x, y, s->c[i], h);
        }
    }
}

void draw_area(int x, int y, int w, int h, int clear)
{
    int p, k;

    if (x < TABLE->x) {                 /* only the table's own part */
        w -= TABLE->x - x;
        x = TABLE->x;
    }
    if (y < TABLE->y) {
        h -= TABLE->y - y;
        y = TABLE->y;
    }
    if (x + w > TABLE->x + TABLE->w)
        w = TABLE->x + TABLE->w - x;
    if (y + h > TABLE->y + TABLE->h)
        h = TABLE->y + TABLE->h - y;
    if (!drawn || w <= 0 || h <= 0)
        return;
    gfx_flush(G);
    clip_x = x;
    clip_y = y;
    clip_w = w;
    clip_h = h;
    clipping = 1;
    gfx_clip(G, x, y, w, h);
    if (clear)
        game_fill(G, UI_BACK, x, y, w, h);
    for (p = 0; p < PILES; p++)
        draw_pile(p);
    gfx_flush(G);
    clipping = 0;
    for (k = 0; k < 3; k++)
        if (over[k].shown && meets(over[k].x, over[k].y, over[k].w, over[k].h))
            frame(k);
}

void shown(int p, int from)
{
    int x, y, h, down, up, k = p - TABLEAU;

    if (!drawn)
        return;
    if (!IS_TABLEAU(p)) {
        draw_area(column_x(p), top, p == WASTE ? CARD_W + 2 * fan : CARD_W, CARD_H, 1);
        return;
    }
    steps(p, &down, &up);
    if (up * 16 + down != drawn_step[k]) {     /* the fan closed up or opened: all of the pile */
        drawn_step[k] = up * 16 + down;
        from = 0;
    }
    if (from > piles[p].n - 1)
        from = piles[p].n - 1;
    x = column_x(p);
    y = tab_y;
    if (from > 0)
        card_at(p, from, &x, &y, &h);
    draw_area(x, y, CARD_W, bottom - y, 1);
}

void draw_counters(int which)
{
    int h = STATUS->h, w = game_counter_width(h, 3), x = STATUS->x + STATUS->w - w;

    if (!drawn || h < 8)
        return;
    if (which & 1)
        game_counter(G, UI_ACCENT2, x - 8 - w, STATUS->y, h, moves, 3);
    if (which & 2)
        game_counter(G, UI_ACCENT, x, STATUS->y, h, (int)game_timer_seconds(&timer), 3);
}

/* ---- Frames ---- */

void over_show(int k, int x, int y, int w, int h)
{
    struct over_t *o = &over[k];

    over_hide(k);
    if (x + w > TABLE->x + TABLE->w)    /* kept on the table: the buttons are below it */
        x = TABLE->x + TABLE->w - w;
    if (x < TABLE->x)
        x = TABLE->x;
    if (y + h > TABLE->y + TABLE->h)
        y = TABLE->y + TABLE->h - h;
    if (y < TABLE->y)
        y = TABLE->y;
    o->x = x;
    o->y = y;
    o->w = w;
    o->h = h;
    o->shown = 1;
    if (drawn)
        frame(k);
}

void over_hide(int k)
{
    struct over_t *o = &over[k];

    if (!o->shown)
        return;
    o->shown = 0;
    draw_area(o->x, o->y, o->w, FRAME, 1);
    draw_area(o->x, o->y + o->h - FRAME, o->w, FRAME, 1);
    draw_area(o->x, o->y + FRAME, FRAME, o->h - 2 * FRAME, 1);
    draw_area(o->x + o->w - FRAME, o->y + FRAME, FRAME, o->h - 2 * FRAME, 1);
}

void over_forget(int which)
{
    int k;

    for (k = 0; k < 3; k++)
        if (which & 1 << k)
            over[k].shown = 0;
}

/* ---- The win ---- */

/* launch: the next card leaps from its foundation: the kings first, then the queens ... */
static void launch(void)
{
    int f = FOUNDATION + anim_card % 4;

    anim_face = (card_t)(CARD_MAKE(CARD_SUIT(piles[f].c[0]), CARD_KING - anim_card / 4) | CARD_UP);
    anim_x = column_x(f);
    anim_y = top;
    anim_dx = game_random(2) ? 8 : -8;
    anim_dy = -1 - (int)game_random(6);
}

void anim_start(void)
{
    anim_on = 1;
    anim_card = 0;
    launch();
    ui_timer(&ui, 3);
}

void anim_stop(void)
{
    if (!anim_on)
        return;
    anim_on = 0;
    ui_timer(&ui, 0);
    draw_area(TABLE->x, TABLE->y, TABLE->w, TABLE->h, 1);
}

void anim_step(void)
{
    if (!anim_on || !drawn)
        return;
    anim_x += anim_dx;
    anim_y += anim_dy++;
    if (anim_y + CARD_H > bottom) {     /* the bounce, losing a third */
        anim_y = bottom - CARD_H;
        anim_dy = -(anim_dy * 2 / 3);
    }
    if (anim_x + CARD_W <= TABLE->x || anim_x >= TABLE->x + TABLE->w) {
        if (++anim_card == CARDS_DECK) {
            anim_stop();
            return;
        }
        launch();
    }
    gfx_flush(G);
    gfx_clip(G, TABLE->x, TABLE->y, TABLE->w, TABLE->h);
    card_draw(G, anim_x, anim_y, anim_face, CARD_H);
    gfx_flush(G);
}
