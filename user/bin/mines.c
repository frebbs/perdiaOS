/* user/bin/mines.c: /bin/mines (on the applications disk: /apps/bin/mines), Minesweeper in a window.
 *
 * Job: the game of mines on a board of square cells (PLAN.md, "the applications after the desktop session": a game,
 * as a window only, in both sessions). A number on an opened cell says how many of its eight neighbours hide a mine;
 * the game is won when every cell without a mine is open, and lost at the first mine opened. Three boards, as the
 * classic game has them: Small 9 x 9 with 10 mines, Medium 16 x 16 with 40, Large 30 x 16 with 99; or one of the
 * player's own size (an argument). The FIRST cell opened is never a mine, nor are its neighbours when the board has
 * room (so the first click opens a region): the mines are laid only then, round it.
 *
 * The window (libui, ui.h): a header with the mines left (mines less flags: a counter of seven-segment figures),
 * the face that starts a new game, and the seconds; the board; three buttons for the sizes. The header and the
 * board are spaces of the widget table (UI_KIND_SPACE) that this program draws itself through the ui_t's batch, with
 * the pieces of libgame (game.h: the board's fit, the counters, the face, the timer, chance). The board is drawn at
 * every UI_EV_PAINT for the window's size then, so it works in a tile of any size (the tiling session) and in a
 * window resized by hand (the desktop session): the cells are as large as fit, up to 32 pixels; a part exposed is
 * drawn again cell by cell.
 *
 * The pointer: the left button opens a cell on its release (the face holds its breath while it is down); on an
 * opened number whose neighbours carry as many flags it opens every other neighbour (a CHORD), as does the middle
 * button; the right button sets or takes off a flag. The keys: the arrows move a cursor (a ring in the accent),
 * Space or Enter open (or chord) under it, F flags, N or F2 start again, 1, 2 and 3 choose the size, Q or Esc leave.
 * libui gives a program the arrows only while none of its widgets has the focus (user/libui/keys.inc), so the
 * buttons give the focus back (ui_focus 0) once they are used; Tab still reaches them.
 *
 * Options: -s SEED lays the mines from SEED rather than the clock (the same board every time: the tests), -v tells
 * each move on standard output ("mines: 12 open, 1 flagged"; the tests read it on the serial line).
 */
#include <game.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys.h>

#define MOST_COLS 30
#define MOST_ROWS 16
#define CELLS_MAX (MOST_COLS * MOST_ROWS)
#define CELL_MOST 32                    /* pixels: larger cells look like a toy */

/* A cell's byte: its neighbours' mines in the low four bits, and these. */
#define MINE 0x80
#define OPEN 0x40
#define FLAG 0x20
#define COUNT 0x0F

enum { READY, PLAYING, WON, LOST };     /* READY: no mine laid yet (the first click lays them) */

static const struct { unsigned char cols, rows; unsigned short mines; } sizes[3] = {
    { 9, 9, 10 }, { 16, 16, 40 }, { 30, 16, 99 }
};
/* The figures' colours, 1 to 8: perdia night's accents, the brightest for the commonest. */
static const unsigned char number_colour[9] = { 0, 14, 10, 9, 12, 11, 6, 13, 7 };

static ui_widget_t widgets[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_SPACE(0, 5),                 /* the header: the counter, the face, the timer (40 pixels) */
        UI_SPACE(0, 0),                 /* the board: what is left */
        UI_HBOX(0, 8, 0, 3),
            UI_BUTTON("Small", 0, 0, 0),
            UI_BUTTON("Medium", 0, 0, 0),
            UI_BUTTON("Large", 0, 0, 0),
        UI_END,
    UI_END
};
#define HEADER (&widgets[1])
#define BOARD (&widgets[2])
#define SIZE_BUTTON (&widgets[4])       /* the first of the three */

