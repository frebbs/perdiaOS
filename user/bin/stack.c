/* user/bin/stack.c: /bin/stack (on the applications disk: /apps/bin/stack), the falling-blocks game in a window.
 *
 * Job: the game of FOUR-CELL PIECES that fall into a well (PLAN.md, "the applications after the desktop session": a
 * game, as a window only, in both sessions). Seven pieces (I, O, T, S, Z, J, L), each four cells; the well is 10
 * cells wide and 20 high. A row filled across disappears and what is above falls a row; one to four rows at once
 * score more (100, 300, 500, 800 times the level). Every ten rows raise the level, and the pieces fall faster. The
 * game ends when a new piece has no room.
 *
 * The pieces come from a BAG: the seven in a random order, then the seven again, so that no piece stays away long
 * (libgame's chance, game.h). A piece is a 4 x 4 box of cells, a 16-bit mask (bit y * 4 + x); its four turns are
 * worked out once at the start by turning each cell clockwise in the piece's own box (x, y to n - 1 - y, x). A turn
 * that does not fit tries the piece a cell aside or up (a WALL KICK), so it can turn against a wall or the floor.
 *
 * The clock: the window's timer (ui_timer: a UI_EV_TICK every so many jiffies, 100 a second) is set to the time a
 * piece takes to fall one row at the level (the table "delay"), and is off while the game is paused or over, so
 * nothing wakes the program while it waits for a key and nothing is polled. A tick says how many periods went by (a
 * slow redraw loses none), and the piece falls that many rows; when it cannot, it is fixed in the well.
 *
 * Drawing (the PS/2 is slow): the well is drawn from a picture of what it shows (shown[]), and a change draws only
 * the cells that differ from it: a piece moving redraws its eight cells at most, a locked row clearing redraws the
 * rows above it. The picture is made at each change from the fixed cells, the falling piece and its GHOST (an
 * outline where it would land). An exposed part marks its cells as unknown and draws them again; a window of
 * another size fits the cells again (game_grid_fit), so it plays in a tile of any size or a window resized by
 * hand. The side panel's next piece, held piece and counters are spaces of the widget table (UI_KIND_SPACE) that
 * this program draws itself, as Minesweeper does (user/bin/mines.c).
 *
 * The keys: Left and Right move, Down falls a row (a point a row), Up or X turn clockwise, Z anticlockwise, Space
 * drops the piece at once (two points a row), C holds it (the held piece comes back later; one hold per piece), P
 * pauses, N or F2 start again, Q or Esc leave. The pointer: the left button turns, the right one drops, the middle
 * one holds; a click on a finished game starts again.
 *
 * Options: -s SEED chooses the order of the pieces from SEED rather than the clock, -t turns the clock off (the
 * piece falls only when told to: the tests), -v tells each move on standard output ("stack: T 3,0 turn 0 score 0
 * lines 0 level 1"; the tests read it on the serial line).
 */
#include <game.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys.h>

#define COLS 10
#define ROWS 20
#define CELLS (COLS * ROWS)
#define CELL_MOST 24                    /* pixels: larger cells look like a toy */
#define UNKNOWN 0xFF                    /* shown[] when a cell's picture is not known (it must be drawn) */
#define GHOST 0x10                      /* a cell's picture: the piece's number (1 to 7), and this for an outline */
#define LEVEL_MOST 15

enum { PLAYING, PAUSED, OVER };

/* The pieces, by their first turn: pairs (x, y) of the four cells in a box of N x N. */
static const char letters[7] = { 'I', 'O', 'T', 'S', 'Z', 'J', 'L' };
static const unsigned char shape[7][8] = {
    { 0, 1, 1, 1, 2, 1, 3, 1 },         /* I: a row of four */
    { 0, 0, 1, 0, 0, 1, 1, 1 },         /* O: a square */
    { 1, 0, 0, 1, 1, 1, 2, 1 },         /* T */
    { 1, 0, 2, 0, 0, 1, 1, 1 },         /* S */
    { 0, 0, 1, 0, 1, 1, 2, 1 },         /* Z */
    { 0, 0, 0, 1, 1, 1, 2, 1 },         /* J */
    { 2, 0, 0, 1, 1, 1, 2, 1 }          /* L */
};
static const unsigned char box[7] = { 4, 2, 3, 3, 3, 3, 3 };
static const unsigned char spawn_x[7] = { 3, 4, 3, 3, 3, 3, 3 };
/* The theme's accents, one to a piece (the same as the numbers of Minesweeper): cyan, yellow, violet, green, rose,
 * blue, orange. */
