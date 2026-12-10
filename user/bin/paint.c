/* user/bin/paint.c: /bin/paint (on the applications disk: /apps/bin/paint), a painting program for 16-colour pictures.
 *
 * Job: draw, open and save pictures of the icons' format, PIC1 (docs/ICONS.md), so that it edits the system's icons
 * as well as new pictures (PLAN.md, "the applications after the desktop session": a window program, in both
 * sessions). The picture, its undo log, the tools and the file are user/paint/ (paint.h); this file is the window.
 *
 * The window (libui, ui.h): a row of buttons (New, Open, Save, Undo, the zoom's - and +), the tool box and the
 * canvas side by side, the palette, and a status line. The tool box, the canvas and the palette are spaces of the
 * widget table (UI_KIND_SPACE) that this program draws itself, as Mines does (user/bin/mines.c), at every
 * UI_EV_PAINT for the window's size, so it works in a tile of any size and in a window resized by hand: the canvas
 * shows as much of the picture as fits at the zoom (1, 2, 4 or 8 screen pixels to a picture pixel), and the view
 * scrolls (the arrow keys; the middle button drags the picture; thin bars at the canvas's right and lower edges show
 * where the view is). Open and Save ask for a file name, and New for the size, in tables of their own (ui_set).
 *
 * The tools, nine: the PENCIL (a line through the pointer's places, so a fast stroke has no gaps), the LINE, the
 * RECTANGLE and the FILLED RECTANGLE, the ELLIPSE and the FILLED ELLIPSE (inscribed in the rectangle between the
 * press and the release), the FILL (paints the pixels joined to the one pressed with the same value), the PICKER
 * (takes the colour pressed) and the ERASER (a transparent pixel, when the picture has a mask; else the background
 * colour). The left button draws in the FOREGROUND colour and the right button in the BACKGROUND colour; in the
 * palette they choose these two. A line, rectangle or ellipse is shown as a thin accent outline while the button is
 * down and is drawn into the picture at the release. Every stroke is one step of the undo log (paint.h).
 *
 * Only what changed is drawn: cv_put marks the rectangle of pixels a stroke changed and the program draws just
 * that, a run of equal pixels at a time (one fill for the run, as many rows high as the zoom). A transparent pixel
 * is the line colour with a dark dot in it (a chequer at zoom 1 and 2).
 *
 * The keys, with no widget focused (Tab reaches the buttons): arrows move a pixel cursor (Shift: 8 pixels) that the
 * view follows; Space and Enter press and release the left and right buttons at the cursor (the first starts a
 * stroke, the moves of the cursor draw it, the second ends it; Esc takes a shape back); p pencil, l line, r and R
 * rectangle and filled, e and E ellipse and filled, f fill, k picker, d eraser; [ and ] the previous and next
 * foreground colour, { and } the background's; x swaps them; + and - zoom; u or Ctrl+Z undo; n new, o open, s
 * save, S save as; q or Esc leave (twice when the picture has unsaved changes, so do New and Open).
 *
 * Options: -n WxH the size of a new picture (default 64x64), -t it is transparent (masked), -z N the zoom (1, 2, 4
 * or 8; default 4), -v tells what happens on standard output ("paint: pencil 5 pixels"; the tests read it on the
 * serial line). FILE is opened; when there is no such file it names the new picture.
 */
#include "../paint/app.h"

ui_widget_t widgets[] = {
    UI_VBOX(8, 4, 0, 0),
        UI_HBOX(0, 8, 0, 3),
            UI_BUTTON("New", 0, 0, 0),
            UI_BUTTON("Open", 0, 0, 0),
            UI_BUTTON("Save", 0, 0, 0),
            UI_BUTTON("Undo", 0, 0, 0),
            UI_BUTTON("-", 3, 0, 0),    /* 24 pixels: a caption of one character */
            UI_BUTTON("+", 3, 0, 0),
        UI_END,
        UI_HBOX(0, 8, 0, 0),
            UI_SPACE(9, 0),             /* the tool box: 3 x 3 tiles of 24 pixels */
            UI_SPACE(0, 0),             /* the canvas: what is left */
        UI_END,
        UI_SPACE(0, 4),                 /* the palette: 32 pixels */
        UI_LABEL(status, UI_TEXT, 0, 0),
    UI_END
};
#define TOP_BUTTON (&widgets[2])            /* the first of the six */

