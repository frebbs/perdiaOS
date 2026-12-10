/* user/paint/view.c: Paint's view of the picture: where it is on the window, and everything the program draws.
 *
 * Job: the canvas (the picture's pixels at the zoom, its frame, the bars that show where the view is), the tool box,
 * the palette and the status line, and the state they share (app.h). Only what changed is drawn: cv_put (canvas.c)
 * marks the rectangle of pixels a stroke changed, and draw_pixels draws just those, a run of equal pixels at a time
 * (one fill for the run, as many rows high as the zoom). A transparent pixel is the line colour with a dark dot in
 * it (a chequer at zoom 1 and 2).
 */
#include "app.h"

ui_t ui;
char status[80];
const char *const tool_name[TOOLS] = { "pencil", "line", "erase", "rect", "rect+", "fill", "oval", "oval+", "pick" };

int mode = M_MAIN, drawn, verbose;
int zoom = 4, vx, vy, vw, vh, ox, oy;
int cax, cay, caw, cah;
int tool = T_PENCIL, fg = 15, bg = 0;
char name[PATH_LEN + 1];
int modified, warned;
char notice[48];
int hover_x = -1, hover_y;
int held, kb_held;
int cursor_x, cursor_y, cursor_on;
static int shown_zoom, shown_w, shown_h, shown_x, shown_y, shown_vx, shown_vy;      /* the last geometry told (-v) */

/* ---- The view ---- */

/* fit_view: the canvas's inside and how much of the picture it shows at this zoom, the picture centred when it is
 * smaller; vx, vy kept in range. Tells the geometry when it changed (-v: the tests read where the canvas is). */
void fit_view(void)
{
    cax = CANVAS->x + MARGIN;
    cay = CANVAS->y + MARGIN;
    caw = high(CANVAS->w - 2 * MARGIN, zoom);
    cah = high(CANVAS->h - 2 * MARGIN, zoom);
    vw = low(cv_w, caw / zoom);
    vh = low(cv_h, cah / zoom);
    vx = high(low(vx, cv_w - vw), 0);
    vy = high(low(vy, cv_h - vh), 0);
    ox = cax + (caw - vw * zoom) / 2;
    oy = cay + (cah - vh * zoom) / 2;
    if (verbose && (ui.win.w != shown_w || ui.win.h != shown_h || zoom != shown_zoom || ox != shown_x
                    || oy != shown_y
                    || vx != shown_vx || vy != shown_vy)) {
        shown_w = ui.win.w;
        shown_h = ui.win.h;
        shown_zoom = zoom;
        shown_x = ox;
        shown_y = oy;
        shown_vx = vx;
        shown_vy = vy;
        printf("paint: window %ux%u, picture %dx%d at %d,%d, zoom %d, view %dx%d at %d,%d, tools %d,%d, palette %d,%d\n",
               ui.win.w, ui.win.h, cv_w, cv_h, ox, oy, zoom, vw, vh, vx, vy, TOOLBOX->x, TOOLBOX->y, PALETTE->x, PALETTE->y);
    }
}

/* pixel_at: the picture pixel under the window point (X, Y), clamped into the picture; 1 when the point is over it. */
int pixel_at(int x, int y, int *px, int *py)
{
    int dx = x - ox, dy = y - oy, inside = dx >= 0 && dy >= 0 && dx < vw * zoom && dy < vh * zoom;

    *px = vx + (dx >= 0 ? dx / zoom : -((zoom - 1 - dx) / zoom));
    *py = vy + (dy >= 0 ? dy / zoom : -((zoom - 1 - dy) / zoom));
    *px = high(low(*px, cv_w - 1), 0);
    *py = high(low(*py, cv_h - 1), 0);
    return inside;
}

/* ---- Drawing ---- */

static void fill(int colour, int x, int y, int w, int h)
{
    if (w > 0 && h > 0)
        gfx_fill(G, (unsigned char)colour, x, y, w, h);
}

/* A value as a colour in the rectangle: a transparent one is the line colour with a dark dot. */
static void swatch(int value, int x, int y, int w, int h)
{
    if (value == PAINT_CLEAR) {
        fill(UI_LINE, x, y, w, h);
        fill(UI_BACK, x + w / 4, y + h / 4, w / 2, h / 2);
    } else
        fill(value, x, y, w, h);
}

/* draw_run: RUN pixels of one value from (X, Y) of the picture. */
static void draw_run(int x, int y, int run, int value)
{
    int sx = ox + (x - vx) * zoom, sy = oy + (y - vy) * zoom, k;

    if (value != PAINT_CLEAR) {
        fill(value, sx, sy, run * zoom, zoom);
        return;
    }
    fill(UI_LINE, sx, sy, run * zoom, zoom);
    for (k = 0; k < run; k++)
        if (zoom >= 4)
            fill(UI_BACK, sx + k * zoom + zoom / 4, sy + zoom / 4, zoom / 2, zoom / 2);
        else if ((x + k + y) & 1)
            fill(UI_BACK, sx + k * zoom, sy, zoom, zoom);
}