static ui_t ui;
#define G (&ui.gfx)
static game_grid_t grid;
static game_timer_t timer;
static unsigned char board[CELLS_MAX];
static unsigned short stack[CELLS_MAX]; /* the cells whose neighbours a flood is still to open */
static int cols, rows, mines, cells;
static int state, flags, opened, exploded = -1;
static int cursor, cursor_shown, face = GAME_FACE_SMILE;
static int drawn;                       /* the window has been laid out: the widgets' rectangles are known */
static int verbose;
static int shown_w, shown_h, shown_cell;        /* the last geometry told (-v) */

/* ---- Drawing ---- */

/* The counter and the face in the header; WHICH: 1 the mines left, 2 the face, 4 the time. */
static void draw_header(int which)
{
    int h = HEADER->h - 8, y = HEADER->y + 4;

    if (!drawn || h < 8)
        return;
    if (which & 1)
        game_counter(G, UI_ACCENT, HEADER->x, y, h, mines - flags, 3);
    if (which & 2)
        game_face(G, HEADER->x + HEADER->w / 2, HEADER->y + HEADER->h / 2, h / 2 + 1, face);
    if (which & 4)
        game_counter(G, UI_ACCENT, HEADER->x + HEADER->w - game_counter_width(h, 3), y, h,
                     (int)game_timer_seconds(&timer), 3);
}

/* A mine in the square (x, y, s): a disc and its spikes. */
static void draw_mine(int x, int y, int s, unsigned char colour)
{
    int cx = x + s / 2, cy = y + s / 2, r = s / 4, spike = s * 3 / 10;

    gfx_line(G, colour, cx - spike, cy, cx + spike, cy);
    gfx_line(G, colour, cx, cy - spike, cx, cy + spike);
    gfx_fill_ellipse(G, colour, cx, cy, r, r);
}

/* A flag in the square (x, y, s): its pole and foot in bright text, its cloth a rose pennant (two strips, the lower
 * shorter) to the left of the pole. */
static void draw_flag(int x, int y, int s)
{
    int t = s / 10 + 1;

    game_fill(G, UI_ERROR, x + s / 5, y + s / 5, s / 2 - s / 5, s / 6 + 1);
    game_fill(G, UI_ERROR, x + s / 3, y + s / 5 + s / 6 + 1, s / 2 - s / 3, s / 6);
    game_fill(G, UI_BRIGHT, x + s / 2, y + s / 5, t, s * 3 / 5);
    game_fill(G, UI_BRIGHT, x + s / 4, y + s * 4 / 5 - t, s / 2, t);
}

/* Cell I as it is now, with the cursor's ring when the cursor is on it. */
static void draw_cell(int i)
{
    int x, y, s, h, w, t;
    unsigned char c = board[i];

    if (!drawn)
        return;
    s = grid.cell > 5 ? grid.cell - 1 : grid.cell;     /* a line of the background between two cells */
    x = grid.x + i % cols * grid.cell;
    y = grid.y + i / cols * grid.cell;
    if (c & OPEN || (state == LOST && (c & (MINE | FLAG)) == MINE)) {
        game_fill(G, i == exploded ? 1 : UI_BACK, x, y, s, s);
        if (c & MINE)
            draw_mine(x, y, s, i == exploded ? UI_BRIGHT : UI_TEXT);
        else if (c & COUNT) {
            h = s * 5 / 8;
            w = h / 2 + 1;
            t = (c & COUNT) == 1 ? (w - h / 8) / 2 : 0;    /* a 1 is its right side alone: moved to the middle */
            game_digit(G, number_colour[c & COUNT], x + (s - w) / 2 - t, y + (s - h) / 2, w, h,
                       game_segments(c & COUNT));
        }
    } else {
        game_fill(G, UI_LINE, x, y, s, s);
        if (c & FLAG)
            draw_flag(x, y, s);
        if (state == LOST && (c & (MINE | FLAG)) == FLAG) {     /* a flag where there was no mine */
            gfx_line(G, UI_ERROR, x + 1, y + 1, x + s - 2, y + s - 2);
            gfx_line(G, UI_ERROR, x + 1, y + s - 2, x + s - 2, y + 1);
        }
    }
    if (cursor_shown && i == cursor) {
        t = s >= 16 ? 2 : 1;
        game_fill(G, UI_ACCENT, x, y, s, t);
        game_fill(G, UI_ACCENT, x, y + s - t, s, t);
        game_fill(G, UI_ACCENT, x, y, t, s);
        game_fill(G, UI_ACCENT, x + s - t, y, t, s);
    }
}