static const unsigned char colour_of[7] = { 14, 11, 13, 10, 9, 12, 6 };
/* Jiffies a piece takes to fall a row, by level (the first is 0.8 second). */
static const unsigned char delay[LEVEL_MOST] = { 80, 72, 64, 56, 48, 40, 32, 26, 20, 16, 13, 10, 8, 6, 4 };
static const unsigned short line_score[5] = { 0, 100, 300, 500, 800 };

static char status_text[16];            /* the line under the panel: "Paused", "Game over" or empty */

static ui_widget_t widgets[] = {
    UI_HBOX(8, 8, 0, 0),
        UI_SPACE(0, 0),                 /* the well: what is left */
        UI_VBOX(0, 4, 12, 0),           /* the side panel: 96 pixels */
            UI_LABEL("Next", UI_TEXT, 0, 0),
            UI_SPACE(0, 0),
            UI_LABEL("Hold", UI_TEXT, 0, 0),
            UI_SPACE(0, 0),
            UI_LABEL("Score", UI_TEXT, 0, 0),
            UI_SPACE(0, 0),
            UI_LABEL("Level", UI_TEXT, 0, 0),
            UI_SPACE(0, 0),
            UI_LABEL("Lines", UI_TEXT, 0, 0),
            UI_SPACE(0, 0),
            UI_LABEL(status_text, UI_ACCENT, 0, 0),
        UI_END,
    UI_END
};
#define WELL (&widgets[1])
#define NEXT_BOX (&widgets[4])
#define HOLD_BOX (&widgets[6])
#define SCORE_BOX (&widgets[8])
#define LEVEL_BOX (&widgets[10])
#define LINES_BOX (&widgets[12])
#define STATUS (&widgets[13])
enum { P_NEXT = 1, P_HOLD = 2, P_SCORE = 4, P_LEVEL = 8, P_LINES = 16, P_ALL = 31 };

static ui_t ui;
#define G (&ui.gfx)
static game_grid_t grid;
static unsigned short masks[7][4];      /* each piece's four turns */
static unsigned char board[CELLS];      /* the fixed cells: 0, or a piece's number 1 to 7 */
static unsigned char shown[CELLS];      /* what the window shows of each (UNKNOWN: not known) */
static unsigned char want[CELLS];       /* what it should show */
static unsigned char bag[7];
static int bag_left;
static int piece, turn, px, py;         /* the falling piece: which (0 to 6), its turn, its box's corner */
static int next_piece, held = -1, can_hold;
static unsigned long score;
static int lines, level, state;
static int drawn;                       /* the window has been laid out: the widgets' rectangles are known */
static int verbose, no_clock;
static int fitted_x, fitted_y, fitted_cell;     /* the geometry the shown cells were drawn for */
static int shown_w, shown_h;            /* the last window size told (-v) */
static unsigned char pointer_before;

/* ---- The pieces ---- */

/* make_masks: the four turns of each piece, each cell turned clockwise in the piece's own box. */
static void make_masks(void)
{
    int p, t, k, n, tmp, cx[4], cy[4];
    unsigned m;

    for (p = 0; p < 7; p++) {
        n = box[p];
        for (k = 0; k < 4; k++) {
            cx[k] = shape[p][2 * k];
            cy[k] = shape[p][2 * k + 1];
        }
        for (t = 0; t < 4; t++) {
            m = 0;
            for (k = 0; k < 4; k++)
                m |= 1u << (cy[k] * 4 + cx[k]);
            masks[p][t] = (unsigned short)m;
            for (k = 0; k < 4; k++) {
                tmp = cx[k];
                cx[k] = n - 1 - cy[k];
                cy[k] = tmp;
            }
        }
    }
}

/* fits: does piece P in turn T have room with its box's corner at (X, Y)? Cells above the well (Y below 0) are free:
 * a piece starts partly there, and a turn near the top may kick up. */
static int fits(int p, int t, int x, int y)
{
    unsigned m = masks[p][t];
    int k, cx, cy;

    for (k = 0; k < 16; k++)
        if (m >> k & 1) {
            cx = x + (k & 3);
            cy = y + (k >> 2);
            if (cx < 0 || cx >= COLS || cy >= ROWS || (cy >= 0 && board[cy * COLS + cx]))
                return 0;
        }
    return 1;
}

/* landing: the row the falling piece's box would stop at if it fell now. */
static int landing(void)
{
    int y = py;

    while (fits(piece, turn, px, y + 1))
        y++;
    return y;
}

