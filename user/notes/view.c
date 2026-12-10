/* user/notes/view.c: /apps/bin/notes' text area: the lines drawn, only those that changed, and the pointer in them.
 *
 * Job: the text area is a UI_KIND_SPACE of the widget table (W_AREA), whose rectangle libui gives at each layout; this
 * file draws in it through the ui_t's batch (libgfx). From the left: the line numbers (the GUTTER, as many digits as
 * the last line's number, at least three, and a space; Ctrl+L shows or hides it), the text from line TOP and column
 * LEFT (a long line scrolls sideways with the caret), and at the right edge a scroll bar of one cell (a thumb in the
 * line colour on the background, as libui's lists have). Text is in the 8 x 16 font, coloured by syntax.h's classes
 * in the same palette indices /bin/edit uses, the selection in the accent with text 0 on it, a control byte as "?" in
 * the error's colour, the caret a bar of two pixels in the accent (in the line colour while the bar below has the
 * keys).
 *
 * ONLY WHAT CHANGED IS DRAWN (the PS/2 is a 16 MHz 286, and every request is copied twice: into the window server,
 * then onto the screen). Each row of the area has a bit in DIRTY. After every event view_update compares the state
 * with what was drawn (SEEN): when TOP, LEFT or the gutter's width changed, every row is drawn; else the rows of the
 * caret's old and new line, and those whose selection changed (only the ends that moved); the edits mark their own
 * line, or every line from it when lines came or went (view_mark_lines). A row is drawn as runs of cells of one
 * colour, each one text request (its cells' background with it, so nothing is cleared first). The C comment's state
 * at each row's start is kept (ROW_STATE): a row drawn again whose end state differs marks the next row too, so
 * opening a comment recolours the lines below it, and nothing else does.
 *
 * THE POINTER: a press of the left button in the text puts the caret there, and moving with the button held
 * selects (above or below the area, the text scrolls a line each move). On the scroll bar, a press on the thumb
 * drags it, above or below it pages. The wheel reaches the program as the keys Up and Down (the window server's way,
 * user/wm/pointer.inc), which move the caret.
 */
#include <stdio.h>
#include <string.h>
#include "notes.h"

#define G (&ui.gfx)
#define ROW_H GFX_TEXT_HEIGHT           /* a row of text: 16 pixels */
#define CELL GFX_CHAR_WIDTH             /* a column: 8 pixels */
#define ROWS_MOST 32                    /* rows of the area at most: DIRTY's bits (a 480-pixel screen has 30) */
#define COLS_MOST 80                    /* columns at most (640 pixels) */
#define BAR_W CELL                      /* the scroll bar's column */
#define THUMB_W 4
#define THUMB_MIN 8
#define DRAG_TEXT 1                     /* the pointer selects text */
#define DRAG_THUMB 2                    /* the pointer holds the scroll bar's thumb */

/* The colour of each of syntax.h's classes: /bin/edit's (user/edit/edit.h), as palette indices. */
static const unsigned char class_colours[SYN_CLASSES] = {
    UI_TEXT,                            /* text */
    UI_ACCENT,                          /* keywords, instructions */
    UI_ACCENT2,                         /* types, registers */
    UI_ACCENT3,                         /* preprocessor, directives */
    3,                                  /* strings: amber */
    UI_WARN,                            /* numbers: yellow */
    2,                                  /* comments: green */
    UI_BRIGHT                           /* labels */
};

static int laid;                        /* the area's rectangle is known (after the first whole paint) */
static int ax, ay, aw, ah;              /* the area */
static int gutter;                      /* the line numbers' cells, the space after them included; 0: none */
static int tx;                          /* where the text's first column is drawn */
static int cols, rows;                  /* the columns and rows of text shown */
static int bx;                          /* the scroll bar's column */
static unsigned long dirty;             /* the rows to draw again, a bit each */
static int bar_dirty;                   /* the scroll bar too */
static int restate;                     /* ROW_STATE[0] is to be found again (the top line moved, or the text did) */
static int follow;                      /* keep the caret in sight at the next update (the area changed size) */
static unsigned char row_state[ROWS_MOST + 1];  /* the C comment's state at each row's start */
static unsigned cur_line;               /* the caret's line, while the rows are drawn */
static struct {
    unsigned top, left, cur, anchor, length, lines, line, start_line, end_line;
    int gutter;
} seen;                                 /* what was drawn: the state at the last view_update */
static unsigned char held;              /* the pointer's buttons at its last event */
static int dragging;                    /* DRAG_TEXT, DRAG_THUMB, or 0 */
static int grab;                        /* where the thumb was taken, from its top */

