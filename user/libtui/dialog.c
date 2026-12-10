/* user/libtui/dialog.c: dialogs (a message, a choice of buttons, a text field), the status line and the scroll bar.
 *
 * Job: the questions a program asks and the lines it keeps on the screen. A DIALOG is a frame in the middle of the
 * screen, over the program's own screen (drawn again under it each time through tui_redraw), with its title in the top
 * line: tui_message shows lines of text until a key is pressed; tui_choice shows text and a row of buttons ("&Yes":
 * Y chooses it) chosen with Left, Right or Tab and Enter, a button's letter, or a click, Esc giving -1; tui_input
 * edits one line of text in a field (Left, Right, Home, End, Backspace, Delete; Enter keeps it, Esc does not).
 */
#include <string.h>
#include "tui_int.h"

#define DIALOG_MIN_WIDTH 30

/* tui_dialog_frame: a frame of HEIGHT x WIDTH (at most the screen's) in the middle of the screen, with TITLE in its top
 * line; ROW and COL are its top left. */
void tui_dialog_frame(int height, int width, const char *title, int *row, int *col)
{
    int len;

    if (width > tui_cols)
        width = tui_cols;
    if (height > tui_rows)
        height = tui_rows;
    *row = (tui_rows - height) / 2;
    *col = (tui_cols - width) / 2;
    tui_box(*row, *col, height, width, TUI_A_FRAME);
    if (title && *title) {
        len = (int)strlen(title);
        if (len > width - 4)
            len = width - 4;
        tui_put(*row, *col + (width - len) / 2 - 1, ' ', TUI_A_FRAME);
        tui_textn(*row, *col + (width - len) / 2, title, len, TUI_A_TITLE);
        tui_put(*row, *col + (width - len) / 2 + len, ' ', TUI_A_FRAME);
    }
}

/* text_size: the lines of TEXT (split by "\n") and the longest one's length. */
static int text_size(const char *text, int *widest)
{
    int lines = 1, len = 0;

    *widest = 0;
    for (; *text; text++) {
        if (*text == '\n') {
            lines++;
            len = 0;
        } else if (++len > *widest)
            *widest = len;
    }
    return lines;
}

/* draw_text: TEXT's lines from ROW, COL, each at most WIDTH. */
static void draw_text(int row, int col, const char *text, int width)
{
    const char *end;

    for (;;) {
        for (end = text; *end && *end != '\n'; end++)
            ;
        tui_textn(row++, col, text, (int)(end - text) < width ? (int)(end - text) : width, TUI_A_NORMAL);
        if (!*end)
            return;
        text = end + 1;
    }
}

/* buttons_width: the cells a row of COUNT buttons takes: " label " each, two cells between. */
static int buttons_width(const char *const *buttons, int count)
{
    int width = 0, i;

    for (i = 0; i < count; i++)
        width += tui_label_len(buttons[i]) + 2 + (i ? 2 : 0);
    return width;
}

/* button_at: the button under column COL of a row of buttons starting at LEFT, or -1. */
static int button_at(const char *const *buttons, int count, int left, int col)
{
    int i, width;

    for (i = 0; i < count; i++) {
        width = tui_label_len(buttons[i]) + 2;
        if (col >= left && col < left + width)
            return i;
        left += width + 2;
    }
    return -1;
}

/* dialog: the frame, TEXT, and COUNT BUTTONS (none: any key closes it); the button chosen, or -1 for Esc. */
static int dialog(const char *title, const char *text, const char *const *buttons, int count)
{
    int widest, lines = text_size(text, &widest), width, height, row, col, left, chosen = 0, key, i, n;

    width = widest + 4;
    n = buttons_width(buttons, count) + 4;
    if (width < n)
        width = n;
    if (width < DIALOG_MIN_WIDTH)
        width = DIALOG_MIN_WIDTH;
    height = lines + (count ? 4 : 2);
    for (;;) {
        if (tui_redraw)
            tui_redraw();
        tui_dialog_frame(height, width, title, &row, &col);
        draw_text(row + 1, col + 2, text, width - 4);
        left = col + (width - buttons_width(buttons, count)) / 2;
        for (i = 0, n = left; i < count; i++) {
            tui_fill(row + height - 2, n, 1, tui_label_len(buttons[i]) + 2, ' ',
                     i == chosen ? TUI_A_SELECT : TUI_A_BUTTON);
            tui_label(row + height - 2, n + 1, buttons[i], i == chosen ? TUI_A_SELECT : TUI_A_BUTTON,
                      i == chosen ? TUI_A_SELECT : TUI_ATTR(TUI_ACCENT, TUI_DIM));
            if (i == chosen)
                tui_cursor(row + height - 2, n + 1);
            n += tui_label_len(buttons[i]) + 4;
        }
        if (!count)
            tui_cursor(row + height - 1, col + width - 1);
        tui_flush();
        key = tui_getkey();
        if (key == TUI_KEY_RESIZE)
            continue;
        if (!count)
            return key == TUI_KEY_EOF ? -1 : 0;
        if (key == TUI_KEY_ESC || key == TUI_KEY_EOF)
            return -1;
        if (key == TUI_KEY_ENTER)
            return chosen;
        if (TUI_IS_ALT(key))
            key &= 0xFF;                /* Alt+Y (or Esc and Y typed at once) is Y */
        if (key == TUI_KEY_LEFT)
            chosen = (chosen + count - 1) % count;
        else if (key == TUI_KEY_RIGHT || key == TUI_KEY_TAB)
            chosen = (chosen + 1) % count;
        else if (key == TUI_KEY_MOUSE && tui_mouse_event.press && tui_mouse_event.row == row + height - 2) {
            i = button_at(buttons, count, left, tui_mouse_event.col);
            if (i >= 0)
                return i;
        } else if (key >= 0x20 && key <= 0xFF) {
            if (key >= 'A' && key <= 'Z')
                key += 'a' - 'A';
            for (i = 0; i < count; i++)
                if (tui_label_key(buttons[i]) == key)
                    return i;
        }
    }
}

