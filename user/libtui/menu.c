/* user/libtui/menu.c: the menu bar on the screen's top row, and its drop-down menus.
 *
 * Job: a program's commands, listed where a person can find them (PLAN.md, "the applications after the desktop
 * session": a text-UI look). The bar is row 0: each menu's title (" File ", its key letter in the accent). F10 or Esc
 * opens the bar on its first title; Alt and a title's letter (ESC and the letter: keys.c) opens that menu at once.
 * On the bar, Left and Right choose a title, Enter or Down drops its menu, a title's letter drops that one. In a menu,
 * Up and Down choose an item, Left and Right go to the next menu, Enter or an item's letter gives the item's command,
 * Esc or F10 closes. A click on a title drops its menu, a click on an item gives its command, a click elsewhere
 * closes. The program's screen is drawn under the menu each time (tui_redraw), so nothing needs saving.
 */
#include <string.h>
#include "tui_int.h"

/* title_col: the column of menu N's title on the bar. */
static int title_col(const tui_menu_t *menus, int n)
{
    int col = 1, i;

    for (i = 0; i < n; i++)
        col += tui_label_len(menus[i].title) + 2;
    return col;
}

/* tui_menubar_draw: the bar on row 0, menu CHOSEN's title marked (-1: none). */
void tui_menubar_draw(const tui_menu_t *menus, int count, int chosen)
{
    int i, col;

    tui_fill(0, 0, 1, tui_cols, ' ', TUI_A_BAR);
    for (i = 0; i < count; i++) {
        col = title_col(menus, i);
        if (i == chosen) {
            tui_fill(0, col, 1, tui_label_len(menus[i].title) + 2, ' ', TUI_A_SELECT);
            tui_label(0, col + 1, menus[i].title, TUI_A_SELECT, TUI_A_SELECT);
        } else
            tui_label(0, col + 1, menus[i].title, TUI_A_BAR, TUI_A_BAR_KEY);
    }
}

/* title_of: the menu whose title's letter is KEY, or -1. */
static int title_of(const tui_menu_t *menus, int count, int key)
{
    int i;

    if (key >= 'A' && key <= 'Z')
        key += 'a' - 'A';
    for (i = 0; i < count; i++)
        if (tui_label_key(menus[i].title) == key)
            return i;
    return -1;
}

/* tui_menu_key: does KEY open the menu bar: F10, Esc, or Alt and a title's letter? */
int tui_menu_key(const tui_menu_t *menus, int count, int key)
{
    if (key == TUI_KEY_F(10) || key == TUI_KEY_ESC)
        return 1;
    return TUI_IS_ALT(key) && title_of(menus, count, key & 0xFF) >= 0;
}

/* menu_width: the drop-down's width, its frame included: the longest label, two spaces and the longest shortcut. */
static int menu_width(const tui_menu_t *menu)
{
    int label = 0, keys = 0, i, n;

    for (i = 0; i < menu->count; i++) {
        if (!menu->items[i].label)
            continue;
        n = tui_label_len(menu->items[i].label);
        if (n > label)
            label = n;
        if (menu->items[i].shortcut) {
            n = (int)strlen(menu->items[i].shortcut);
            if (n > keys)
                keys = n;
        }
    }
    return label + (keys ? keys + 2 : 0) + 4;
}

/* menu_col: the drop-down's left column: under its title, moved left to fit on the screen. */
static int menu_col(const tui_menu_t *menus, int n)
{
    int col = title_col(menus, n), width = menu_width(&menus[n]);

    if (col + width > tui_cols)
        col = tui_cols - width;
    return col < 0 ? 0 : col;
}

/* draw_menu: menu N dropped from the bar, item CHOSEN marked. */
static void draw_menu(const tui_menu_t *menus, int n, int chosen)
{
    const tui_menu_t *menu = &menus[n];
    int col = menu_col(menus, n), width = menu_width(menu), i, row;
    unsigned char attr, key;

    tui_box(1, col, menu->count + 2, width, TUI_A_FRAME);
    for (i = 0; i < menu->count; i++) {
        row = 2 + i;
        if (!menu->items[i].label) {
            tui_fill(row, col + 1, 1, width - 2, TUI_CH_HLINE, TUI_A_FRAME);
            tui_put(row, col, TUI_CH_LTEE, TUI_A_FRAME);
            tui_put(row, col + width - 1, TUI_CH_RTEE, TUI_A_FRAME);
            continue;
        }
        attr = i == chosen ? TUI_A_SELECT : TUI_A_NORMAL;
        key = i == chosen ? TUI_A_SELECT : TUI_A_KEY;
        tui_fill(row, col + 1, 1, width - 2, ' ', attr);
        tui_label(row, col + 2, menu->items[i].label, attr, key);
        if (menu->items[i].shortcut)
            tui_text(row, col + width - 2 - (int)strlen(menu->items[i].shortcut), menu->items[i].shortcut,
                     i == chosen ? TUI_A_SELECT : TUI_ATTR(TUI_DIM, TUI_BLACK));
    }
    tui_cursor(2 + chosen, col + 1);
}

