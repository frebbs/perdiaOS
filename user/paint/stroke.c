/* user/paint/stroke.c: what the pointer and the keys do to the picture: strokes, tools, undo, zoom and scrolling.
 *
 * Job: turn a press, the moves and a release (of a mouse button, or of Space and Enter at the keyboard's pixel) into
 * one step of the undo log. The pencil and the eraser draw as the pointer moves (a line from its last pixel, so a
 * fast stroke has no gaps); the fill and the picker act at the press; a line, rectangle or ellipse is shown as a
 * thin accent outline over the picture while the button is down and is drawn into the picture at the release. The
 * outline is not in the picture, so taking it away is drawing the pixels under it again.
 */
#include "app.h"

static int anchor_x, anchor_y, cur_x, cur_y;    /* a shape's first corner and the pointer's pixel */
static int pv_on, pv_x0, pv_y0, pv_x1, pv_y1;   /* a shape's outline is shown; the pixels it covers */
static const unsigned char zooms[4] = { 1, 2, 4, 8 };

/* ---- Strokes ---- */

/* end_stroke: close the undo step; say what it was (-v). */
static void end_stroke(void)
{
    int n = cv_end();

    if (n < 0)
        say("too big to undo: history cleared");
    if (n) {
        modified = 1;
        if (verbose)
            printf("paint: %s %d pixels\n", tool_name[tool], n < 0 ? -1 : n);
    }
}

/* value_for: what the tool draws with BUTTON. */
static int value_for(int button)
{
    if (tool == T_ERASER)
        return cv_masked ? PAINT_CLEAR : bg;
    return button == UI_BUTTON_LEFT ? fg : bg;
}

/* stroke_reset: a different picture is shown: no stroke is under way and no outline is on the canvas. */
void stroke_reset(void)
{
    held = kb_held = pv_on = 0;
}

static void erase_preview(void)
{
    if (pv_on) {
        pv_on = 0;
        draw_pixels(pv_x0, pv_y0, pv_x1, pv_y1);
    }
}

/* draw_preview: the shape between the press and the pointer as a thin outline over the picture (not in it yet). */
static void draw_preview(void)
{
    int x0 = low(anchor_x, cur_x), y0 = low(anchor_y, cur_y), x1 = high(anchor_x, cur_x), y1 = high(anchor_y, cur_y);
    int sx0 = ox + (x0 - vx) * zoom, sy0 = oy + (y0 - vy) * zoom;
    int sx1 = ox + (x1 + 1 - vx) * zoom - 1, sy1 = oy + (y1 + 1 - vy) * zoom - 1, h = zoom / 2;

    erase_preview();
    pv_on = 1;
    pv_x0 = x0;
    pv_y0 = y0;
    pv_x1 = x1;
    pv_y1 = y1;
    gfx_clip(G, cax, cay, caw, cah);
    if (tool == T_LINE) {
        gfx_line(G, UI_ACCENT, ox + (anchor_x - vx) * zoom + h, oy + (anchor_y - vy) * zoom + h,
                 ox + (cur_x - vx) * zoom + h, oy + (cur_y - vy) * zoom + h);
    } else if (tool == T_RECT || tool == T_FRECT) {
        gfx_line(G, UI_ACCENT, sx0, sy0, sx1, sy0);
        gfx_line(G, UI_ACCENT, sx1, sy0, sx1, sy1);
        gfx_line(G, UI_ACCENT, sx1, sy1, sx0, sy1);
        gfx_line(G, UI_ACCENT, sx0, sy1, sx0, sy0);
    } else if ((sy1 - sy0) / 2 <= 255)
        gfx_ellipse(G, UI_ACCENT, (sx0 + sx1) / 2, (sy0 + sy1) / 2, (sx1 - sx0) / 2, (sy1 - sy0) / 2);
    gfx_clip(G, 0, 0, ui.win.w, ui.win.h);
}