/* Fit the board to its space, 5 pixels in from its edges for the frame (so that clearing the space clears the frame
 * too), and tell the geometry when it changed (-v). */
static void fit(void)
{
    game_grid_fit(&grid, cols, rows, BOARD->x + 5, BOARD->y + 5, BOARD->w - 10, BOARD->h - 10, CELL_MOST);
    if (verbose && (ui.win.w != shown_w || ui.win.h != shown_h || grid.cell != shown_cell)) {
        shown_w = ui.win.w;
        shown_h = ui.win.h;
        shown_cell = grid.cell;
        printf("mines: window %ux%u, board at %d,%d, cell %d\n", ui.win.w, ui.win.h, grid.x, grid.y, grid.cell);
    }
}

/* The board's frame: a thin line round the cells, 3 pixels from them, its corners cut at 45 degrees (a rounded
 * rectangle's discs would cover the cells, which a part exposed does not draw again). */
static void draw_frame(void)
{
    int x0 = grid.x - 4, y0 = grid.y - 4, x1 = grid.x + grid.cell * cols + 2, y1 = grid.y + grid.cell * rows + 2;

    gfx_line(G, UI_LINE, x0 + 2, y0, x1 - 2, y0);
    gfx_line(G, UI_LINE, x1, y0 + 2, x1, y1 - 2);
    gfx_line(G, UI_LINE, x1 - 2, y1, x0 + 2, y1);
    gfx_line(G, UI_LINE, x0, y1 - 2, x0, y0 + 2);
    gfx_line(G, UI_LINE, x0, y0 + 2, x0 + 2, y0);
    gfx_line(G, UI_LINE, x1 - 2, y0, x1, y0 + 2);
    gfx_line(G, UI_LINE, x1, y1 - 2, x1 - 2, y1);
    gfx_line(G, UI_LINE, x0 + 2, y1, x0, y1 - 2);
}

/* Everything of the program's own in the part of the window (x, y, w, h); CLEAR: the board's space is not empty
 * (a new board of another size is drawn over the old one). */
static void draw_part(int x, int y, int w, int h, int clear)
{
    int col, row, c0, c1, r0, r1;

    if (!drawn)
        return;
    fit();
    if (y < HEADER->y + HEADER->h && y + h > HEADER->y)
        draw_header(7);
    if (clear)
        game_fill(G, UI_BACK, BOARD->x, BOARD->y, BOARD->w, BOARD->h);
    if (x < grid.x || y < grid.y || x + w > grid.x + grid.cell * cols || y + h > grid.y + grid.cell * rows)
        draw_frame();
    c0 = (x - grid.x) / grid.cell;      /* the cells the part touches */
    r0 = (y - grid.y) / grid.cell;
    c1 = (x + w - 1 - grid.x) / grid.cell;
    r1 = (y + h - 1 - grid.y) / grid.cell;
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (c1 >= cols) c1 = cols - 1;
    if (r1 >= rows) r1 = rows - 1;
    for (row = r0; row <= r1; row++)
        for (col = c0; col <= c1; col++)
            draw_cell(row * cols + col);
}

static void draw_all(int clear)
{
    draw_part(0, 0, ui.win.w, ui.win.h, clear);
}

static void set_face(int mood)
{
    if (face != mood) {
        face = mood;
        draw_header(2);
    }
}