/* take_from_bag: the next piece of the bag; a new bag (the seven in random order) when it is empty. */
static int take_from_bag(void)
{
    int i, j, t;

    if (!bag_left) {
        for (i = 0; i < 7; i++)
            bag[i] = (unsigned char)i;
        for (i = 6; i > 0; i--) {
            j = (int)game_random(i + 1);
            t = bag[i];
            bag[i] = bag[j];
            bag[j] = (unsigned char)t;
        }
        bag_left = 7;
    }
    return bag[--bag_left];
}

/* ---- Drawing ---- */

/* draw_cell: cell I as its picture V says: empty (a dot), a block of its piece's colour, or the ghost's outline. A
 * line of the background lies between two blocks (the block is a pixel smaller than its cell). */
static void draw_cell(int i, int v)
{
    int x = grid.x + i % COLS * grid.cell, y = grid.y + i / COLS * grid.cell;
    int s = grid.cell > 5 ? grid.cell - 1 : grid.cell, t = s >= 16 ? 2 : 1;
    unsigned char c = v ? colour_of[(v & 15) - 1] : 0;

    game_fill(G, UI_BACK, x, y, grid.cell, grid.cell);
    if (!v) {
        if (grid.cell >= 8)
            game_fill(G, UI_LINE, x + grid.cell / 2, y + grid.cell / 2, 1, 1);
    } else if (v & GHOST) {
        game_fill(G, c, x, y, s, t);
        game_fill(G, c, x, y + s - t, s, t);
        game_fill(G, c, x, y, t, s);
        game_fill(G, c, x + s - t, y, t, s);
    } else
        game_fill(G, c, x, y, s, s);
}

/* The well's frame: a thin line round the cells, 3 pixels from them, its corners cut at 45 degrees. */
static void draw_frame(void)
{
    int x0 = grid.x - 4, y0 = grid.y - 4, x1 = grid.x + grid.cell * COLS + 2, y1 = grid.y + grid.cell * ROWS + 2;

    gfx_line(G, UI_LINE, x0 + 2, y0, x1 - 2, y0);
    gfx_line(G, UI_LINE, x1, y0 + 2, x1, y1 - 2);
    gfx_line(G, UI_LINE, x1 - 2, y1, x0 + 2, y1);
    gfx_line(G, UI_LINE, x0, y1 - 2, x0, y0 + 2);
    gfx_line(G, UI_LINE, x0, y0 + 2, x0 + 2, y0);
    gfx_line(G, UI_LINE, x1 - 2, y0, x1, y0 + 2);
    gfx_line(G, UI_LINE, x1, y1 - 2, x1 - 2, y1);
    gfx_line(G, UI_LINE, x0 + 2, y1, x0, y1 - 2);
}

/* compose: into want[], the picture the well should show: the fixed cells, the falling piece's ghost, the piece. A
 * paused game shows an empty well (no looking at the pieces while the clock is off); a finished one, its cells. */
static void compose(void)
{
    unsigned m;
    int k, gy, i;

    if (state == PAUSED) {
        memset(want, 0, CELLS);
        return;
    }
    memcpy(want, board, CELLS);
    if (state == OVER)
        return;
    m = masks[piece][turn];
    gy = landing();
    for (k = 0; k < 16; k++)
        if (m >> k & 1) {
            i = (gy + (k >> 2)) * COLS + px + (k & 3);
            if (gy + (k >> 2) >= 0 && !want[i])
                want[i] = (unsigned char)(piece + 1 | GHOST);
        }
    for (k = 0; k < 16; k++)
        if (m >> k & 1 && py + (k >> 2) >= 0)
            want[(py + (k >> 2)) * COLS + px + (k & 3)] = (unsigned char)(piece + 1);
}

/* refresh: draw the cells whose picture is not what the window shows (and only those). */
static void refresh(void)
{
    int i;

    if (!drawn)
        return;
    compose();
    for (i = 0; i < CELLS; i++)
        if (want[i] != shown[i]) {
            draw_cell(i, want[i]);
            shown[i] = want[i];
        }
}

