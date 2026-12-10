/* user/include/game.h: libgame, what the games share: chance, a board of cells, counters, a timer, a face.
 *
 * libgame (user/libgame/) is a static library, as libpfs is (docs/C.md, "Static libraries"): a game carries only the
 * objects it calls. Decided 2026-12-10 (step minesweeper): the pieces every windowed game of PLAN.md's list needs
 * (Minesweeper, Solitaire, the falling-blocks game) are here rather than in libui, which is a shared library in
 * assembly for every program: a game's counter or its face is drawn through the ui_t's batch (ui.h), like any of
 * the program's own drawing, and none of it needs the library's widgets. A shared library cannot yet be written in C
 * (TD-361); when it can, this may become one.
 *   - CHANCE (random.c): a 32-bit xorshift generator (Marsaglia's: three shifts and XORs a number, no multiply),
 *     seeded from the clock or from a number a test gives, so that a board can be played again.
 *   - A BOARD of square cells (grid.c): the cell size that fits a rectangle, the board centred in it, a point to a
 *     cell (the pointer) and a cell to its rectangle.
 *   - DRAWING (draw.c): a rounded rectangle (three rectangles and four discs, as libui's pills are), digits of seven
 *     segments at any size and place (the font's text must start on a multiple of 8 pixels and is 16 tall: a cell of
 *     10 pixels needs smaller figures), a counter (digits in a dark rounded box, as a game's mines left and its
 *     time), and the face of a new-game button with its moods.
 *   - A TIMER (timer.c): the seconds of a game, counted from the window's timer events.
 *   - CARDS (cards.c, with a header of their own: cards.h): a deck, its shuffle, piles, a card's face and back drawn
 *     (step solitaire).
 * Colours are the theme's by role (ui.h: UI_BACK, UI_LINE, UI_ACCENT ...).
 */
#ifndef GAME_H
#define GAME_H

#include <ui.h>

/* Chance. */
void game_seed(unsigned long seed);     /* the sequence from SEED (any number; 0 is taken as 1) */
void game_seed_clock(void);             /* the sequence from the time of day and the time since the start */
unsigned game_random(unsigned n);       /* a number from 0 to N - 1 (N at least 1) */

/* A board of COLS x ROWS square cells of CELL pixels, its top-left corner at (X, Y). */
typedef struct game_grid_t {
    int x, y;
    int cell;
    int cols, rows;
} game_grid_t;

/* game_grid_fit: the largest cells, at most MOST pixels (and at least 1), that fit COLS x ROWS in the rectangle
 * (X, Y, W, H), the board centred in it. */
void game_grid_fit(game_grid_t *grid, int cols, int rows, int x, int y, int w, int h, int most);
/* game_grid_at: the cell under the point (PX, PY), as ROW * COLS + COL; -1 when it is on none. */
int game_grid_at(const game_grid_t *grid, int px, int py);

/* Drawing, into a batch (a ui_t's: &ui.gfx). */
void game_fill(gfx_t *g, unsigned char colour, int x, int y, int w, int h);
/* game_round_rect: a filled rectangle whose corners are rounded with radius R (at most half its height and width). */
void game_round_rect(gfx_t *g, unsigned char colour, int x, int y, int w, int h, int r);
/* game_digit: the figure of SEGMENTS (GAME_SEG_* or'ed: game_segments' answers) in a box of W x H at (X, Y). */
void game_digit(gfx_t *g, unsigned char colour, int x, int y, int w, int h, unsigned char segments);
unsigned char game_segments(int figure);        /* 0-9, GAME_MINUS, or GAME_BLANK */
#define GAME_MINUS 10
#define GAME_BLANK 11
#define GAME_SEG_ALL 0x7F
/* game_counter: VALUE in DIGITS figures (leading zeros; a minus first when it is below 0) in a counter's dark rounded
 * box of height H at (X, Y): the lit segments in COLOUR, the others dim. Gives the box's width. */
int game_counter(gfx_t *g, unsigned char colour, int x, int y, int h, long value, int digits);
int game_counter_width(int h, int digits);
/* game_face: the new-game button's face, a disc of radius R round (CX, CY), with a mood. */
void game_face(gfx_t *g, int cx, int cy, int r, int mood);
#define GAME_FACE_SMILE 0               /* a game to play */
#define GAME_FACE_OH 1                  /* a button held down over the board: will it be a mine? */
#define GAME_FACE_LOST 2                /* crossed eyes */
#define GAME_FACE_WON 3                 /* dark glasses */

/* A game's seconds, counted from timer events (ui_timer) of GAME_TIMER_JIFFIES. */
#define GAME_TIMER_JIFFIES 25           /* a quarter of a second: the shown second is late by at most that */
#define GAME_TIMER_MOST 999             /* the counter's three figures */
typedef struct game_timer_t {
    unsigned long ticks;                /* periods counted while running */
    unsigned char running;
} game_timer_t;
void game_timer_start(game_timer_t *t, ui_t *ui);       /* from 0, and the window's timer on */
void game_timer_stop(game_timer_t *t, ui_t *ui);        /* the time kept, the window's timer off */
int game_timer_tick(game_timer_t *t, unsigned periods); /* a UI_EV_TICK: 1 when the second shown has changed */
unsigned game_timer_seconds(const game_timer_t *t);     /* at most GAME_TIMER_MOST */

#endif