static char file_prompt[24], path[PATH_LEN + 1];
static ui_widget_t file_table[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_LABEL(file_prompt, UI_BRIGHT, 0, 0),
        UI_FIELD(path, PATH_LEN, 0),
        UI_HBOX(0, 8, 0, 3),
            UI_BUTTON("OK", 0, 0, 0),
            UI_BUTTON("Cancel", 0, 0, 0),
        UI_END,
    UI_END
};
#define FILE_FIELD (&file_table[2])
#define FILE_OK (&file_table[4])
#define FILE_CANCEL (&file_table[5])

static char width_text[4], height_text[4];
static ui_widget_t new_table[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_LABEL("New picture", UI_BRIGHT, 0, 0),
        UI_HBOX(0, 8, 0, 3),
            UI_LABEL("Width", UI_TEXT, 0, 8),
            UI_FIELD(width_text, 3, 8),
        UI_END,
        UI_HBOX(0, 8, 0, 3),
            UI_LABEL("Height", UI_TEXT, 0, 8),
            UI_FIELD(height_text, 3, 8),
        UI_END,
        UI_TOGGLE("Transparent", 0, 0),
        UI_HBOX(0, 8, 0, 3),
            UI_BUTTON("OK", 0, 0, 0),
            UI_BUTTON("Cancel", 0, 0, 0),
        UI_END,
    UI_END
};
#define NEW_WIDTH (&new_table[4])
#define NEW_HEIGHT (&new_table[8])
#define NEW_TOGGLE (&new_table[10])
#define NEW_OK (&new_table[12])
#define NEW_CANCEL (&new_table[13])

static int quit;
static int pan_on, pan_x, pan_y, pan_vx, pan_vy;        /* the middle button drags the picture */

/* ---- Files and dialogs ---- */

/* discard_ok: may the picture be thrown away? When it has unsaved changes the first ask only warns. */
static int discard_ok(void)
{
    if (!modified || warned)
        return 1;
    warned = 1;
    say("unsaved changes: again to discard them");
    return 0;
}

static void ask_close(int r)
{
    if (r < 0)
        quit = 1;
}

static void error_box(const char *text)
{
    if (verbose)
        printf("paint: %s\n", text);
    ask_close(ui_message(&ui, text, UI_ERROR));
}

/* new_view: a different picture is there: the view from its top left; everything drawn again. */
static void new_view(void)
{
    if (fg == PAINT_CLEAR && !cv_masked)
        fg = 15;
    if (bg == PAINT_CLEAR && !cv_masked)
        bg = 0;
    vx = vy = 0;
    cursor_x = cursor_y = cursor_on = 0;
    hover_x = -1;
    modified = warned = 0;
    notice[0] = 0;
    stroke_reset();
    if (drawn && mode == M_MAIN) {
        draw_all_canvas();
        draw_palette();
    }
    show_status();
}

static void leave_dialog(void)
{
    mode = M_MAIN;
    ui_set(&ui, widgets);
    ui_focus(&ui, 0);
}

static void open_dialog(int m)
{
    mode = m;
    if (m == M_NEW) {
        strcpy(width_text, "64");
        strcpy(height_text, "64");
        NEW_TOGGLE->value = 0;
        NEW_WIDTH->value = 2;
        NEW_HEIGHT->value = 2;
        NEW_WIDTH->top = NEW_HEIGHT->top = 0;
        ui_set(&ui, new_table);
        ui_focus(&ui, NEW_WIDTH);
        return;
    }
    strcpy(file_prompt, m == M_OPEN ? "Open picture:" : "Save picture as:");
    strcpy(path, name[0] ? name : "picture.icn");
    FILE_FIELD->value = (unsigned short)strlen(path);
    FILE_FIELD->top = 0;
    ui_set(&ui, file_table);
    ui_focus(&ui, FILE_FIELD);
}

static void do_new(void)
{
    if (discard_ok())
        open_dialog(M_NEW);
}

static void do_open(void)
{
    if (discard_ok())
        open_dialog(M_OPEN);
}

/* save_as: write the picture to PATH. */
static void save_to(const char *file)
{
    unsigned bytes = 0;
    char text[PATH_LEN + 48];
    int r = cv_save(file, &bytes);

    if (r) {
        snprintf(text, sizeof text, "cannot save %s: %s", file, strerror(r));
        error_box(text);
        return;
    }
    strcpy(name, file);
    modified = warned = 0;
    snprintf(text, sizeof text, "saved %u bytes", bytes);
    say(text);
    if (verbose)
        printf("paint: saved %s %u bytes\n", name, bytes);
}