/* tui_message: TEXT in a dialog titled TITLE until a key is pressed; 0 (-1 when the program should end). */
int tui_message(const char *title, const char *text)
{
    return dialog(title, text, 0, 0);
}

/* tui_choice: TEXT and COUNT BUTTONS in a dialog titled TITLE; the button chosen (0 first), or -1 for Esc. */
int tui_choice(const char *title, const char *text, const char *const *buttons, int count)
{
    return dialog(title, text, buttons, count);
}

/* tui_yesno: TEXT and the buttons Yes and No; 1 for yes, 0 for no, -1 for Esc. */
int tui_yesno(const char *title, const char *text)
{
    static const char *const yes_no[] = { "&Yes", "&No" };
    int got = dialog(title, text, yes_no, 2);

    return got < 0 ? -1 : got == 0;
}

/* tui_input: edit the text in BUF (SIZE bytes with its zero) in a field under PROMPT, in a dialog titled TITLE; 1 when
 * Enter keeps it, 0 when Esc leaves (BUF is then as it was given). */
int tui_input(const char *title, const char *prompt, char *buf, int size)
{
    char keep[128];                     /* BUF as it was given, for Esc */
    int len = (int)strlen(buf), pos = len, first = 0, width, row, col, field, key;

    if (size > (int)sizeof keep)
        size = (int)sizeof keep;
    strcpy(keep, buf);
    width = (int)strlen(prompt) + 4;
    if (width < 44)
        width = 44;
    for (;;) {
        if (tui_redraw)
            tui_redraw();
        if (width > tui_cols)
            width = tui_cols;
        tui_dialog_frame(5, width, title, &row, &col);
        field = width - 4;
        tui_textn(row + 1, col + 2, prompt, field, TUI_A_NORMAL);
        if (pos < first)
            first = pos;
        if (pos >= first + field)
            first = pos - field + 1;
        tui_fill(row + 2, col + 2, 1, field, ' ', TUI_A_FIELD);
        tui_textn(row + 2, col + 2, buf + first, field, TUI_A_FIELD);
        tui_text(row + 3, col + 2, "Enter: OK   Esc: cancel", TUI_ATTR(TUI_DIM, TUI_BLACK));
        tui_cursor(row + 2, col + 2 + pos - first);
        tui_flush();
        key = tui_getkey();
        switch (key) {
        case TUI_KEY_ENTER:
            return 1;
        case TUI_KEY_ESC:
        case TUI_KEY_EOF:
            strcpy(buf, keep);
            return 0;
        case TUI_KEY_LEFT:
            if (pos > 0)
                pos--;
            break;
        case TUI_KEY_RIGHT:
            if (pos < len)
                pos++;
            break;
        case TUI_KEY_HOME:
        case TUI_CTRL('A'):
            pos = 0;
            break;
        case TUI_KEY_END:
        case TUI_CTRL('E'):
            pos = len;
            break;
        case TUI_KEY_BACKSPACE:
            if (pos == 0)
                break;
            pos--;
            /* fall through: the character before the cursor goes */
        case TUI_KEY_DELETE:
            if (pos < len) {
                memmove(buf + pos, buf + pos + 1, (unsigned)(len - pos));
                len--;
            }
            break;
        case TUI_CTRL('U'):
            buf[0] = 0;
            len = pos = 0;
            break;
        default:
            if (TUI_IS_ALT(key)) {      /* Esc and a key typed at once: the Esc counts */
                strcpy(buf, keep);
                return 0;
            }
            if (key >= 0x20 && key <= 0xFF && key != 0x7f && len < size - 1) {
                memmove(buf + pos + 1, buf + pos, (unsigned)(len - pos + 1));
                buf[pos++] = (char)key;
                len++;
            }
        }
    }
}

/* tui_status: a status line on ROW in ATTR: LEFT from its second column, RIGHT ending at its last but one. */
void tui_status(int row, const char *left, const char *right, unsigned char attr)
{
    tui_fill(row, 0, 1, tui_cols, ' ', attr);
    if (left)
        tui_text(row, 1, left, attr);
    if (right)
        tui_text(row, tui_cols - 1 - (int)strlen(right), right, attr);
}

/* tui_scrollbar: a vertical scroll bar of HEIGHT cells from ROW, COL, for TOTAL lines of which VISIBLE are shown from
 * line FIRST: a track of shade with a thumb as long as the part shown, where it is. */
void tui_scrollbar(int row, int col, int height, unsigned long total, unsigned long first, unsigned visible)
{
    unsigned long size, at;

    tui_fill(row, col, height, 1, TUI_CH_SHADE, TUI_A_TRACK);
    if (height <= 0)
        return;
    if (total <= visible) {
        tui_fill(row, col, height, 1, TUI_CH_BLOCK, TUI_A_THUMB);
        return;
    }
    size = (unsigned long)height * visible / total;
    if (size < 1)
        size = 1;
    if (first > total - visible)
        first = total - visible;
    at = ((unsigned long)height - size) * first / (total - visible);
    tui_fill(row + (int)at, col, (int)size, 1, TUI_CH_BLOCK, TUI_A_THUMB);
}
