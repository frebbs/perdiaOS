/* user/edit/view.c: /bin/edit's screen: the menu bar, the text with its line numbers and scroll bar, the status line.
 *
 * Job: draw the whole screen into libtui's grid (view_draw, which is also libtui's tui_redraw, so a menu or a dialog
 * is drawn over it), and keep the cursor on the screen (view_follow). Row 0 is the menu bar; rows 1 to the last but
 * one show the text from line TOP, each after its number (the GUTTER: as many digits as the last line's number, at
 * least three, and a space) and from column LEFT (a long line scrolls sideways with the cursor); the last column is
 * the scroll bar; the last row is the status line: the file's name and "[modified]", or the last message, and the
 * cursor's line and column. A click on the scroll bar jumps to that part of the file (view_bar). A tab is drawn as spaces to the next multiple of EDIT_TAB columns, a control byte as "?"
 * in the error's colour, text found by a search in the accent (mark_pos, mark_len).
 */
#include <string.h>
#include "edit.h"

static const char *const language_names[] = { "", "asm", "C", "sh", "conf" };
/* The attribute of each of syntax.h's classes. */
static const unsigned char class_attrs[SYN_CLASSES] = { EDIT_A_TEXT, EDIT_A_KEYWORD, EDIT_A_TYPE, EDIT_A_PREPROC,
    EDIT_A_STRING, EDIT_A_NUMBER, EDIT_A_COMMENT, EDIT_A_LABEL };
static unsigned cur_line;               /* the cursor's line, while the screen is drawn */

/* gutter: the line numbers' width, the space after them included. */
static int gutter(void)
{
    unsigned lines = text_lines(&text);
    int digits = 1;

    while (lines >= 10) {
        lines /= 10;
        digits++;
    }
    return (digits < 3 ? 3 : digits) + 1;
}

/* text_width: the columns of text shown, between the gutter and the scroll bar. */
static int text_width(void)
{
    int width = tui_cols - gutter() - 1;

    return width < 1 ? 1 : width;
}

/* view_height: the lines of text shown: the rows between the menu bar and the status line. */
int view_height(void)
{
    return tui_rows > 3 ? tui_rows - 2 : 1;
}

/* next_col: the column after a byte C drawn at COL (a tab goes on to the next stop). */
static unsigned next_col(int c, unsigned col)
{
    return c == '\t' ? (col / EDIT_TAB + 1) * EDIT_TAB : col + 1;
}

/* view_col: the column the byte at POS is drawn at, counting from its line's start. */
unsigned view_col(unsigned pos)
{
    unsigned p = text_line_start(&text, text_line_of(&text, pos)), col = 0;

    for (; p < pos; p++)
        col = next_col(text_at(&text, p), col);
    return col;
}

/* view_pos_at: the position in LINE drawn at column COL: the byte there (the tab that covers it), or the line's end. */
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

/* view_follow: move TOP and LEFT so the cursor is inside the text shown. */
void view_follow(void)
{
    unsigned line = text_line_of(&text, cur), col = view_col(cur), height = (unsigned)view_height(),
             width = (unsigned)text_width();

    if (line < top)
        top = line;
    if (line >= top + height)
        top = line - height + 1;
    if (col < left)
        left = col > width / 4 ? col - width / 4 : 0;
    if (col >= left + width)
        left = col - width + width / 4 + 1;
}

/* view_click: a click at screen cell ROW, COL: the cursor goes to the text drawn there (a line's end when the click is
 * past it, the last line's when below it). */
void view_click(int row, int col)
{
    unsigned line = top + (unsigned)(row - 1);

    if (row < 1 || row > view_height())
        return;
    if (line >= text_lines(&text))
        line = text_lines(&text) - 1;
    col -= gutter();
    cur = view_pos_at(line, col < 0 ? left : left + (unsigned)col);
    want = view_col(cur);
}

/* view_bar: a click at screen cell ROW, COL: when it is on the scroll bar (the last column, beside the text), the
 * cursor jumps to the same part of the file (the bar's top cell is the first line, its bottom cell the last) and the
 * text follows it; 1 then, 0 when the click was elsewhere. */
int view_bar(int row, int col)
{
    unsigned lines = text_lines(&text), height = (unsigned)view_height(), line = 0;

    if (col != tui_cols - 1 || row < 1 || row > (int)height)
        return 0;
    if (height > 1)
        line = (unsigned)((unsigned long)(unsigned)(row - 1) * (lines - 1) / (height - 1));
    cur = view_pos_at(line, want);
    return 1;
}