/* draw_preview: the box of widget W (a rounded frame) with piece P, its first turn, centred in it: dim when DIM. */
static void draw_preview(const ui_widget_t *w, int p, int dim)
{
    int minx = 4, maxx = 0, miny = 4, maxy = 0, k, bw, bh, c, ox, oy;
    unsigned m;

    game_round_rect(G, UI_LINE, w->x, w->y, w->w, w->h, 5);
    game_round_rect(G, UI_BACK, w->x + 1, w->y + 1, w->w - 2, w->h - 2, 4);
    if (p < 0)
        return;
    m = masks[p][0];
    for (k = 0; k < 16; k++)
        if (m >> k & 1) {
            if ((k & 3) < minx) minx = k & 3;
            if ((k & 3) > maxx) maxx = k & 3;
            if ((k >> 2) < miny) miny = k >> 2;
            if ((k >> 2) > maxy) maxy = k >> 2;
        }
    bw = maxx - minx + 1;
    bh = maxy - miny + 1;
    c = (w->w - 8) / bw;
    if ((w->h - 8) / bh < c)
        c = (w->h - 8) / bh;
    if (c > 16)
        c = 16;
    if (c < 2)
        return;
    ox = w->x + (w->w - bw * c) / 2;
    oy = w->y + (w->h - bh * c) / 2;
    for (k = 0; k < 16; k++)
        if (m >> k & 1)
            game_fill(G, dim ? UI_LINE : colour_of[p], ox + ((k & 3) - minx) * c, oy + ((k >> 2) - miny) * c, c - 1, c - 1);
}

static void draw_counter(const ui_widget_t *w, long value, int digits)
{
    int h = w->h < 28 ? w->h : 28;

    if (h >= 8)
        game_counter(G, UI_ACCENT, w->x, w->y + (w->h - h) / 2, h, value, digits);
}

/* draw_panel: the parts of the side panel that WHICH (P_*) names. */
static void draw_panel(int which)
{
    if (!drawn)
        return;
    if (which & P_NEXT)
        draw_preview(NEXT_BOX, next_piece, 0);
    if (which & P_HOLD)
        draw_preview(HOLD_BOX, held, !can_hold);
    if (which & P_SCORE)
        draw_counter(SCORE_BOX, (long)score, 6);
    if (which & P_LEVEL)
        draw_counter(LEVEL_BOX, level, 2);
    if (which & P_LINES)
        draw_counter(LINES_BOX, lines, 4);
}

/* fit: the well's cells for its space, 5 pixels in from its edges for the frame; the geometry is told (-v) when it
 * changed. 1 when the cells must all be drawn again. */
static int fit(void)
{
    int changed;

    game_grid_fit(&grid, COLS, ROWS, WELL->x + 5, WELL->y + 5, WELL->w - 10, WELL->h - 10, CELL_MOST);
    changed = grid.x != fitted_x || grid.y != fitted_y || grid.cell != fitted_cell;
    fitted_x = grid.x;
    fitted_y = grid.y;
    fitted_cell = grid.cell;
    if (verbose && (ui.win.w != shown_w || ui.win.h != shown_h || changed)) {
        shown_w = ui.win.w;
        shown_h = ui.win.h;
        printf("stack: window %ux%u, well at %d,%d, cell %d\n", ui.win.w, ui.win.h, grid.x, grid.y, grid.cell);
    }
    return changed;
}

/* draw_part: the program's own drawing in the part (x, y, w, h) of the window, an expose or the first paint: the
 * cells it touches are drawn again, and the panel when the part reaches it. */
static void draw_part(int x, int y, int w, int h)
{
    int col, row, c0, c1, r0, r1;

    if (!drawn)
        return;
    if (fit())
        memset(shown, UNKNOWN, CELLS);
    if (x < grid.x || y < grid.y || x + w > grid.x + grid.cell * COLS || y + h > grid.y + grid.cell * ROWS)
        draw_frame();
    c0 = (x - grid.x) / grid.cell;
    r0 = (y - grid.y) / grid.cell;
    c1 = (x + w - 1 - grid.x) / grid.cell;
    r1 = (y + h - 1 - grid.y) / grid.cell;
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (c1 >= COLS) c1 = COLS - 1;
    if (r1 >= ROWS) r1 = ROWS - 1;
    for (row = r0; row <= r1; row++)
        for (col = c0; col <= c1; col++)
            shown[row * COLS + col] = UNKNOWN;
    if (x + w > WELL->x + WELL->w)
        draw_panel(P_ALL);
    refresh();
}

static void set_status(const char *text, unsigned char colour)
{
    strcpy(status_text, text);
    STATUS->colour = colour;
    if (drawn)
        ui_redraw(&ui, STATUS);
}

/* ---- The game ---- */