/* the cells of a row being drawn */
static char bytes[NOTES_LINE_MAX];
static unsigned char classes[NOTES_LINE_MAX];
static char cell_char[COLS_MOST + 1];
static unsigned cell_colours[COLS_MOST];

/* ---- Geometry ---- */

/* fit: the gutter, the columns and rows for the area's size and the text's lines. */
static void fit(void)
{
    unsigned lines = text_lines(&text);
    int digits = 1;

    while (lines >= 10) {
        lines /= 10;
        digits++;
    }
    gutter = numbers ? (digits < 3 ? 3 : digits) + 1 : 0;
    bx = ax + aw - BAR_W;
    if (bx - ax < (gutter + 4) * CELL)
        gutter = 0;                     /* too narrow for numbers: the text first */
    tx = ax + gutter * CELL;
    cols = (bx - tx) / CELL;
    if (cols > COLS_MOST)
        cols = COLS_MOST;
    if (cols < 1)
        cols = 1;
    rows = ah / ROW_H;
    if (rows > ROWS_MOST)
        rows = ROWS_MOST;
    if (rows < 1)
        rows = 1;
}

int view_rows(void)
{
    return rows;
}

/* next_col: the column after a byte C drawn at COL (a tab goes on to the next stop). */
static unsigned next_col(int c, unsigned col)
{
    return c == '\t' ? (col / NOTES_TAB + 1) * NOTES_TAB : col + 1;
}

unsigned view_col(unsigned pos)
{
    unsigned p = text_line_start(&text, text_line_of(&text, pos)), col = 0;

    for (; p < pos; p++)
        col = next_col(text_at(&text, p), col);
    return col;
}

unsigned view_pos_at(unsigned line, unsigned col)
{
    unsigned p = text_line_start(&text, line), end = text_line_end(&text, p), c = 0, next;

    for (; p < end; p++) {
        next = next_col(text_at(&text, p), c);
        if (next > col)
            break;
        c = next;
    }
    return p;
}

/* keep_in_sight: TOP and LEFT moved so the caret is inside the text shown. */
static void keep_in_sight(void)
{
    unsigned line = text_line_of(&text, cur), col = view_col(cur), height = (unsigned)rows, width = (unsigned)cols;

    if (line < top)
        top = line;
    if (line >= top + height)
        top = line - height + 1;
    if (col < left)
        left = col > width / 4 ? col - width / 4 : 0;
    if (col >= left + width)
        left = col - width + width / 4 + 1;
}

/* thumb: the scroll bar's thumb, its top (from the area's) and height; 0 when there is none (all shown). */
static int thumb(int *at, int *height)
{
    unsigned lines = text_lines(&text);
    unsigned long total = (unsigned long)lines - 1 + (unsigned)rows;   /* TOP may go down to the last line */

    if (lines <= (unsigned)rows && top == 0)
        return 0;
    *height = (int)((unsigned long)ah * (unsigned)rows / total);
    if (*height < THUMB_MIN)
        *height = THUMB_MIN;
    *at = (int)((unsigned long)(ah - *height) * (top < lines ? top : lines - 1) / (lines > 1 ? lines - 1 : 1));
    return 1;
}

/* ---- What to draw ---- */

void view_mark_all(void)
{
    dirty = rows >= 32 ? 0xFFFFFFFFul : (1ul << rows) - 1;
    bar_dirty = 1;
    restate = 1;
}

/* mark_range: the rows of lines FROM to TO (either way round), those shown. */
static void mark_range(unsigned from, unsigned to)
{
    unsigned line;

    if (from > to) {
        line = from;
        from = to;
        to = line;
    }
    if (from < top)
        from = top;
    for (line = from; line <= to && line < top + (unsigned)rows; line++)
        dirty |= 1ul << (line - top);
}

void view_mark_lines(unsigned from, int to_end)
{
    mark_range(from, to_end ? top + (unsigned)rows : from);
    if (to_end)
        bar_dirty = 1;
}

void view_layout(void)
{
    ax = W_AREA->x;
    ay = W_AREA->y;
    aw = W_AREA->w;
    ah = W_AREA->h;
    laid = aw >= 4 * CELL && ah >= ROW_H;
    fit();
    follow = 1;
    view_mark_all();
    if (verbose)
        printf("notes: window %ux%u, text at %d,%d, %d rows of %d\n", ui.win.w, ui.win.h, tx, ay, rows, cols);
}