/* ---- The game ---- */

static void tell(void)
{
    if (verbose)
        printf("mines: %d open, %d flagged\n", opened, flags);
}

/* new_game: an empty board of COLS x ROWS with MINES to lay at the first click. */
static void new_game(int c, int r, int m)
{
    cols = c;
    rows = r;
    cells = c * r;
    mines = m < 1 ? 1 : m >= cells ? cells - 1 : m;
    memset(board, 0, sizeof board);
    state = READY;
    flags = opened = 0;
    exploded = -1;
    if (cursor >= cells)
        cursor = 0;
    face = GAME_FACE_SMILE;
    if (timer.running)
        game_timer_stop(&timer, &ui);
    timer.ticks = 0;
    if (verbose)
        printf("mines: new %dx%d, %d mines\n", cols, rows, mines);
    draw_all(1);
}

/* touching: is cell J one of cell I's eight neighbours (or I itself)? */
static int touching(int i, int j)
{
    int dc = i % cols - j % cols, dr = i / cols - j / cols;

    return dc >= -1 && dc <= 1 && dr >= -1 && dr <= 1;
}

/* neighbours: cell I's neighbours into N (up to eight); gives how many. */
static int neighbours(int i, int *n)
{
    int col = i % cols, row = i / cols, dc, dr, k = 0;

    for (dr = -1; dr <= 1; dr++)
        for (dc = -1; dc <= 1; dc++)
            if ((dc || dr) && col + dc >= 0 && col + dc < cols && row + dr >= 0 && row + dr < rows)
                n[k++] = (row + dr) * cols + col + dc;
    return k;
}

/* lay: the mines, anywhere but cell FIRST and (when the rest has room for them) its neighbours; then each cell's
 * count. */
static void lay(int first)
{
    int i, j, k, laid = 0, n[8], spare = 0, safe;

    for (i = 0; i < cells; i++)
        spare += !touching(first, i);
    safe = mines <= spare;              /* else only FIRST itself is kept clear */
    while (laid < mines) {
        i = game_random(cells);
        if (board[i] & MINE || i == first || (safe && touching(first, i)))
            continue;
        board[i] |= MINE;
        laid++;
    }
    for (i = 0; i < cells; i++)
        for (j = neighbours(i, n), k = 0; k < j; k++)
            if (board[n[k]] & MINE)
                board[i]++;
    if (verbose) {
        printf("mines: board\n");
        for (i = 0; i < rows; i++) {
            printf("mines: ");
            for (j = 0; j < cols; j++) {
                k = board[i * cols + j];
                putchar(k & MINE ? '*' : '0' + (k & COUNT));
            }
            putchar('\n');
        }
    }
    state = PLAYING;
    game_timer_start(&timer, &ui);
}

static void lose(int i)
{
    state = LOST;
    exploded = i;
    game_timer_stop(&timer, &ui);
    face = GAME_FACE_LOST;
    draw_all(0);
    if (verbose)
        printf("mines: lost at %d,%d\n", i % cols, i / cols);
}

static void win(void)
{
    int i;

    state = WON;
    for (i = 0; i < cells; i++)
        if (board[i] & MINE && !(board[i] & FLAG)) {
            board[i] |= FLAG;
            flags++;
            draw_cell(i);
        }
    game_timer_stop(&timer, &ui);
    face = GAME_FACE_WON;
    draw_header(7);
    if (verbose)
        printf("mines: won in %u s\n", game_timer_seconds(&timer));
}

/* reveal: open cell I and, when no mine is near it, the region round it (a flood by a stack, each cell put on it
 * once: it is marked open first). 1 when I was a mine. */