static void do_save(int ask)
{
    if (ask || !name[0])
        open_dialog(M_SAVE);
    else
        save_to(name);
}

/* load_from: open the picture in FILE; an error is said and the picture left as it was. */
static int load_from(const char *file)
{
    char text[PATH_LEN + 48];
    int r = cv_load(file);

    if (r) {
        snprintf(text, sizeof text, "cannot open %s: %s", file, r == EINVAL ? "not a PIC1 picture we can hold" : strerror(r));
        error_box(text);
        return r;
    }
    strcpy(name, file);
    if (verbose)
        printf("paint: opened %s %dx%d%s\n", name, cv_w, cv_h, cv_masked ? " masked" : "");
    new_view();
    return 0;
}

/* number: the decimal number in S, or -1. */
static int number(const char *s)
{
    int n = 0;

    if (!*s)
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > 999)
            return -1;
        n = n * 10 + *s - '0';
    }
    return n;
}

static void make_new(int w, int h, int masked)
{
    cv_new(w, h, masked);
    name[0] = 0;
    if (verbose)
        printf("paint: new %dx%d%s\n", w, h, masked ? " masked" : "");
    new_view();
}

/* dialog: an event while a dialog is shown; OK or Enter does what it asked, Cancel or Esc goes back. */
static void dialog(ui_event_t *e)
{
    int w, h, masked, m = mode;

    if (e->type == UI_EV_KEY && UI_EVENT_CHAR(e) == UI_KEY_ESC) {
        leave_dialog();
        return;
    }
    if (e->type != UI_EV_ACTIVATE)
        return;
    if (e->widget == FILE_CANCEL || e->widget == NEW_CANCEL) {
        leave_dialog();
        return;
    }
    if (m == M_NEW && (e->widget == NEW_OK || e->widget == NEW_WIDTH || e->widget == NEW_HEIGHT)) {
        w = number(width_text);
        h = number(height_text);
        w = (w + 7) & ~7;               /* PIC1's sides are multiples of 8 */
        h = (h + 7) & ~7;
        if (!cv_fits(w, h)) {
            error_box("A side is 8 to 248 pixels, and at most 40000 pixels in all (200 x 200).");
            return;
        }
        masked = NEW_TOGGLE->value;
        leave_dialog();
        make_new(w, h, masked);
        return;
    }
    if (m != M_NEW && (e->widget == FILE_OK || e->widget == FILE_FIELD) && path[0]) {
        leave_dialog();
        if (m == M_OPEN)
            load_from(path);
        else
            save_to(path);
    }
}

/* ---- The keyboard's pixel ---- */

static void move_cursor(int dx, int dy)
{
    int nx, ny, old_x = cursor_x, old_y = cursor_y;

    if (!cursor_on) {                   /* the first arrow shows the cursor, where the view starts */
        cursor_on = 1;
        cursor_x = vx;
        cursor_y = vy;
        draw_pixels(cursor_x, cursor_y, cursor_x, cursor_y);
        return;
    }
    nx = high(low(cursor_x + dx, cv_w - 1), 0);
    ny = high(low(cursor_y + dy, cv_h - 1), 0);
    if (nx == cursor_x && ny == cursor_y)
        return;
    cursor_x = nx;
    cursor_y = ny;
    if (nx < vx || nx >= vx + vw || ny < vy || ny >= vy + vh)
        scroll_to(nx < vx ? nx : nx >= vx + vw ? nx - vw + 1 : vx, ny < vy ? ny : ny >= vy + vh ? ny - vh + 1 : vy);
    else {
        draw_pixels(old_x, old_y, old_x, old_y);
        draw_pixels(nx, ny, nx, ny);
    }
    if (held)
        stroke_move(nx, ny);
    hover_x = nx;
    hover_y = ny;
    show_status();
}

/* kb_button: Space (the left button) or Enter (the right): the first presses at the cursor, the second releases. */
static void kb_button(int button)
{
    if (held) {
        if (kb_held)
            stroke_end(0);
        return;
    }
    if (!cursor_on)
        move_cursor(0, 0);
    kb_held = 1;
    stroke_begin(cursor_x, cursor_y, button);
    if (!held)
        kb_held = 0;
}

/* cycle: the foreground (or background) colour D along in the palette. */
static void cycle(int button, int d)
{
    int n = cv_masked ? 17 : 16, v = button == UI_BUTTON_LEFT ? fg : bg;

    set_colour(button, (v + d + n) % n);
}

