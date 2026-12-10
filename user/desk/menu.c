/* user/desk/menu.c: the launcher menu: a field that filters, the applications, Log off and Shut down.
 *
 * Job: the desktop session's launcher menu (PLAN.md, "the desktop's look is dark and modern"): a POPUP window
 * (docs/WINDOWS.md, "The desktop's protocol") rising from the taskbar's launcher button, opened by a click on that
 * button or by Alt+Space (WIN_EV_MENU), closed by Esc or a click outside it (WIN_EV_DISMISS: the server takes that
 * click, so a click on the launcher button while the menu is open only closes it).
 *
 *   +--------------------------+  the FIELD: what is typed; the list shows the applications whose name has it
 *   | ( Search_              ) |    (case ignored), as soon as each key is typed
 *   | [ic] Btop                |  the LIST: ROWS rows, the chosen one a pill in the accent; it scrolls to keep the
 *   | [ic] Clock               |    chosen one in sight (a thin bar at the right says where it is)
 *   | ...                      |
 *   |--------------------------|
 *   | [ic] Log off [ic] Shut down |  the FOOT: two more choices after the list
 *   +--------------------------+
 *
 * Up and Down (PgUp, PgDn, Home, End) move the choice through the list and on to the foot (and round), Tab jumps
 * between the list and the foot, Enter or a click takes it; letters, Backspace and Ctrl+U change the field; the
 * pointer over a row chooses it. An application is started by the window server (apps.c: its manifest's rule and
 * command, the launcher's spawn request) and the menu closes. Log off ends the session (WIN_ACT_LOGOFF), Shut down
 * halts the machine once the disks are written (desk.c).
 *
 * Speed: the whole menu is drawn at its expose, in one write (out.c); a key typed draws the field and the list, a
 * move of the choice the two rows that changed (the list only when it scrolls).
 */
#include "desk.h"

#define MENU_W 256
#define MENU_H 320                      /* (the server's first place for a popup, so it opens where it stays) */
#define MENU_X 8
#define MENU_Y (SCREEN_H - 4 - 32 - 4 - MENU_H)     /* 4 above the taskbar (bar.c: 32 tall, 4 above the edge) */
#define FIELD_Y 8
#define FIELD_H 24
#define TEXT_X 16
#define LIST_X 8
#define LIST_W 240
#define LIST_Y 40
#define ROW_H 20
#define ROWS 12
#define SCROLL_X 250
#define LINE_Y (LIST_Y + ROWS * ROW_H + 6)
#define FOOT_Y (LINE_Y + 6)
#define FOOT_W 116
#define FILTER_MAX 15
#define KEY_CTRL_U 21

win_t menu_win;
int menu_open;
static char filter[FILTER_MAX + 1];
static int length;
static unsigned char shown[APPS_MAX];   /* the applications the field lets through, by their place in apps */
static int count;
static int chosen;                      /* 0 .. count - 1 an application; count Log off; count + 1 Shut down */
static int top;                         /* the application on the list's first row */
static unsigned pressed;
static const char *const foot_text[2] = { "Log off", "Shut down" };
static const char *const foot_icon[2] = { "logoff16", "shutdown16" };

static void choose(void)
{
    int i;

    count = 0;
    for (i = 0; i < app_count; i++)
        if (text_has(apps[i].name, filter))
            shown[count++] = (unsigned char)i;
    chosen = 0;
    top = 0;
}

static void field(void)
{
    out_fill(C_SURFACE, TEXT_X, FIELD_Y + 4, LIST_W - 16, 16);
    if (length)
        out_text(C_BRIGHT, C_SURFACE, TEXT_X, FIELD_Y + 4, filter, FILTER_MAX);
    else
        out_text(C_LINE, C_SURFACE, TEXT_X + 8, FIELD_Y + 4, "Search", 6);
    out_fill(C_ACCENT, TEXT_X + length * 8, FIELD_Y + 4, 2, 16);
}

/* item: draw choice I (a row of the list in sight, or one of the foot's two). */
static void item(int i)
{
    int on = i == chosen, x, y, w;
    const char *icon, *text;
    char name[ICON_NAME_SIZE];

    if (i < count) {
        if (i < top || i >= top + ROWS)
            return;
        x = LIST_X;
        y = LIST_Y + (i - top) * ROW_H;
        w = LIST_W;
        icon = app_small_icon(&apps[shown[i]], name);
        text = apps[shown[i]].name;
    } else {
        x = LIST_X + (i - count) * (LIST_W - FOOT_W);
        y = FOOT_Y;
        w = FOOT_W;
        icon = foot_icon[i - count];
        text = foot_text[i - count];
    }
    out_fill(C_SURFACE, x, y, w, ROW_H);
    if (on)
        out_round(C_ACCENT, x, y, w, ROW_H, 6);
    out_text(on ? C_SURFACE : C_TEXT, on ? C_ACCENT : C_SURFACE, x + 32, y + 2, text, (w - 40) / 8);
    out_icon_small(x + 8, y + 2, icon);
}

static void list(void)
{
    int i;

    out_fill(C_SURFACE, LIST_X, LIST_Y, MENU_W - 2 * LIST_X + 4, ROWS * ROW_H);
    if (count == 0)
        out_text(C_LINE, C_SURFACE, TEXT_X + 8, LIST_Y + 2, "Nothing found", 13);
    for (i = top; i < count && i < top + ROWS; i++)
        item(i);
    if (count > ROWS)                   /* where the rows in sight are among them all */
        out_fill(C_LINE, SCROLL_X, LIST_Y + ROWS * ROW_H * top / count, 2, ROWS * ROW_H * ROWS / count);
}

