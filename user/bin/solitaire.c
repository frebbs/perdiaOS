/* user/bin/solitaire.c: /bin/solitaire (on the applications disk: /apps/bin/solitaire), Klondike patience in a window.
 *
 * Job: the game of patience most people know (PLAN.md, "the applications after the desktop session": a game, as a
 * window only, in both sessions): build four foundations, one a suit, from the ace up to the king, from a tableau of
 * seven piles built down in alternate colours and a stock dealt one card at a time, or three (draw three). The rules
 * and the taking back of moves are user/solitaire/rules.c, the table's layout and drawing user/solitaire/table.c (the
 * cards themselves: the card library, user/include/cards.h, in libgame); this file starts the game and turns the
 * pointer, the keys and the buttons into moves.
 *
 * The window (libui, ui.h): the table, a space of the widget table that the program draws itself, as large as the
 * window allows (any size: a tile in the tiling session, a window resized by hand in the desktop session; it is laid
 * out and drawn again at every expose); under it the buttons New, Undo and Draw 1 / Draw 3, and the counters: the
 * moves and the seconds (libgame's counter and timer; the clock starts at the first move).
 *
 * THE POINTER: a card dragged with the left button carries the cards on it; an outline follows the pointer and the
 * cards move when the button is released over the pile they may go to (else nothing moves). A click on the stock deals
 * (or, when it is empty, turns the waste back); a double click on a top card, or a click of the right button, sends
 * it to a foundation it fits.
 * THE KEYS: the arrows move a cursor (a frame in the accent) between the piles, and Up and Down along a pile's
 * face-up cards; Space or Enter picks the cards from the cursor up (a violet frame) and puts them down on the pile the
 * cursor is moved to (or deals, on the stock); F sends the top card to a foundation, D deals, U or Backspace takes the
 * last move back, N or F2 deals a new game, 1 and 3 draw one or three, Esc puts back what was picked up, Q or Esc
 * leaves. libui gives a program the arrows only while none of its widgets has the focus, so the buttons give it back
 * once used (as /bin/mines does).
 *
 * Options: -s SEED shuffles from SEED rather than the clock (the same deal every time: the tests), -3 draws three,
 * -v tells the deal and every move on standard output ("solitaire: T3>F1 AS, 4 moves"; the tests read it), -t deals
 * a game four moves from its end (the aces to the queens home, the kings on the tableau), for the test of the win.
 */
#include "../solitaire/solitaire.h"
#include <string.h>
#include <errno.h>
#include <sys.h>

#define DOUBLE_CLICK 500                /* milliseconds between the two clicks of a double click, at most */

static char draw_caption[] = "Draw 1";
ui_widget_t widgets[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_SPACE(0, 0),                 /* the table */
        UI_HBOX(0, 8, 0, 3),
            UI_BUTTON("New", 6, 0, 0),
            UI_BUTTON("Undo", 6, 0, 0),
            UI_BUTTON(draw_caption, 8, 0, 0),
            UI_SPACE(0, 3),             /* the counters */
        UI_END,
    UI_END
};
#define NEW_BUTTON (&widgets[3])
#define UNDO_BUTTON (&widgets[4])
#define DRAW_BUTTON (&widgets[5])

ui_t ui;
card_pile_t piles[PILES];
game_timer_t timer;
int state, moves, draw_three, verbose, drawn, nearly_won;

static int cursor_p = TABLEAU, cursor_i, cursor_shown;
static int held_p = -1, held_i;         /* the cards the keys picked up: pile and first card; -1: none */
static int down_p = -1, down_i, down_x, down_y, dragging;      /* the card the left button was pressed on */
static int last_p = -1, last_i;         /* the last click, for a double click */
static unsigned long last_ms;

/* ---- The frames of the keys ---- */

/* cursor_fix: the cursor on a card that is there: on the tableau one of the face-up cards, elsewhere the top. */
static void cursor_fix(void)
{
    int n = piles[cursor_p].n, f = first_up(cursor_p);

    if (!IS_TABLEAU(cursor_p) || cursor_i > n - 1)
        cursor_i = n - 1;
    if (cursor_i < f)
        cursor_i = f;
}

static void marks_hide(void)
{
    over_hide(OVER_CURSOR);
    over_hide(OVER_HELD);
}

/* marks_show: the frames of the cards picked up and of the cursor where they are now. */
static void marks_show(void)
{
    int x, y, w, h;

    if (held_p >= 0) {
        run_rect(held_p, held_i, &x, &y, &w, &h);
        over_show(OVER_HELD, x, y, w, h);
    }
    if (cursor_shown) {
        cursor_fix();
        run_rect(cursor_p, cursor_i, &x, &y, &w, &h);
        over_show(OVER_CURSOR, x, y, w, h);
    }
}

