/* user/libtui/list.c: a list of lines in a box: drawn, moved with keys and the wheel, or run as a dialog.
 *
 * Job: a list widget for terminal programs: the lines of LIST->items, from LIST->top, in a box of cells, with a scroll
 * bar in its last column when they do not all fit. A list whose CHOSEN is 0 or more has a chosen line (marked in the
 * accent), which Up, Down, Page Up, Page Down, Home and End move and the list follows; one whose CHOSEN is -1 is only
 * read (a help text), and the keys scroll it. tui_list_run shows a list in a dialog until Enter (a line chosen) or Esc.
 */
#include <string.h>
#include "tui_int.h"

/* tui_list_draw: LIST in HEIGHT x WIDTH cells from ROW, COL (the scroll bar, when needed, in its last column). */
void tui_list_draw(tui_list_t *list, int row, int col, int height, int width)
{
    int i, n, text = width;
    unsigned char attr;

    if (list->count > height) {
        text = width - 1;
        tui_scrollbar(row, col + width - 1, height, (unsigned long)list->count, (unsigned long)list->top,
                      (unsigned)height);
    }
    for (i = 0; i < height; i++) {
        n = list->top + i;
        attr = n == list->chosen ? TUI_A_SELECT : TUI_A_NORMAL;
        tui_fill(row + i, col, 1, text, ' ', attr);
        if (n < list->count)
            tui_textn(row + i, col + 1, list->items[n], text - 2, attr);
    }
}

/* follow: keep LIST's chosen line (or, read only, its top) within the HEIGHT lines shown. */
static void follow(tui_list_t *list, int height)
{
    int last = list->count - height;

    if (list->chosen >= 0) {
        if (list->chosen >= list->count)
            list->chosen = list->count - 1;
        if (list->chosen < 0)
            list->chosen = 0;
        if (list->chosen < list->top)
            list->top = list->chosen;
        if (list->chosen >= list->top + height)
            list->top = list->chosen - height + 1;
    }
    if (list->top > last)
        list->top = last;
    if (list->top < 0)
        list->top = 0;
}

/* tui_list_key: move LIST shown in HEIGHT lines by KEY (the arrows, the pages, Home, End, the wheel); 1 when KEY was
 * one of them. */
int tui_list_key(tui_list_t *list, int key, int height)
{
    int step;

    switch (key) {
    case TUI_KEY_UP: step = -1; break;
    case TUI_KEY_DOWN: step = 1; break;
    case TUI_KEY_PGUP: step = -height; break;
    case TUI_KEY_PGDN: step = height; break;
    case TUI_KEY_HOME: step = -list->count; break;
    case TUI_KEY_END: step = list->count; break;
    case TUI_KEY_MOUSE:
        if (tui_mouse_event.button == TUI_MOUSE_WHEEL_UP)
            step = -3;
        else if (tui_mouse_event.button == TUI_MOUSE_WHEEL_DOWN)
            step = 3;
        else
            return 0;
        list->top += step;              /* the wheel scrolls, whatever is chosen */
        follow(list, height);
        if (list->chosen >= 0 && (list->chosen < list->top || list->chosen >= list->top + height))
            list->chosen = step < 0 ? list->top + height - 1 : list->top;
        return 1;
    default:
        return 0;
    }
    if (list->chosen >= 0)
        list->chosen += step;
    else
        list->top += step;
    follow(list, height);
    return 1;
}

/* tui_list_run: LIST in a dialog titled TITLE, as tall as the screen allows; 1 when Enter chose a line (LIST->chosen),
 * 0 for Esc (a list only read closes with Enter or Esc, giving 0). A click on a line chooses it. */
int tui_list_run(const char *title, tui_list_t *list)
{
    int width = 0, height, row, col, key, i, n;

    for (i = 0; i < list->count; i++) {
        n = (int)strlen(list->items[i]);
        if (n > width)
            width = n;
    }
    width += 5;
    for (;;) {
        if (width > tui_cols - 2)
            width = tui_cols - 2;
        height = list->count < tui_rows - 4 ? list->count : tui_rows - 4;
        follow(list, height);
        if (tui_redraw)
            tui_redraw();
        tui_dialog_frame(height + 2, width, title, &row, &col);
        tui_list_draw(list, row + 1, col + 1, height, width - 2);
        tui_cursor(row + 1 + (list->chosen >= 0 ? list->chosen - list->top : 0), col + 1);
        tui_flush();
        key = tui_getkey();
        if (key == TUI_KEY_ENTER)
            return list->chosen >= 0;
        if (key == TUI_KEY_ESC || key == TUI_KEY_EOF || TUI_IS_ALT(key) || (list->chosen < 0 && (key == 'q' || key == TUI_CTRL('G'))))
            return 0;
        if (key == TUI_KEY_MOUSE && tui_mouse_event.press && tui_mouse_event.button == TUI_MOUSE_LEFT
            && list->chosen >= 0) {
            n = list->top + tui_mouse_event.row - (row + 1);
            if (n >= list->top && n < list->top + height && n < list->count) {
                list->chosen = n;
                return 1;
            }
            continue;
        }
        tui_list_key(list, key, height);
    }
}