void view_expose(int x, int y, int w, int h)
{
    int r0 = (y - ay) / ROW_H, r1 = (y + h - 1 - ay) / ROW_H;

    if (!laid || x >= ax + aw || x + w <= ax || y >= ay + ah || y + h <= ay)
        return;
    if (r0 < 0)
        r0 = 0;
    for (; r0 <= r1 && r0 < rows; r0++)
        dirty |= 1ul << r0;
    if (x + w > bx)
        bar_dirty = 1;
}

/* ---- Drawing ---- */

/* put: cell I of the row being drawn. */
static void put(int i, int c, unsigned colours)
{
    cell_char[i] = (char)c;
    cell_colours[i] = colours;
}

/* draw_row: row R (line LINE, or blank past the text's end), whose C comment state at its start is STATE; gives the
 * state at its end. */
static int draw_row(int r, unsigned line, int state)
{
    unsigned p, end, n, i, col = 0, next, ss = sel_start(), se = sel_end(), stop = left + (unsigned)cols;
    unsigned plain = GFX_COLOURS(UI_TEXT, UI_BACK), chosen = GFX_COLOURS(UI_BACK, UI_ACCENT), colours;
    int y = ay + r * ROW_H, c, k, start;
    char number[UI_NUMBER_SIZE], *digits_end;

    if (line >= text_lines(&text)) {
        gfx_fill(G, UI_BACK, ax, y, bx - ax, ROW_H);
        return 0;
    }
    p = text_line_start(&text, line);
    end = text_line_end(&text, p);
    n = end - p < NOTES_LINE_MAX ? end - p : NOTES_LINE_MAX;
    text_get(&text, p, n, bytes);
    if (lang != SYN_NONE)
        state = syntax_line(lang, bytes, (int)n, classes, state);
    else
        memset(classes, SYN_TEXT, n);
    if (gutter) {                       /* the number, right-aligned, and a space */
        memset(cell_char, ' ', (unsigned)gutter);
        digits_end = ui_number((unsigned long)line + 1, number);
        k = (int)(digits_end - number);
        memcpy(cell_char + gutter - 1 - k, number, (unsigned)k);
        cell_char[gutter] = 0;
        gfx_text(G, GFX_COLOURS(line == cur_line ? UI_TEXT : UI_LINE, UI_BACK), ax, y, cell_char);
    }
    for (i = 0; p + i < end && col < stop; i++) {
        c = i < n ? bytes[i] : text_at(&text, p + i);
        colours = GFX_COLOURS(class_colours[i < n ? classes[i] : SYN_TEXT], UI_BACK);
        if (p + i >= ss && p + i < se)
            colours = chosen;
        next = next_col(c, col);
        if (c != '\t' && ((unsigned char)c < 0x20 || c == 0x7f)) {
            c = '?';
            if (colours != chosen)
                colours = GFX_COLOURS(UI_ERROR, UI_BACK);
        }
        for (; col < next; col++)
            if (col >= left && col < stop)
                put((int)(col - left), c == '\t' ? ' ' : c, colours);
    }
    if (end < text_length(&text) && end >= ss && end < se && col >= left && col < stop) {
        put((int)(col - left), ' ', chosen);    /* the newline is chosen too */
        col++;
    }
    for (; col < stop; col++)
        if (col >= left)
            put((int)(col - left), ' ', plain);
    for (start = 0, k = 1; k <= cols; k++) {    /* a request for each run of one colour */
        if (k < cols && cell_colours[k] == cell_colours[start])
            continue;
        c = cell_char[k];
        cell_char[k] = 0;
        gfx_text(G, cell_colours[start], tx + start * CELL, y, cell_char + start);
        cell_char[k] = (char)c;
        start = k;
    }
    if (line == cur_line) {
        col = view_col(cur);
        if (col >= left && col < stop)
            gfx_fill(G, ui.focus ? UI_LINE : UI_ACCENT, tx + (int)(col - left) * CELL, y, 2, ROW_H);
    }
    return state;
}

static void draw_bar(void)
{
    int at, height;

    gfx_fill(G, UI_BACK, bx, ay, BAR_W, ah);
    if (thumb(&at, &height))
        gfx_fill(G, UI_LINE, bx + (BAR_W - THUMB_W) / 2, ay + at, THUMB_W, height);
}