/* ---- Moves ---- */

static void no_move(void)
{
    if (verbose)
        printf("solitaire: no move\n");
}

static void new_game(void)
{
    anim_on = 0;
    if (timer.running)
        game_timer_stop(&timer, &ui);
    timer.ticks = 0;
    state = PLAYING;
    moves = 0;
    held_p = down_p = last_p = -1;
    dragging = 0;
    over_forget(7);
    deal();
    draw_area(TABLE->x, TABLE->y, TABLE->w, TABLE->h, 1);
    steps_drawn();
    draw_counters(3);
    marks_show();
}

static void set_draw(int three)
{
    draw_three = three;
    strcpy(draw_caption, three ? "Draw 3" : "Draw 1");
    ui_redraw(&ui, DRAW_BUTTON);
    if (drawn) {
        layout();
        draw_area(TABLE->x, TABLE->y, TABLE->w, CARD_H, 1);
    }
    if (verbose)
        printf("solitaire: draw %d\n", three ? 3 : 1);
}

/* take_back: the last move taken back. */
static void take_back(void)
{
    held_p = -1;
    if (undo() < 0)
        no_move();
}

static unsigned long now_ms(void)
{
    struct timespec t;

    t.tv_sec = t.tv_nsec = 0;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* click: the left button pressed and released on card I of pile P, unmoved: the stock deals, a second click soon on
 * the same top card sends it to a foundation. */
static void click(int p, int i)
{
    unsigned long t = now_ms();

    if (p == STOCK) {
        held_p = -1;
        if (draw_stock() < 0)
            no_move();
        last_p = -1;
    } else if (p == last_p && i == last_i && i == piles[p].n - 1 && t - last_ms < DOUBLE_CLICK) {
        if (to_foundation(p) < 0)
            no_move();
        last_p = -1;
    } else {
        last_p = p;
        last_i = i;
        last_ms = t;
    }
}

/* ---- Events ---- */

static void pointer(int x, int y, unsigned char now)
{
    static unsigned char before;
    unsigned char pressed = now & ~before, released = before & ~now;
    int rx, ry, rw, rh, to, p, i;

    before = now;
    if (anim_on) {
        if (pressed)
            anim_stop();
        return;
    }
    if (pressed & UI_BUTTON_LEFT) {
        down_p = hit(x, y, &down_i);
        down_x = x;
        down_y = y;
        dragging = 0;
    }
    if (now & UI_BUTTON_LEFT && down_p >= 0 && can_take(down_p, down_i)) {
        if (!dragging && (x - down_x > 2 || down_x - x > 2 || y - down_y > 2 || down_y - y > 2)) {
            dragging = 1;
            marks_hide();
        }
        if (dragging) {
            run_rect(down_p, down_i, &rx, &ry, &rw, &rh);
            over_show(OVER_DRAG, rx + x - down_x, ry + y - down_y, rw, rh);
        }
    }
    if (released & UI_BUTTON_LEFT) {
        if (dragging) {
            over_hide(OVER_DRAG);
            held_p = -1;
            to = drop_target(x, y);
            if (to < 0 || move(down_p, down_i, to) < 0)
                no_move();
            marks_show();
        } else if (down_p >= 0) {
            marks_hide();
            click(down_p, down_i);
            marks_show();
        }
        dragging = 0;
        down_p = -1;
    }
    if (pressed & UI_BUTTON_RIGHT) {
        p = hit(x, y, &i);
        marks_hide();
        held_p = -1;
        if (p < 0 || to_foundation(p) < 0)
            no_move();
        marks_show();
    }
}

/* cursor_move: the cursor DX piles across its row, or DY rows down (on the tableau first along the face-up cards). */
static void cursor_move(int dx, int dy)
{
    static const signed char top_row[7] = { STOCK, WASTE, WASTE, FOUNDATION, FOUNDATION + 1, FOUNDATION + 2,
                                            FOUNDATION + 3 };
    int col = cursor_p == STOCK ? 0 : cursor_p == WASTE ? 1 : IS_FOUNDATION(cursor_p) ? cursor_p + 1
            : cursor_p - TABLEAU;

    if (IS_TABLEAU(cursor_p) && dy < 0 && cursor_i > first_up(cursor_p)) {
        cursor_i--;
        return;
    }
    if (IS_TABLEAU(cursor_p) && dy > 0 && cursor_i < piles[cursor_p].n - 1) {
        cursor_i++;
        return;
    }
    if (dx && !IS_TABLEAU(cursor_p) && col == 1 && dx > 0)
        col = 2;                        /* the waste's right-hand neighbour is the first foundation */
    col += dx;
    if (col < 0 || col > 6)
        return;
    if (dy < 0 && IS_TABLEAU(cursor_p))
        cursor_p = top_row[col];
    else if (dy > 0 && !IS_TABLEAU(cursor_p))
        cursor_p = TABLEAU + col;
    else if (dx)
        cursor_p = IS_TABLEAU(cursor_p) ? TABLEAU + col : top_row[col];
    cursor_i = piles[cursor_p].n - 1;
}

/* pick: Space or Enter: deal on the stock; else pick the cards from the cursor up, or put the picked ones down. */
static void pick(void)
{
    if (held_p >= 0) {
        if (cursor_p != held_p && move(held_p, held_i, cursor_p) < 0)
            no_move();
        held_p = -1;
    } else if (cursor_p == STOCK) {
        if (draw_stock() < 0)
            no_move();
    } else if (can_take(cursor_p, cursor_i)) {
        held_p = cursor_p;
        held_i = cursor_i;
    } else
        no_move();
}

/* key: a key no widget took; 0 to go on, 1 to leave. */
static int key(ui_event_t *e)
{
    unsigned char c = UI_EVENT_CHAR(e), code = UI_EVENT_CODE(e);

    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    if (ui.focus) {                     /* Tab had put the focus on a button: the table's keys take it back */
        ui_focus(&ui, 0);
        if (c == UI_KEY_ESC)
            return 0;
    }
    if (c == 'q')
        return 1;
    if (anim_on) {
        anim_stop();
        return 0;
    }
    if (c == UI_KEY_ESC && held_p < 0)
        return 1;
    marks_hide();
    if (!cursor_shown && (c == ' ' || c == UI_KEY_ENTER || c == 'f' || (!c && code >= UI_CODE_UP && code <= UI_CODE_DOWN))) {
        cursor_shown = 1;               /* the first of these keys shows the cursor where it is */
        if (!c) {
            marks_show();
            return 0;
        }
    }
    if (!c && code == UI_CODE_UP)
        cursor_move(0, -1);
    else if (!c && code == UI_CODE_DOWN)
        cursor_move(0, 1);
    else if (!c && code == UI_CODE_LEFT)
        cursor_move(-1, 0);
    else if (!c && code == UI_CODE_RIGHT)
        cursor_move(1, 0);
    else if (c == ' ' || c == UI_KEY_ENTER)
        pick();
    else if (c == UI_KEY_ESC)
        held_p = -1;
    else if (c == 'f') {
        held_p = -1;
        if (to_foundation(cursor_p) < 0)
            no_move();
    } else if (c == 'd') {
        held_p = -1;
        if (draw_stock() < 0)
            no_move();
    } else if (c == 'u' || c == UI_KEY_BACKSPACE)
        take_back();
    else if (c == 'n' || (!c && code == 0x3C))  /* F2, as the game always had it */
        new_game();
    else if (c == '1' || c == '3')
        set_draw(c == '3');
    marks_show();
    return 0;
}

/* number: the decimal number at S; 0 when there is none. */
static unsigned long number(const char *s)
{
    unsigned long n = 0;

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
        else if (!strcmp(argv[i], "-3"))
            draw_three = 1;
        else if (!strcmp(argv[i], "-t"))
            nearly_won = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            seed = argv[++i];
        else {
            fputs("usage: solitaire [-v] [-3] [-t] [-s SEED]\n", stderr);
            return 2;
        }
    }
    if (seed)
        game_seed(number(seed));
    else
        game_seed_clock();
    if (draw_three)
        strcpy(draw_caption, "Draw 3");
    new_game();
    r = ui_open(&ui, "Solitaire", "solitaire", widgets);
    if (r) {
        fprintf(stderr, "solitaire: /dev/win: %s\n", strerror(r));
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
            layout();
            steps_drawn();
            over_forget(1 << OVER_CURSOR | 1 << OVER_HELD);     /* drawn again where they are */
            marks_show();
            draw_area(ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh, 0);
            if (ui.win.ey + ui.win.eh > STATUS->y)
                draw_counters(3);
            break;
        case UI_EV_POINTER:
            pointer((short)e.a, (short)e.b, e.mods);
            break;
        case UI_EV_KEY:
            if (key(&e))
                goto out;
            break;
        case UI_EV_ACTIVATE:
            marks_hide();
            if (e.widget == NEW_BUTTON)
                new_game();
            else if (e.widget == UNDO_BUTTON)
                take_back();
            else if (e.widget == DRAW_BUTTON)
                set_draw(!draw_three);
            marks_show();
            ui_focus(&ui, 0);
            break;
        case UI_EV_TICK:
            if (anim_on)
                anim_step();
            else if (game_timer_tick(&timer, e.a))
                draw_counters(2);
            break;
        }
    }
out:
    ui_close(&ui);
    return 0;
}