/* swap_colours: the foreground and the background trade places. */
static void swap_colours(void)
{
    int was = fg;

    set_colour(UI_BUTTON_LEFT, bg);
    set_colour(UI_BUTTON_RIGHT, was);
}

/* ---- Events ---- */

static int hits(const ui_widget_t *w, int x, int y, int cw, int ch)
{
    return x < w->x + w->w && y < w->y + w->h && x + cw > w->x && y + ch > w->y;
}

static int over(const ui_widget_t *w, int x, int y)
{
    return x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h;
}

static void pointer(int x, int y, unsigned char now)
{
    static unsigned char before;
    unsigned char pressed = now & ~before, released = before & ~now;
    int px, py, inside = pixel_at(x, y, &px, &py), tile, button, c;

    before = now;
    if (pressed) {
        notice[0] = 0;
        warned = 0;
    }
    if (inside != (hover_x >= 0) || (inside && (px != hover_x || py != hover_y))) {
        hover_x = inside ? px : -1;
        hover_y = py;
        show_status();
    }
    if (pan_on) {
        if (now & UI_BUTTON_MIDDLE)
            scroll_to(pan_vx - (x - pan_x) / zoom, pan_vy - (y - pan_y) / zoom);
        else
            pan_on = 0;
    } else if ((pressed & UI_BUTTON_MIDDLE) && over(CANVAS, x, y)) {
        pan_on = 1;
        pan_x = x;
        pan_y = y;
        pan_vx = vx;
        pan_vy = vy;
    }
    if (held) {
        if (kb_held)
            return;
        stroke_move(px, py);
        if (released & held)
            stroke_end(0);
        return;
    }
    if (!(pressed & (UI_BUTTON_LEFT | UI_BUTTON_RIGHT)))
        return;
    button = pressed & UI_BUTTON_LEFT ? UI_BUTTON_LEFT : UI_BUTTON_RIGHT;
    if (over(TOOLBOX, x, y)) {
        tile = (x - TOOLBOX->x) / TILE;
        tile += (y - TOOLBOX->y) / TILE * 3;
        if (button == UI_BUTTON_LEFT && tile < TOOLS && (x - TOOLBOX->x) / TILE < 3)
            set_tool(tile);
    } else if (over(PALETTE, x, y)) {
        c = palette_at(x, y);
        if (c >= 0)
            set_colour(button, c);
    } else if (inside)
        stroke_begin(px, py, button);
}

/* key: a key no widget took; 0 to go on, 1 to leave. */
static int key(ui_event_t *e)
{
    unsigned char c = UI_EVENT_CHAR(e), code = UI_EVENT_CODE(e);
    int step = e->mods & UI_MOD_SHIFT ? 8 : 1;

    notice[0] = 0;
    if (ui.focus) {                     /* Tab had put the focus on a button: the picture's keys take it back */
        ui_focus(&ui, 0);
        if (c == UI_KEY_ESC)
            return 0;
    }
    if (c == UI_KEY_ESC && held) {      /* Esc takes back what is being drawn (a shape; a pencil stroke stays) */
        stroke_end(1);
        show_status();
        return 0;
    }
    if (c != 'q' && c != UI_KEY_ESC)
        warned = 0;
    if (c == 'q' || c == UI_KEY_ESC)
        return discard_ok();
    if (!c && code == UI_CODE_UP)
        move_cursor(0, -step);
    else if (!c && code == UI_CODE_DOWN)
        move_cursor(0, step);
    else if (!c && code == UI_CODE_LEFT)
        move_cursor(-step, 0);
    else if (!c && code == UI_CODE_RIGHT)
        move_cursor(step, 0);
    else if (c == ' ')
        kb_button(UI_BUTTON_LEFT);
    else if (c == UI_KEY_ENTER)
        kb_button(UI_BUTTON_RIGHT);
    else if (c == 'p')
        set_tool(T_PENCIL);
    else if (c == 'l')
        set_tool(T_LINE);
    else if (c == 'r')
        set_tool(T_RECT);
    else if (c == 'R')
        set_tool(T_FRECT);
    else if (c == 'e')
        set_tool(T_OVAL);
    else if (c == 'E')
        set_tool(T_FOVAL);
    else if (c == 'f')
        set_tool(T_FILL);
    else if (c == 'k')
        set_tool(T_PICK);
    else if (c == 'd')
        set_tool(T_ERASER);
    else if (c == 'x')
        swap_colours();
    else if (c == '[')
        cycle(UI_BUTTON_LEFT, -1);
    else if (c == ']')
        cycle(UI_BUTTON_LEFT, 1);
    else if (c == '{')
        cycle(UI_BUTTON_RIGHT, -1);
    else if (c == '}')
        cycle(UI_BUTTON_RIGHT, 1);
    else if (c == '+' || c == '=')
        zoom_step(1);
    else if (c == '-')
        zoom_step(-1);
    else if (c == 'u' || c == 26)
        do_undo();
    else if (c == 'n')
        do_new();
    else if (c == 'o')
        do_open();
    else if (c == 's')
        do_save(0);
    else if (c == 'S')
        do_save(1);
    return 0;
}