static void foot(void)
{
    item(count);
    item(count + 1);
}

static void draw(void)
{
    out_begin(&menu_win);
    out_fill(C_LINE, 0, 0, MENU_W, 1);
    out_fill(C_LINE, 0, MENU_H - 1, MENU_W, 1);
    out_fill(C_LINE, 0, 0, 1, MENU_H);
    out_fill(C_LINE, MENU_W - 1, 0, 1, MENU_H);
    out_round(C_LINE, LIST_X, FIELD_Y, LIST_W, FIELD_H, 6);
    out_round(C_SURFACE, LIST_X + 1, FIELD_Y + 1, LIST_W - 2, FIELD_H - 2, 5);
    field();
    list();
    out_fill(C_LINE, LIST_X, LINE_Y, LIST_W, 1);
    foot();
    out_flush();
}

/* move: the choice to I (taken round the list and the foot); two items drawn again, or the list when it scrolls. */
static void move(int i)
{
    int before = chosen, total = count + 2;

    chosen = (i % total + total) % total;
    if (chosen == before)
        return;
    out_begin(&menu_win);
    if (chosen < count && (chosen < top || chosen >= top + ROWS)) {
        top = chosen < top ? chosen : chosen - ROWS + 1;
        list();
        if (before >= count)
            item(before);
    } else {
        item(before);
        item(chosen);
    }
    out_flush();
}

/* typed: the field changed: the list chosen again and drawn with it. */
static void typed(void)
{
    choose();
    out_begin(&menu_win);
    field();
    list();
    foot();
    out_flush();
}

/* take: choice I is taken. */
static void take(int i)
{
    if (i < count) {
        app_start(&apps[shown[i]]);
        menu_hide();
    } else if (i == count) {
        menu_hide();
        desk_logoff();
    } else {
        menu_hide();
        desk_shutdown();
    }
}

/* under: the choice under the pointer at (X, Y), or -1. */
static int under(int x, int y)
{
    if (x < LIST_X || x >= LIST_X + LIST_W)
        return -1;
    if (y >= LIST_Y && y < LIST_Y + ROWS * ROW_H && top + (y - LIST_Y) / ROW_H < count)
        return top + (y - LIST_Y) / ROW_H;
    if (y >= FOOT_Y && y < FOOT_Y + ROW_H)
        return count + (x >= LIST_X + LIST_W - FOOT_W);
    return -1;
}

static void key(void)
{
    int c = WIN_KEY_CHAR(menu_win.event), code = WIN_KEY_CODE(menu_win.event);

    switch (code) {
    case KEY_ENTER:
        take(chosen);
        return;
    case KEY_ESC:
        menu_hide();
        return;
    case KEY_UP:
        move(chosen - 1);
        return;
    case KEY_DOWN:
        move(chosen + 1);
        return;
    case KEY_PGUP:
        move(chosen > ROWS ? chosen - ROWS : 0);
        return;
    case KEY_PGDN:
        move(chosen + ROWS < count ? chosen + ROWS : count ? count - 1 : 0);
        return;
    case KEY_HOME:
        move(0);
        return;
    case KEY_END:
        move(count ? count - 1 : 0);
        return;
    case KEY_TAB:
        move(chosen < count ? count : 0);
        return;
    case KEY_BACKSPACE:
        if (length)
            filter[--length] = 0;
        typed();
        return;
    }
    if (c == KEY_CTRL_U) {
        length = 0;
        filter[0] = 0;
        typed();
    } else if (c >= ' ' && c < 127 && length < FILTER_MAX) {
        filter[length++] = (char)c;
        filter[length] = 0;
        typed();
    }
}

void menu_show(void)
{
    if (menu_open)
        return;
    apps_load();
    if (win_open_kind(&menu_win, "menu", "desk", WIN_KIND_POPUP) < 0)
        return;
    win_place(&menu_win, MENU_X, MENU_Y, MENU_W, MENU_H);
    menu_open = 1;
    length = 0;
    filter[0] = 0;
    pressed = 0;
    choose();
    bar_launcher();
}

void menu_hide(void)
{
    if (!menu_open)
        return;
    out_begin(&menu_win);               /* (nothing of the menu's left in the batch) */
    out_flush();
    win_close(&menu_win);
    menu_open = 0;
    bar_launcher();
}

void menu_event(void)
{
    int i;
    unsigned buttons;

    if (win_next_event(&menu_win) < 0)
        return;
    switch (menu_win.event.type) {
    case WIN_EV_EXPOSE:
        if (menu_win.w == MENU_W && menu_win.h == MENU_H)  /* (not at the first place, before it is moved) */
            draw();
        break;
    case WIN_EV_KEY:
        key();
        break;
    case WIN_EV_POINTER:
        buttons = menu_win.event.c;
        i = under(menu_win.event.a, menu_win.event.b);
        if (i >= 0 && i != chosen)
            move(i);
        if (i >= 0 && (buttons & WIN_BUTTON_LEFT) && !(pressed & WIN_BUTTON_LEFT))
            take(i);
        else
            pressed = buttons;
        break;
    case WIN_EV_DISMISS:
    case WIN_EV_CLOSE:
        menu_hide();
        break;
    }
}
