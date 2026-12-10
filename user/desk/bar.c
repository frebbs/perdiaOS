/* user/desk/bar.c: the floating taskbar: the launcher button, a button for each window, the date and the clock.
 *
 * Job: the desktop session's taskbar (PLAN.md, "the desktop's look is dark and modern"): a DOCK window (docs/WINDOWS.md,
 * "The desktop's protocol") placed as a rounded bar BAR_H pixels tall, BAR_GAP above the screen's bottom edge and
 * BAR_X from its sides; the window server keeps normal windows off its strip and never covers it. The server clears
 * a dock's inside to the wallpaper, so the corners outside the bar's rounding show it.
 *
 *   | (logo) | [icon Title] [icon Title...] [icon]          |   Mon 7 Dec  10:15 |
 *     LAUNCH    MID_X: one button a window, as wide as fit     TRAY_X: the tray
 *
 * The LAUNCHER button (the "perdia16" logo) opens the launcher menu (menu.c), and shows a pill while it is open. The
 * MIDDLE has a button for each window of the server's list (win_list_t: 12 at most), in the order they were opened:
 * the icon of the application whose command runs it (its manifest's, apps.c; "app16" when none), its title cut with
 * dots. The focused window's button is a pill in the line colour with the accent under it; a minimised one's title is
 * dimmed; the others have a small mark under them. Buttons share the middle's width, at most BUTTON_MOST each; below
 * BUTTON_TEXT_LEAST they show the icon alone. A click focuses and raises a window (WIN_ACT_FOCUS, which shows a
 * minimised one again too) and minimises the focused one (WIN_ACT_MINIMISE). The TRAY has the date and the time of the zone (clock.c), drawn again
 * when the minute changes: the window's timer is set for the seconds left in the minute each time.
 *
 * Speed (the PS/2 copies each request twice): the bar is drawn whole only at an expose; a change of the list draws
 * the middle again when the buttons moved (a window opened or closed), and else only the buttons whose title or
 * state changed (a focus moving draws two); the clock draws the tray alone.
 */
#include "desk.h"

#define BAR_X 8
#define BAR_H 32
#define BAR_GAP 4
#define BAR_Y (SCREEN_H - BAR_GAP - BAR_H)
#define BAR_W (SCREEN_W - 2 * BAR_X)
#define BAR_R 12                        /* the bar's rounding */
#define LAUNCH_W 40                     /* the launcher button's part, from the bar's left end */
#define LAUNCH_ICON_X 16
#define ROW_Y 8                         /* an icon's and a text's top: (BAR_H - 16) / 2 */
#define MID_X 48
#define TRAY_W 144                      /* "Wed 30 Sep  10:15" is 17 characters */
#define TRAY_X (BAR_W - 16 - TRAY_W)
#define MID_W (TRAY_X - 8 - MID_X)
#define BUTTON_MOST 152
#define BUTTON_TEXT_LEAST 64
#define TIMER_EXTRA 20                  /* jiffies after the minute's turn, so that the clock has turned */

win_t bar_win;
static win_list_t list;                 /* the list as the server last gave it */
static win_list_t drawn;                /* the list the buttons show */
static int button_w;
static unsigned pressed;                /* the buttons held at the last pointer event */

static int width_for(int count)
{
    int w;

    if (count == 0)
        return BUTTON_MOST;
    w = MID_W / count & ~7;             /* (a multiple of 8, so the icons and texts are on whole bytes) */
    return w > BUTTON_MOST ? BUTTON_MOST : w;
}

/* button: draw window I's button (from DRAWN), over what was there. */
static void button(int i)
{
    win_entry_t *e = WIN_ENTRY(&drawn, i);
    int x = MID_X + i * button_w;
    int focused = e->flags & WIN_ENTRY_FOCUSED, back = focused ? C_LINE : C_SURFACE;
    char icon[ICON_NAME_SIZE];
    const app_t *app = apps_loaded ? app_for_program((char *)e->class) : 0;

    out_fill(C_SURFACE, x, 2, button_w, BAR_H - 4);
    if (focused) {
        out_round(C_LINE, x + 2, 4, button_w - 4, BAR_H - 8, 6);
        out_fill(C_ACCENT, x + button_w / 2 - 6, BAR_H - 6, 12, 2);
    } else if (!(e->flags & WIN_ENTRY_MINIMISED)) {
        out_fill(C_LINE, x + button_w / 2 - 2, BAR_H - 6, 4, 2);
    }
    app_small_icon(app, icon);
    if (button_w < BUTTON_TEXT_LEAST) {
        out_icon_small(x + ((button_w - ICON_SMALL) / 2 & ~7), ROW_Y, icon);
        return;
    }
    out_text(e->flags & WIN_ENTRY_MINIMISED ? C_LINE : focused ? C_BRIGHT : C_TEXT, back, x + 32, ROW_Y,
             (char *)e->title, (button_w - 40) / 8);
    out_icon_small(x + 8, ROW_Y, icon);
}