/* size_argument: "WxH" into *W and *H; 0, or -1 when it is not one. */
static int size_argument(const char *s, int *w, int *h)
{
    char left[8];
    int n = 0;

    while (s[n] && s[n] != 'x' && n < 7) {
        left[n] = s[n];
        n++;
    }
    left[n] = 0;
    if (s[n] != 'x')
        return -1;
    *w = number(left);
    *h = number(s + n + 1);
    return *w < 0 || *h < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    ui_event_t e;
    const char *file = 0, *arg;
    int i, r, w = 64, h = 64, masked = 0, z, bad;

    for (i = 1; i < argc; i++) {
        arg = argv[i];
        bad = 0;
        if (!strcmp(arg, "-v"))
            verbose = 1;
        else if (!strcmp(arg, "-t"))
            masked = 1;
        else if (!strcmp(arg, "-n") || !strcmp(arg, "-z")) {
            if (i + 1 >= argc)
                bad = 1;
            else if (arg[1] == 'n')
                bad = size_argument(argv[++i], &w, &h) || !cv_fits(w, h);
            else {
                z = number(argv[++i]);
                bad = z < 1 || z > 8 || (z & (z - 1));         /* 1, 2, 4 or 8 */
                zoom = bad ? zoom : z;
            }
        } else if (!file && arg[0] != '-')
            file = arg;
        else
            bad = 1;
        if (bad) {
            fputs("usage: paint [-v] [-t] [-n WxH] [-z 1|2|4|8] [FILE]\n", stderr);
            return 2;
        }
    }
    r = file ? cv_load(file) : ENOENT;
    if (r && r != ENOENT) {
        fprintf(stderr, "paint: %s: %s\n", file, r == EINVAL ? "not a PIC1 picture of a size paint can hold" : strerror(r));
        return 1;
    }
    if (r)
        cv_new(w, h, masked);
    if (file)
        strcpy(name, file);
    if (verbose)
        printf("paint: %s %dx%d%s\n", r ? "new" : "opened", cv_w, cv_h, cv_masked ? " masked" : "");
    show_status();
    r = ui_open(&ui, "Paint", "paint", widgets);
    if (r) {
        fprintf(stderr, "paint: /dev/win: %s\n", strerror(r));
        return 1;
    }
    ui_focus(&ui, 0);
    for (;;) {
        r = ui_next_event(&ui, &e);
        if (r == EINTR)
            continue;
        if (r || e.type == UI_EV_CLOSE || quit)
            break;
        if (e.type == UI_EV_PAINT) {
            drawn = 1;
            if (mode == M_MAIN) {
                draw_canvas(ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh, 0);
                if (hits(TOOLBOX, ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh))
                    draw_toolbox();
                if (hits(PALETTE, ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh))
                    draw_palette();
            }
            continue;
        }
        if (mode != M_MAIN) {
            dialog(&e);
            continue;
        }
        switch (e.type) {
        case UI_EV_POINTER:
            pointer((short)e.a, (short)e.b, e.mods);
            break;
        case UI_EV_KEY:
            if (key(&e))
                goto out;
            break;
        case UI_EV_ACTIVATE:
            notice[0] = 0;
            i = (int)(e.widget - TOP_BUTTON);
            if (i == 0)
                do_new();
            else if (i == 1)
                do_open();
            else if (i == 2)
                do_save(0);
            else if (i == 3)
                do_undo();
            else if (i == 4)
                zoom_step(-1);
            else if (i == 5)
                zoom_step(1);
            if (mode == M_MAIN)
                ui_focus(&ui, 0);
            break;
        }
    }
out:
    ui_close(&ui);
    return 0;
}