static void tell(void)
{
    if (!verbose)
        return;
    if (state == OVER)
        printf("stack: game over, score %lu, lines %d, level %d\n", score, lines, level);
    else if (state == PAUSED)
        printf("stack: paused\n");
    else
        printf("stack: %c %d,%d turn %d next %c hold %c score %lu lines %d level %d\n", letters[piece], px, py, turn,
               letters[next_piece], held < 0 ? '-' : letters[held], score, lines, level);
}

/* clock: the window's timer for the level's speed, or off (while paused or over, or with -t). */
static void clock_set(int on)
{
    if (!no_clock)
        ui_timer(&ui, on ? delay[level - 1] : 0);
}

/* finish: after a change, draw it: the panel's parts WHICH, the cells that differ, and tell it. */
static void finish(int which)
{
    draw_panel(which);
    refresh();
    tell();
}

static void set_piece(int p)
{
    int r = 0;

    piece = p;
    turn = 0;
    px = spawn_x[p];
    while (!(masks[p][0] >> (r * 4) & 15))      /* the piece starts with its top row on the well's top row */
        r++;
    py = -r;
}

static void game_over(void)
{
    state = OVER;
    clock_set(0);
    set_status("Game over", UI_ERROR);
}

/* spawn: the next piece enters the well; the game is over when it has no room. */
static void spawn(void)
{
    set_piece(next_piece);
    next_piece = take_from_bag();
    can_hold = 1;
    if (!fits(piece, turn, px, py))
        game_over();
}

/* lock: fix the falling piece in the well, take away the rows it filled, score them, and send the next piece. 1 when
 * game is over when no room was left. */
static void lock(void)
{
    unsigned m = masks[piece][turn];
    int k, r, c, rr, full, cleared = 0, top = 0, i, want_level;

    for (k = 0; k < 16; k++)
        if (m >> k & 1) {
            if (py + (k >> 2) < 0)
                top = 1;                /* fixed above the well: no room was left */
            else
                board[(py + (k >> 2)) * COLS + px + (k & 3)] = (unsigned char)(piece + 1);
        }
    for (r = ROWS - 1; r >= 0;) {
        for (full = 1, c = 0; c < COLS; c++)
            full &= board[r * COLS + c] != 0;
        if (!full) {
            r--;
            continue;
        }
        for (rr = r; rr > 0; rr--)
            memcpy(board + rr * COLS, board + (rr - 1) * COLS, COLS);
        memset(board, 0, COLS);
        cleared++;                      /* the same row again: what fell into it may be full too */
    }
    for (i = 0; i < level; i++)
        score += line_score[cleared];
    if (score > 999999UL)
        score = 999999UL;
    lines += cleared;
    want_level = lines / 10 + 1 < LEVEL_MOST ? lines / 10 + 1 : LEVEL_MOST;
    if (verbose)
        printf("stack: locked, %d lines\n", cleared);
    if (want_level != level) {
        level = want_level;
        clock_set(1);
    }
    if (top)
        game_over();
    else
        spawn();
}

static int lock_panel(void)
{
    return P_NEXT | P_HOLD | P_SCORE | P_LEVEL | P_LINES;
}

/* new_game: an empty well, the counters at their start, the first pieces from a new bag. */
static void new_game(void)
{
    memset(board, 0, CELLS);
    memset(shown, UNKNOWN, CELLS);
    score = 0;
    lines = 0;
    level = 1;
    held = -1;
    bag_left = 0;
    state = PLAYING;
    next_piece = take_from_bag();
    set_status("", UI_ACCENT);
    spawn();
    clock_set(1);
    if (verbose)
        printf("stack: new game\n");
    finish(P_ALL);
}

static void move(int dx)
{
    if (fits(piece, turn, px + dx, py)) {
        px += dx;
        finish(0);
    }
}

static void soft(void)
{
    if (fits(piece, turn, px, py + 1)) {
        py++;
        score++;
        finish(P_SCORE);
    }
}

static void hard(void)
{
    int y = landing();

    score += 2UL * (unsigned)(y - py);
    py = y;
    lock();
    finish(lock_panel());
}

/* rotate: turn the piece by DIR (1 clockwise, 3 anticlockwise); when it does not fit where it is, a cell aside, then
 * two, or up, is tried (the wall kick). */
static void rotate(int dir)
{
    static const signed char kick[8][2] = { {0, 0}, {-1, 0}, {1, 0}, {0, -1}, {-1, -1}, {1, -1}, {-2, 0}, {2, 0} };
    int t = (turn + dir) & 3, k;

    for (k = 0; k < 8; k++)
        if (fits(piece, t, px + kick[k][0], py + kick[k][1])) {
            turn = t;
            px += kick[k][0];
            py += kick[k][1];
            finish(0);
            return;
        }
}