/* The keyboard's pixel: a ring in the accent (a pixel of it at zoom 1). */
static void draw_cursor(void)
{
    int sx = ox + (cursor_x - vx) * zoom, sy = oy + (cursor_y - vy) * zoom;

    if (zoom == 1) {
        fill(UI_ACCENT, sx, sy, 1, 1);
        return;
    }
    fill(UI_ACCENT, sx, sy, zoom, 1);
    fill(UI_ACCENT, sx, sy + zoom - 1, zoom, 1);
    fill(UI_ACCENT, sx, sy, 1, zoom);
    fill(UI_ACCENT, sx + zoom - 1, sy, 1, zoom);
}

/* draw_pixels: the picture pixels X0..X1 by Y0..Y1 that the view shows, row by row in runs of one value. */
void draw_pixels(int x0, int y0, int x1, int y1)
{
    int x, y, run, value;

    if (!drawn || mode != M_MAIN)
        return;
    x0 = high(x0, vx);
    y0 = high(y0, vy);
    x1 = low(x1, vx + vw - 1);
    y1 = low(y1, vy + vh - 1);
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x += run) {
            value = cv_get(x, y);
            for (run = 1; x + run <= x1 && cv_get(x + run, y) == value; run++)
                ;
            draw_run(x, y, run, value);
        }
    if (cursor_on && cursor_x >= x0 && cursor_x <= x1 && cursor_y >= y0 && cursor_y <= y1)
        draw_cursor();
}

/* The picture's frame and the bars that show where the view is (when the picture is larger than the view). */
static void draw_frame(void)
{
    int w = vw * zoom, h = vh * zoom, bx = CANVAS->x + CANVAS->w - 3, by = CANVAS->y + CANVAS->h - 3;

    fill(UI_LINE, ox - 1, oy - 1, w + 2, 1);
    fill(UI_LINE, ox - 1, oy + h, w + 2, 1);
    fill(UI_LINE, ox - 1, oy, 1, h);
    fill(UI_LINE, ox + w, oy, 1, h);
    if (cv_w > vw) {
        fill(UI_LINE, cax, by, caw, 2);
        fill(UI_ACCENT, cax + (int)((long)vx * caw / cv_w), by, high(2, (int)((long)vw * caw / cv_w)), 2);
    } else
        fill(UI_BACK, cax, by, caw, 2);
    if (cv_h > vh) {
        fill(UI_LINE, bx, cay, 2, cah);
        fill(UI_ACCENT, bx, cay + (int)((long)vy * cah / cv_h), 2, high(2, (int)((long)vh * cah / cv_h)));
    } else
        fill(UI_BACK, bx, cay, 2, cah);
}

/* draw_canvas: the part (X, Y, W, H) of the window that the canvas shows: its frame and the pixels in it. CLEAR:
 * the canvas is not empty (the view changed). */
void draw_canvas(int x, int y, int w, int h, int clear)
{
    int x0, y0;

    if (!drawn || mode != M_MAIN)
        return;
    fit_view();
    if (clear)
        fill(UI_BACK, CANVAS->x, CANVAS->y, CANVAS->w, CANVAS->h);
    else if (x >= CANVAS->x + CANVAS->w || y >= CANVAS->y + CANVAS->h || x + w <= CANVAS->x || y + h <= CANVAS->y)
        return;
    draw_frame();
    x0 = vx + (high(x, ox) - ox) / zoom;
    y0 = vy + (high(y, oy) - oy) / zoom;
    if (x + w > ox && y + h > oy)
        draw_pixels(x0, y0, vx + (x + w - 1 - ox) / zoom, vy + (y + h - 1 - oy) / zoom);
}

void draw_all_canvas(void)
{
    draw_canvas(0, 0, ui.win.w, ui.win.h, 1);
}

/* One tool's tile in the tool box: a frame, and a symbol drawn from rectangles, lines and ellipses; the chosen
 * tool's tile is the accent with the symbol dark. */