static int reveal(int i)
{
    int top = 0, j, k, n[8];

    if (board[i] & (OPEN | FLAG))
        return 0;
    if (board[i] & MINE) {
        board[i] |= OPEN;
        lose(i);
        return 1;
    }
    board[i] |= OPEN;
    opened++;
    draw_cell(i);
    if (!(board[i] & COUNT))
        stack[top++] = i;
    while (top) {
        i = stack[--top];
        for (j = neighbours(i, n), k = 0; k < j; k++)
            if (!(board[n[k]] & (OPEN | FLAG))) {
                board[n[k]] |= OPEN;
                opened++;
                draw_cell(n[k]);
                if (!(board[n[k]] & COUNT))
                    stack[top++] = n[k];
            }
    }
    return 0;
}

/* chord: on an opened number whose neighbours carry as many flags, open the others. */
static void chord(int i)
{
    int j, k, n[8], flagged = 0;

    if (!(board[i] & OPEN) || !(board[i] & COUNT))
        return;
    for (j = neighbours(i, n), k = 0; k < j; k++)
        flagged += (board[n[k]] & FLAG) != 0;
    if (flagged != (board[i] & COUNT))
        return;
    for (k = 0; k < j; k++)
        if (reveal(n[k]))
            return;
}

/* act: what a click or Space does to cell I: open it (laying the mines at the first), or chord on it. */
static void act(int i)
{
    if (i < 0 || state > PLAYING)
        return;
    if (state == READY)
        lay(i);
    if (board[i] & OPEN)
        chord(i);
    else if (reveal(i))
        return;
    if (opened == cells - mines)
        win();
    else
        tell();
}

static void flag(int i)
{
    if (i < 0 || state > PLAYING || board[i] & OPEN)
        return;
    board[i] ^= FLAG;
    flags += board[i] & FLAG ? 1 : -1;
    draw_cell(i);
    draw_header(1);
    tell();
}

static void choose(int size)
{
    new_game(sizes[size].cols, sizes[size].rows, sizes[size].mines);
}

/* ---- Events ---- */

/* on_face: is the point on the face? (Its square, which is near enough.) */
static int on_face(int x, int y)
{
    int r = HEADER->h / 2;

    return x >= HEADER->x + HEADER->w / 2 - r && x < HEADER->x + HEADER->w / 2 + r && y >= HEADER->y
        && y < HEADER->y + HEADER->h;
}

static void pointer(int x, int y, unsigned char now)
{
    static unsigned char before;
    unsigned char pressed = now & ~before, released = before & ~now;
    int i = game_grid_at(&grid, x, y);

    before = now;
    if (pressed & UI_BUTTON_LEFT && i >= 0 && state <= PLAYING)
        set_face(GAME_FACE_OH);
    if (released & UI_BUTTON_LEFT) {
        if (state <= PLAYING)
            set_face(GAME_FACE_SMILE);
        if (on_face(x, y))
            new_game(cols, rows, mines);
        else
            act(i);
    }
    if (pressed & UI_BUTTON_RIGHT)
        flag(i);
    if (released & UI_BUTTON_MIDDLE && i >= 0 && state == PLAYING) {
        chord(i);
        if (state == PLAYING && opened == cells - mines)
            win();
    }
}

static void move_cursor(int dc, int dr)
{
    int col = cursor % cols + dc, row = cursor / cols + dr, old = cursor;

    if (col < 0 || col >= cols || row < 0 || row >= rows)
        return;
    cursor = row * cols + col;
    draw_cell(old);
    draw_cell(cursor);
}