/* middle: every button again, the middle cleared first. */
static void middle(void)
{
    int i;

    out_fill(C_SURFACE, MID_X, 2, MID_W, BAR_H - 4);
    button_w = width_for(drawn.count);
    for (i = 0; i < drawn.count; i++)
        button(i);
}

/* tray: the date and the time, at the bar's right end; the timer set for the next minute. */
static void tray(void)
{
    char date[12], time_text[6];
    int left = clock_text(date, time_text);
    int x = BAR_W - 16 - (strlen(date) + 2 + 5) * 8;

    out_fill(C_SURFACE, TRAY_X, 2, TRAY_W, BAR_H - 4);
    out_text(C_TEXT, C_SURFACE, x, ROW_Y, date, 12);
    out_text(C_BRIGHT, C_SURFACE, BAR_W - 16 - 40, ROW_Y, time_text, 5);
    win_timer(&bar_win, left * 100 + TIMER_EXTRA);
}

void bar_launcher(void)
{
    out_begin(&bar_win);
    out_fill(C_SURFACE, 8, 4, 32, BAR_H - 8);   /* (inside the bar's rounding) */
    if (menu_open)
        out_round(C_LINE, 8, 4, 32, BAR_H - 8, 8);
    out_icon_small(LAUNCH_ICON_X, ROW_Y, "perdia16");
    out_flush();
}

/* draw: the whole bar: its rounded shape (a line-coloured one, and the surface one pixel inside it), then its parts. */
static void draw(void)
{
    out_begin(&bar_win);
    out_round(C_LINE, 0, 0, BAR_W, BAR_H, BAR_R);
    out_round(C_SURFACE, 1, 1, BAR_W - 2, BAR_H - 2, BAR_R - 1);
    middle();
    tray();
    out_flush();
    bar_launcher();
}

void bar_list_changed(void)
{
    int i, moved;
    win_entry_t *a, *b;

    if (win_list(&bar_win, &list) < 0)
        return;
    moved = list.count != drawn.count || width_for(list.count) != button_w;
    for (i = 0; !moved && i < list.count; i++)
        moved = WIN_ENTRY(&list, i)->serial != WIN_ENTRY(&drawn, i)->serial;
    out_begin(&bar_win);
    if (moved) {
        drawn = list;
        middle();
    } else {
        for (i = 0; i < list.count; i++) {
            a = WIN_ENTRY(&list, i);
            b = WIN_ENTRY(&drawn, i);
            if (a->flags != b->flags || strcmp((char *)a->title, (char *)b->title) != 0) {
                memcpy(b, a, win_entry_t_size);
                button(i);
            }
        }
    }
    out_flush();
}

/* the icons of the buttons once the manifests are read (desk.c): the middle again. */
void bar_icons(void)
{
    out_begin(&bar_win);
    middle();
    out_flush();
}

/* click: the left button pressed at X of the bar. */
static void click(int x)
{
    int i;
    win_entry_t *e;

    if (x < LAUNCH_W) {
        if (menu_open)
            menu_hide();
        else
            menu_show();
        return;
    }
    if (x < MID_X || button_w == 0)
        return;
    i = (x - MID_X) / button_w;
    if (i >= drawn.count)
        return;
    e = WIN_ENTRY(&drawn, i);
    if (e->flags & WIN_ENTRY_FOCUSED)
        win_act(&bar_win, WIN_ACT_MINIMISE, e->serial);
    else                                /* (focus shows a minimised one again; restore would not focus it) */
        win_act(&bar_win, WIN_ACT_FOCUS, e->serial);
}

void bar_start(void)
{
    win_place(&bar_win, BAR_X, BAR_Y, BAR_W, BAR_H);
    if (win_list(&bar_win, &list) == 0)
        drawn = list;
}

void bar_event(void)
{
    unsigned buttons;

    if (win_next_event(&bar_win) < 0)
        return;
    switch (bar_win.event.type) {
    case WIN_EV_EXPOSE:
        draw();
        break;
    case WIN_EV_TIMER:
        out_begin(&bar_win);
        tray();
        out_flush();
        break;
    case WIN_EV_LIST:
        bar_list_changed();
        break;
    case WIN_EV_MENU:                   /* (Alt+Space: sent to the desktop's window too, which passes it by) */
        if (menu_open)
            menu_hide();
        else
            menu_show();
        break;
    case WIN_EV_POINTER:
        buttons = bar_win.event.c;
        if ((buttons & WIN_BUTTON_LEFT) && !(pressed & WIN_BUTTON_LEFT))
            click(bar_win.event.a);
        pressed = buttons;
        break;
    case WIN_EV_CLOSE:
        _exit(0);                       /* the session is over */
    }
}