void draw_tool(int i)
{
    int x = TOOLBOX->x + i % 3 * TILE, y = TOOLBOX->y + i / 3 * TILE, back = i == tool ? UI_ACCENT : UI_BACK;
    int c = i == tool ? UI_BACK : UI_BRIGHT, gx = x + 4, gy = y + 4;

    if (x + TILE > TOOLBOX->x + TOOLBOX->w || y + TILE > TOOLBOX->y + TOOLBOX->h)
        return;
    fill(UI_LINE, x + 1, y + 1, TILE - 2, TILE - 2);
    fill(back, x + 2, y + 2, TILE - 4, TILE - 4);
    switch (i) {
    case T_PENCIL:
        gfx_line(G, c, gx + 4, gy + 11, gx + 12, gy + 3);
        gfx_line(G, c, gx + 5, gy + 11, gx + 12, gy + 4);
        fill(c, gx + 2, gy + 11, 3, 3);
        break;
    case T_LINE:
        gfx_line(G, c, gx + 2, gy + 13, gx + 13, gy + 2);
        fill(c, gx + 1, gy + 12, 3, 3);
        fill(c, gx + 12, gy + 1, 3, 3);
        break;
    case T_ERASER:
        fill(c, gx + 1, gy + 4, 14, 9);
        fill(back, gx + 2, gy + 5, 12, 3);
        break;
    case T_RECT:
        fill(c, gx + 1, gy + 3, 14, 10);
        fill(back, gx + 2, gy + 4, 12, 8);
        break;
    case T_FRECT:
        fill(c, gx + 1, gy + 3, 14, 10);
        break;
    case T_FILL:
        fill(c, gx + 2, gy + 7, 9, 7);
        gfx_line(G, c, gx + 4, gy + 6, gx + 8, gy + 1);
        fill(c, gx + 12, gy + 9, 2, 5);
        break;
    case T_OVAL:
        gfx_ellipse(G, c, gx + 8, gy + 8, 7, 5);
        break;
    case T_FOVAL:
        gfx_fill_ellipse(G, c, gx + 8, gy + 8, 7, 5);
        break;
    case T_PICK:
        gfx_line(G, c, gx + 2, gy + 13, gx + 9, gy + 6);
        gfx_line(G, c, gx + 3, gy + 13, gx + 10, gy + 6);
        gfx_fill_ellipse(G, c, gx + 11, gy + 4, 3, 3);
        break;
    }
}

void draw_toolbox(void)
{
    int i;

    for (i = 0; i < TOOLS; i++)
        draw_tool(i);
}

/* The palette's geometry: the colours in two rows of COLS from PX, each swatch SIZE pixels (the picture's
 * transparent "colour" the last, when it has a mask). */
static int palette_cols(void)
{
    return ((cv_masked ? 17 : 16) + 1) / 2;
}

static int palette_size(void)
{
    return high(low(16, (PALETTE->w - 40) / palette_cols()), 4);
}

/* palette_at: the colour under the window point, or -1. */
int palette_at(int x, int y)
{
    int s = palette_size(), col = (x - PALETTE->x - 40) / s, row = (y - PALETTE->y - (PALETTE->h - 2 * s) / 2) / s;
    int n = col + row * palette_cols();

    if (x < PALETTE->x + 40 || y < PALETTE->y || col >= palette_cols() || row < 0 || row > 1)
        return -1;
    return n < (cv_masked ? 17 : 16) ? n : -1;
}

void draw_palette(void)
{
    int s = palette_size(), cols = palette_cols(), n = cv_masked ? 17 : 16, i, x, y, mark;

    fill(UI_BACK, PALETTE->x, PALETTE->y, PALETTE->w, PALETTE->h);
    fill(UI_LINE, PALETTE->x + 10, PALETTE->y + 9, 22, 22);       /* the background's square, behind */
    swatch(bg, PALETTE->x + 11, PALETTE->y + 10, 20, 20);
    fill(UI_LINE, PALETTE->x + 1, PALETTE->y + 1, 22, 22);         /* the foreground's, in front */
    swatch(fg, PALETTE->x + 2, PALETTE->y + 2, 20, 20);
    for (i = 0; i < n; i++) {
        x = PALETTE->x + 40 + i % cols * s;
        y = PALETTE->y + (PALETTE->h - 2 * s) / 2 + i / cols * s;
        fill(UI_LINE, x, y, s - 1, s - 1);       /* a frame, so that colour 0 can be seen on the window's */
        swatch(i == 16 ? PAINT_CLEAR : i, x + 1, y + 1, s - 3, s - 3);
        mark = i == 16 || i >= 9 || i == 7 ? UI_BACK : UI_BRIGHT;
        if (i == fg)
            fill(mark, x + 2, y + 2, 3, 3);
        if (i == bg)
            fill(mark, x + s - 6, y + s - 6, 3, 3);
    }
}

/* ---- The status line ---- */

void show_status(void)
{
    char text[sizeof status];
    int n;

    if (notice[0])
        strcpy(text, notice);
    else {
        n = snprintf(text, sizeof text, "%s ", tool_name[tool]);
        if (hover_x >= 0)
            n += snprintf(text + n, sizeof text - n, "%d,%d ", hover_x, hover_y);
        snprintf(text + n, sizeof text - n, "%dx%d x%d%s %s", cv_w, cv_h, zoom, modified ? " *" : "",
                 name[0] ? name : "(no name)");
    }
    if (strcmp(text, status)) {
        strcpy(status, text);
        if (mode == M_MAIN && drawn)
            ui_redraw(&ui, STATUS);
    }
}

void say(const char *text)
{
    int i;

    for (i = 0; i < (int)sizeof notice - 1 && text[i]; i++)
        notice[i] = text[i];
    notice[i] = 0;
    show_status();
}

void flush_dirty(void)
{
    int x0, y0, x1, y1;

    if (cv_dirty(&x0, &y0, &x1, &y1))
        draw_pixels(x0, y0, x1, y1);
}