/* key: a key no widget took; 0 to go on, 1 to leave. */
static int key(ui_event_t *e)
{
    unsigned char c = UI_EVENT_CHAR(e), code = UI_EVENT_CODE(e);

    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    if (ui.focus) {                     /* Tab had put the focus on a button: the board's keys take it back */
        ui_focus(&ui, 0);
        if (c == UI_KEY_ESC)
            return 0;
    }
    if (c == 'q' || c == UI_KEY_ESC)
        return 1;
    if (!cursor_shown && (c == ' ' || c == UI_KEY_ENTER || c == 'f' || (!c && code >= UI_CODE_UP && code <= UI_CODE_DOWN))) {
        cursor_shown = 1;               /* the first key shows the cursor where it is */
        draw_cell(cursor);
        if (c != ' ' && c != UI_KEY_ENTER && c != 'f')
            return 0;
    }
    if (!c && code == UI_CODE_UP)
        move_cursor(0, -1);
    else if (!c && code == UI_CODE_DOWN)
        move_cursor(0, 1);
    else if (!c && code == UI_CODE_LEFT)
        move_cursor(-1, 0);
    else if (!c && code == UI_CODE_RIGHT)
        move_cursor(1, 0);
    else if (c == ' ' || c == UI_KEY_ENTER)
        act(cursor);
    else if (c == 'f')
        flag(cursor);
    else if (c == 'n' || (!c && code == 0x3C))  /* F2, as the game always had it */
        new_game(cols, rows, mines);
    else if (c >= '1' && c <= '3')
        choose(c - '1');
    return 0;
}

/* number: the decimal number at *S, which moves past it; -1 when there is none. */
static long number(const char **s)
{
    long n = -1;

    while (**s >= '0' && **s <= '9')
        n = (n < 0 ? 0 : n * 10) + *(*s)++ - '0';
    return n;
}

/* board_argument: "small", "medium", "large", or COLSxROWS,MINES; 0, or -1 when it is none of them. */
static int board_argument(const char *s)
{
    static const char *const names[3] = { "small", "medium", "large" };
    long c, r, m;
    int i;

    for (i = 0; i < 3; i++)
        if (!strcmp(s, names[i])) {
            choose(i);
            return 0;
        }
    c = number(&s);
    if (*s++ != 'x')
        return -1;
    r = number(&s);
    if (*s++ != ',')
        return -1;
    m = number(&s);
    if (*s || c < 2 || c > MOST_COLS || r < 2 || r > MOST_ROWS || m < 1)
        return -1;
    new_game((int)c, (int)r, (int)m);
    return 0;
}

int main(int argc, char **argv)
{
    ui_event_t e;
    const char *seed = 0, *size = 0;
    int i, r;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            seed = argv[++i];
        else if (!size && argv[i][0] != '-')
            size = argv[i];
        else {
            fputs("usage: mines [-v] [-s SEED] [small|medium|large|COLSxROWS,MINES]\n", stderr);
            return 2;
        }
    }
    if (seed)
        game_seed((unsigned long)number(&seed));
    else
        game_seed_clock();
    if (size && board_argument(size) < 0) {
        fprintf(stderr, "mines: %s: not a board (small, medium, large, or up to 30x16 with its mines: 9x9,10)\n",
                size);
        return 2;
    }
    if (!size)
        choose(0);
    r = ui_open(&ui, "Mines", "mines", widgets);
    if (r) {
        fprintf(stderr, "mines: /dev/win: %s\n", strerror(r));
        return 1;
    }
    ui_focus(&ui, 0);
    for (;;) {
        r = ui_next_event(&ui, &e);
        if (r == EINTR)
            continue;
        if (r || e.type == UI_EV_CLOSE)
            break;
        switch (e.type) {
        case UI_EV_PAINT:
            drawn = 1;
            draw_part(ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh, 0);
            break;
        case UI_EV_POINTER:
            pointer((short)e.a, (short)e.b, e.mods);
            break;
        case UI_EV_KEY:
            if (key(&e))
                goto out;
            break;
        case UI_EV_ACTIVATE:
            if (e.widget >= SIZE_BUTTON && e.widget < SIZE_BUTTON + 3)
                choose((int)(e.widget - SIZE_BUTTON));
            ui_focus(&ui, 0);
            break;
        case UI_EV_TICK:
            if (game_timer_tick(&timer, e.a))
                draw_header(4);
            break;
        }
    }
out:
    ui_close(&ui);
    return 0;
}