/* hold: put the falling piece aside and take the one held (the next piece, the first time); once for each piece. */
static void hold(void)
{
    int old = piece;

    if (!can_hold)
        return;
    if (held < 0) {
        spawn();
        held = old;
    } else {
        set_piece(held);
        held = old;
        if (!fits(piece, turn, px, py))
            game_over();
    }
    can_hold = 0;
    finish(P_NEXT | P_HOLD);
}

static void pause_toggle(void)
{
    if (state == OVER)
        return;
    state = state == PLAYING ? PAUSED : PLAYING;
    clock_set(state == PLAYING);
    set_status(state == PAUSED ? "Paused" : "", UI_WARN);
    finish(0);
}

/* fall: the clock ticked N periods: the piece falls that many rows (at most four: a program that was slow does not
 * drop it through the floor), and is fixed when it cannot. */
static void fall(int n)
{
    int which = 0;

    if (state != PLAYING)
        return;
    for (n = n > 4 ? 4 : n; n > 0 && state == PLAYING; n--) {
        if (fits(piece, turn, px, py + 1))
            py++;
        else {
            lock();
            which = lock_panel();
        }
    }
    finish(which);
}

/* ---- Events ---- */

static void pointer(unsigned char now)
{
    unsigned char pressed = now & ~pointer_before;

    pointer_before = now;
    if (state == OVER && pressed & UI_BUTTON_LEFT)
        new_game();
    else if (state == PLAYING) {
        if (pressed & UI_BUTTON_LEFT)
            rotate(1);
        if (pressed & UI_BUTTON_RIGHT)
            hard();
        if (pressed & UI_BUTTON_MIDDLE)
            hold();
    }
}

/* key: a key (no widget takes any); 0 to go on, 1 to leave. */
static int key(const ui_event_t *e)
{
    unsigned char c = UI_EVENT_CHAR(e), code = UI_EVENT_CODE(e);

    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    if (c == 'q' || c == UI_KEY_ESC)
        return 1;
    if (c == 'n' || (!c && code == 0x3C))      /* F2, as the game always had it */
        new_game();
    else if (c == 'p')
        pause_toggle();
    else if (state == OVER && (c == ' ' || c == UI_KEY_ENTER))
        new_game();
    else if (state != PLAYING)
        return 0;
    else if (!c && code == UI_CODE_LEFT)
        move(-1);
    else if (!c && code == UI_CODE_RIGHT)
        move(1);
    else if (!c && code == UI_CODE_DOWN)
        soft();
    else if ((!c && code == UI_CODE_UP) || c == 'x')
        rotate(1);
    else if (c == 'z')
        rotate(3);
    else if (c == ' ')
        hard();
    else if (c == 'c')
        hold();
    return 0;
}

/* number: the decimal number at *S; 0 when there is none. */
static long number(const char *s)
{
    long n = 0;

    while (*s >= '0' && *s <= '9')
        n = n * 10 + *s++ - '0';
    return n;
}

int main(int argc, char **argv)
{
    ui_event_t e;
    const char *seed = 0;
    int i, r;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = 1;
        else if (!strcmp(argv[i], "-t"))
            no_clock = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            seed = argv[++i];
        else {
            fputs("usage: stack [-v] [-t] [-s SEED]\n", stderr);
            return 2;
        }
    }
    if (seed)
        game_seed((unsigned long)number(seed));
    else
        game_seed_clock();
    make_masks();
    r = ui_open(&ui, "Stack", "stack", widgets);
    if (r) {
        fprintf(stderr, "stack: /dev/win: %s\n", strerror(r));
        return 1;
    }
    ui_focus(&ui, 0);
    new_game();
    for (;;) {
        r = ui_next_event(&ui, &e);
        if (r == EINTR)
            continue;
        if (r || e.type == UI_EV_CLOSE)
            break;
        switch (e.type) {
        case UI_EV_PAINT:
            drawn = 1;
            draw_part(ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh);
            break;
        case UI_EV_POINTER:
            pointer(e.mods);
            break;
        case UI_EV_KEY:
            if (key(&e))
                goto out;
            break;
        case UI_EV_TICK:
            fall((int)e.a);
            break;
        }
    }
out:
    ui_close(&ui);
    return 0;
}