/* step_item: the next item of MENU from ITEM going by STEP (1 or -1) that is not a separator, round the end. */
static int step_item(const tui_menu_t *menu, int item, int step)
{
    int i;

    for (i = 0; i < menu->count; i++) {
        item = (item + step + menu->count) % menu->count;
        if (menu->items[item].label)
            return item;
    }
    return item;
}

/* item_of: the item of MENU whose letter is KEY, or -1. */
static int item_of(const tui_menu_t *menu, int key)
{
    int i;

    if (key >= 'A' && key <= 'Z')
        key += 'a' - 'A';
    for (i = 0; i < menu->count; i++)
        if (menu->items[i].label && tui_label_key(menu->items[i].label) == key)
            return i;
    return -1;
}

/* click: a mouse press while menu N is open (DROPPED) or only chosen on the bar. Gives the command of an item hit; -1
 * when the press chose a title (N is it now); 0 when it was elsewhere (the menu closes). */
static int click(const tui_menu_t *menus, int count, int *n, int *dropped)
{
    int row = tui_mouse_event.row, col = tui_mouse_event.col, i, left;

    if (row == 0) {
        for (i = 0; i < count; i++) {
            left = title_col(menus, i);
            if (col >= left && col < left + tui_label_len(menus[i].title) + 2) {
                *n = i;
                *dropped = 1;
                return -1;
            }
        }
        return 0;
    }
    left = menu_col(menus, *n);
    i = row - 2;
    if (*dropped && i >= 0 && i < menus[*n].count && col > left && col < left + menu_width(&menus[*n]) - 1
        && menus[*n].items[i].label)
        return menus[*n].items[i].command;
    return 0;
}

/* tui_menu_run: the menu bar, opened by KEY (F10 or Esc: on the first title; Alt+letter: that menu dropped; a mouse
 * press on the bar: the title under it), until a command is chosen (given) or the menus close (0). */
int tui_menu_run(const tui_menu_t *menus, int count, int key)
{
    int n = 0, dropped = 0, item = 0, got;

    if (TUI_IS_ALT(key)) {
        n = title_of(menus, count, key & 0xFF);
        dropped = 1;
    } else if (key == TUI_KEY_MOUSE) {
        got = click(menus, count, &n, &dropped);
        if (got >= 0)
            return got;
    }
    if (n < 0)
        n = 0;
    item = step_item(&menus[n], -1, 1);
    for (;;) {
        if (tui_redraw)
            tui_redraw();
        tui_menubar_draw(menus, count, n);
        if (dropped)
            draw_menu(menus, n, item);
        else
            tui_cursor(0, title_col(menus, n) + 1);
        tui_flush();
        key = tui_getkey();
        if (TUI_IS_ALT(key) && title_of(menus, count, key & 0xFF) >= 0) {
            n = title_of(menus, count, key & 0xFF);
            dropped = 1;
            item = step_item(&menus[n], -1, 1);
            continue;
        }
        switch (key) {
        case TUI_KEY_EOF:
        case TUI_KEY_ESC:
        case TUI_KEY_F(10):
            return 0;
        case TUI_KEY_LEFT:
        case TUI_KEY_RIGHT:
            n = (n + (key == TUI_KEY_LEFT ? count - 1 : 1)) % count;
            item = step_item(&menus[n], -1, 1);
            continue;
        case TUI_KEY_UP:
        case TUI_KEY_DOWN:
            if (dropped)
                item = step_item(&menus[n], item, key == TUI_KEY_UP ? -1 : 1);
            dropped = 1;
            continue;
        case TUI_KEY_ENTER:
            if (dropped)
                return menus[n].items[item].command;
            dropped = 1;
            continue;
        case TUI_KEY_MOUSE:
            if (!tui_mouse_event.press || tui_mouse_event.button != TUI_MOUSE_LEFT)
                continue;
            got = click(menus, count, &n, &dropped);
            if (got >= 0)
                return got;
            item = step_item(&menus[n], -1, 1);
            continue;
        }
        if (key < 0x20 || key > 0xFF)
            continue;
        if (!dropped) {
            got = title_of(menus, count, key);
            if (got >= 0) {
                n = got;
                dropped = 1;
                item = step_item(&menus[n], -1, 1);
            }
            continue;
        }
        got = item_of(&menus[n], key);
        if (got >= 0)
            return menus[n].items[got].command;
    }
}