static int is_shape(void)
{
    return tool == T_LINE || tool == T_RECT || tool == T_FRECT || tool == T_OVAL || tool == T_FOVAL;
}

void set_colour(int button, int value)
{
    if (button == UI_BUTTON_LEFT)
        fg = value;
    else
        bg = value;
    if (verbose)
        printf("paint: fg %d bg %d\n", fg, bg);
    if (drawn && mode == M_MAIN)
        draw_palette();
}

/* stroke_begin: a button of the pointer (or Space or Enter) went down on the picture pixel (PX, PY). */
void stroke_begin(int px, int py, int button)
{
    int v;

    if (tool == T_PICK) {
        v = cv_get(px, py);
        if (v != PAINT_CLEAR || cv_masked)
            set_colour(button, v);
        return;
    }
    held = button;
    cur_x = anchor_x = px;
    cur_y = anchor_y = py;
    v = value_for(button);
    if (tool == T_FILL) {
        cv_begin();
        if (cv_flood(px, py, v))
            say("fill left part of a tangled region");
        end_stroke();
        flush_dirty();
        held = 0;
    } else if (tool == T_PENCIL || tool == T_ERASER) {
        cv_begin();
        cv_put(px, py, v);
        flush_dirty();
    } else
        draw_preview();
}

void stroke_move(int px, int py)
{
    if (px == cur_x && py == cur_y)
        return;
    if (tool == T_PENCIL || tool == T_ERASER) {
        cv_line(cur_x, cur_y, px, py, value_for(held));
        cur_x = px;
        cur_y = py;
        flush_dirty();
    } else if (is_shape()) {
        cur_x = px;
        cur_y = py;
        draw_preview();
    }
}

/* stroke_end: the button came up: a pencil's step is complete; a shape is drawn into the picture now. */
void stroke_end(int cancel)
{
    int v = value_for(held);

    if (is_shape()) {
        erase_preview();
        if (!cancel) {
            cv_begin();
            if (tool == T_LINE)
                cv_line(anchor_x, anchor_y, cur_x, cur_y, v);
            else if (tool == T_RECT || tool == T_FRECT)
                cv_rect(anchor_x, anchor_y, cur_x, cur_y, v, tool == T_FRECT);
            else
                cv_ellipse(anchor_x, anchor_y, cur_x, cur_y, v, tool == T_FOVAL);
            end_stroke();
            flush_dirty();
        }
    } else
        end_stroke();
    held = kb_held = 0;
}

void set_tool(int t)
{
    int old = tool;

    if (held || t == tool)
        return;
    tool = t;
    if (verbose)
        printf("paint: tool %s\n", tool_name[tool]);
    if (drawn && mode == M_MAIN) {
        draw_tool(old);
        draw_tool(tool);
    }
    show_status();
}

void do_undo(void)
{
    int n;

    if (held)
        return;
    n = cv_undo();
    flush_dirty();
    if (verbose)
        printf("paint: undo %d pixels\n", n);
    if (n)
        modified = 1;
    else
        say("nothing to undo");
}

/* ---- Zoom and scrolling ---- */

void set_zoom(int z)
{
    int centre_x = vx + vw / 2, centre_y = vy + vh / 2;

    if (z < 1 || z > 8 || z == zoom || held)
        return;
    zoom = z;
    fit_view();
    vx = centre_x - vw / 2;
    vy = centre_y - vh / 2;
    draw_all_canvas();
    show_status();
}

void zoom_step(int d)
{
    int i;

    for (i = 0; i < 3 && zooms[i] != zoom; i++)
        ;
    set_zoom(zooms[high(0, low(3, i + d))]);
}

/* scroll_to: the view's first pixel (X, Y), kept in range; draws the canvas again when it moved. */
void scroll_to(int x, int y)
{
    int ovx = vx, ovy = vy;

    vx = x;
    vy = y;
    fit_view();
    if (vx != ovx || vy != ovy)
        draw_all_canvas();
}