/* view_say: the message for the status line: A, then B (0 for none). */
void view_say(const char *a, const char *b)
{
    int n = 0;

    while (*a && n < (int)sizeof message - 1)
        message[n++] = *a++;
    while (b && *b && n < (int)sizeof message - 1)
        message[n++] = *b++;
    message[n] = 0;
}

/* draw_line: line LINE, whose first byte is at P, on screen row ROW; STATE is the syntax state at its start and the
 * state at its end comes back. */
static int draw_line(int row, unsigned line, unsigned p, int state)
{
    char bytes[EDIT_LINE_MAX];
    unsigned char attrs[EDIT_LINE_MAX];
    char number[8];
    unsigned end = text_line_end(&text, p), n = end - p, col = 0, next, i;
    int g = gutter(), width = text_width(), c;
    unsigned char attr;

    tui_fill(row, 0, 1, g + width, ' ', EDIT_A_TEXT);
    i = tui_utoa((unsigned long)line + 1, number);
    tui_text(row, g - 1 - (int)i, number, line == cur_line ? EDIT_A_GUTTER_NOW : EDIT_A_GUTTER);
    if (n > EDIT_LINE_MAX)
        n = EDIT_LINE_MAX;
    text_get(&text, p, n, bytes);
    if (lang != SYN_NONE) {
        state = syntax_line(lang, bytes, (int)n, attrs, state);
        for (i = 0; i < n; i++)
            attrs[i] = class_attrs[attrs[i]];
    } else
        memset(attrs, EDIT_A_TEXT, n);
    for (i = 0; p + i < end && col < left + (unsigned)width; i++) {
        c = text_at(&text, p + i);
        attr = i < n ? attrs[i] : EDIT_A_TEXT;
        if (mark_len && p + i >= mark_pos && p + i < mark_pos + mark_len)
            attr = TUI_A_SELECT;
        next = next_col(c, col);
        for (; col < next; col++) {
            if (col < left || col >= left + (unsigned)width)
                continue;
            if (c == '\t')
                tui_put(row, g + (int)(col - left), ' ', attr);
            else if (c < 0x20 || c == 0x7f)
                tui_put(row, g + (int)(col - left), '?', EDIT_A_CONTROL);
            else
                tui_put(row, g + (int)(col - left), c, attr);
        }
    }
    return state;
}

/* status: the status line: the message, or the name and whether it is modified; the line, the column, the language. */
static void status(void)
{
    char left_text[EDIT_NAME_MAX + 16], right_text[40];
    unsigned line = text_line_of(&text, cur);
    int n;

    if (message[0])
        strcpy(left_text, message);
    else {
        strcpy(left_text, name[0] ? name : "(new file)");
        if (text_modified(&text))
            strcpy(left_text + strlen(left_text), " [modified]");
    }
    strcpy(right_text, "Ln ");
    n = 3 + (int)tui_utoa((unsigned long)line + 1, right_text + 3);
    strcpy(right_text + n, ", Col ");
    n += 6 + (int)tui_utoa((unsigned long)view_col(cur) + 1, right_text + n + 6);
    if (lang != SYN_NONE) {
        strcpy(right_text + n, "  ");
        strcpy(right_text + n + 2, language_names[lang]);
    }
    tui_status(tui_rows - 1, left_text, right_text, TUI_A_BAR);
}

/* view_draw: the whole screen (the file's header), the cursor at its place. */
void view_draw(void)
{
    int height = view_height(), row, state;
    unsigned line, p, lines = text_lines(&text), length = text_length(&text);

    cur_line = text_line_of(&text, cur);
    tui_menubar_draw(edit_menus, edit_menu_count, -1);
    p = text_line_start(&text, top);
    state = lang == SYN_C ? syntax_state(&text, p) : 0;
    for (row = 0, line = top; row < height; row++, line++) {
        if (line < lines) {
            state = draw_line(1 + row, line, p, state);
            p = text_line_end(&text, p);
            if (p < length)
                p++;
        } else
            tui_fill(1 + row, 0, 1, tui_cols - 1, ' ', EDIT_A_TEXT);
    }
    tui_scrollbar(1, tui_cols - 1, height, (unsigned long)lines + (unsigned)height - 1, top, (unsigned)height);
    status();
    tui_cursor(1 + (int)(cur_line - top), gutter() + (int)(view_col(cur) - left));
}