static void draw(void)
{
    int r, state;

    cur_line = text_line_of(&text, cur);
    if (restate) {
        row_state[0] = (unsigned char)(lang == SYN_C && top < text_lines(&text)
                                       ? syntax_state(&text, text_line_start(&text, top)) : 0);
        restate = 0;
    }
    for (r = 0; r < rows; r++) {
        if (!(dirty & 1ul << r))
            continue;
        state = draw_row(r, top + (unsigned)r, row_state[r]);
        if (state != row_state[r + 1]) {
            row_state[r + 1] = (unsigned char)state;
            if (r + 1 < rows)
                dirty |= 1ul << (r + 1);        /* a comment opened or closed: the next row's colours change */
        }
    }
    dirty = 0;
    if (bar_dirty)
        draw_bar();
    bar_dirty = 0;
}

void view_update(void)
{
    unsigned length = text_length(&text), line, start_line, end_line;

    if (laid) {
        if (follow || cur != seen.cur || anchor != seen.anchor || length != seen.length)
            keep_in_sight();
        follow = 0;
        fit();
        line = text_line_of(&text, cur);
        start_line = text_line_of(&text, sel_start());
        end_line = text_line_of(&text, sel_end());
        if (top != seen.top || left != seen.left || gutter != seen.gutter)
            view_mark_all();
        else {
            if (text_lines(&text) != seen.lines)
                bar_dirty = 1;
            if (cur != seen.cur || line != seen.line) {
                mark_range(seen.line, seen.line);
                mark_range(line, line);
            }
            if (seen.cur != seen.anchor || cur != anchor) {     /* a selection was or is: its ends that moved */
                if (sel_start() != (seen.cur < seen.anchor ? seen.cur : seen.anchor))
                    mark_range(seen.start_line, start_line);
                if (sel_end() != (seen.cur > seen.anchor ? seen.cur : seen.anchor))
                    mark_range(seen.end_line, end_line);
            }
        }
        if (dirty || bar_dirty)
            draw();
    }
    seen.top = top;
    seen.left = left;
    seen.cur = cur;
    seen.anchor = anchor;
    seen.length = length;
    seen.lines = text_lines(&text);
    seen.gutter = gutter;
    seen.line = laid ? line : text_line_of(&text, cur);
    seen.start_line = laid ? start_line : text_line_of(&text, sel_start());
    seen.end_line = laid ? end_line : text_line_of(&text, sel_end());
}

/* ---- The pointer ---- */

/* point: the position drawn nearest (X, Y): a line's end past it; the line above or below the area (so a drag there
 * scrolls a line). */
static unsigned point(int x, int y)
{
    unsigned lines = text_lines(&text), line, col;

    if (y < ay)
        line = top > 0 ? top - 1 : 0;
    else
        line = top + (unsigned)((y - ay) / ROW_H);
    if (line >= lines)
        line = lines - 1;
    if (x < tx)
        col = left > 0 ? left - 1 : 0;
    else
        col = left + (unsigned)((x - tx + CELL / 2) / CELL);
    return view_pos_at(line, col);
}

/* scroll_to: TOP at LINE (from the scroll bar: the caret stays where it is). */
static void scroll_to(long line)
{
    unsigned lines = text_lines(&text);

    if (line < 0)
        line = 0;
    if (line >= (long)lines)
        line = (long)lines - 1;
    top = (unsigned)line;
}

void view_pointer(int x, int y, unsigned char now)
{
    unsigned char pressed = now & ~held & UI_BUTTON_LEFT;
    int at, height;

    held = now;
    if (!laid)
        return;
    if (pressed) {
        if (x >= bx && x < bx + BAR_W && y >= ay && y < ay + ah) {
            if (!thumb(&at, &height))
                return;
            if (y < ay + at)
                scroll_to((long)top - rows);
            else if (y >= ay + at + height)
                scroll_to((long)top + rows);
            else {
                dragging = DRAG_THUMB;
                grab = y - ay - at;
            }
        } else if (x >= ax && x < bx && y >= ay && y < ay + ah) {
            cur = anchor = point(x, y);
            want = view_col(cur);
            dragging = DRAG_TEXT;
        }
        return;
    }
    if (!(now & UI_BUTTON_LEFT))
        dragging = 0;
    else if (dragging == DRAG_TEXT) {
        cur = point(x, y);
        want = view_col(cur);
    } else if (dragging == DRAG_THUMB && thumb(&at, &height) && ah > height)
        scroll_to((long)(y - ay - grab) * (long)(text_lines(&text) - 1) / (ah - height));
}
