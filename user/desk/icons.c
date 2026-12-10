/* user/desk/icons.c: the desktop's icons: a column of large icons with their labels, read from /etc/desktop.
 *
 * Job: the icons on the desktop (PLAN.md, "the desktop's look is dark and modern"), in the DESKTOP window: the whole
 * screen, below every other window, whose inside the window server clears to the wallpaper (docs/WINDOWS.md, "The
 * desktop's protocol"), so the desk draws only the icons. /etc/desktop (desktop(5)) says which, a line each:
 *       Terminal, terminal, sh
 * the label, the icon's name (/usr/share/icons/NAME.icn, 32 x 32: docs/ICONS.md) and the command, the window server
 * starting it in a window of its own as the launcher's do (with the rule of the manifest whose command it is, so a
 * game opens floating at its size). An icon whose program is in neither /bin nor /apps/bin is left out (the games
 * when the applications disk is not in drive B:), and a label already shown is passed by: a later line with the
 * same label is so the one taken when the first one's program is missing ("Editor" is notes, or edit in a terminal).
 *
 * The icons stand in columns from the top left, CELL_W x CELL_H a cell, as many rows as fit above the taskbar. A
 * label is a small dark pill under its icon (text cannot be drawn on the wallpaper without a background of its
 * own: a request's text paints its cells); the chosen icon's pill is in the accent. One click chooses an icon, a
 * second within DOUBLE_MS opens it; Enter opens the chosen one, the arrows move the choice (when the desktop has the
 * keyboard, after a click on it).
 *
 * Speed: an expose draws only the icons whose cell it touches (a window moved off a part of the desktop), the
 * server draws a large icon from its own copy, and a change of choice draws the two pills again.
 */
#include "desk.h"

#define ICONS_MAX 12
#define LABEL_SIZE 16
#define COMMAND_SIZE 64
#define LABEL_SHOWN 9                   /* the characters of a label shown under its icon */
#define CELL_W 80
#define CELL_H 64
#define CELL_GAP 8                      /* between two columns */
#define FIRST_X 8
#define FIRST_Y 16
#define WORK_BOTTOM (SCREEN_H - 40)     /* the work area's bottom: above the taskbar's strip */
#define PER_COLUMN ((WORK_BOTTOM - FIRST_Y) / CELL_H)
#define LABEL_Y 38
#define DOUBLE_MS 500                   /* two clicks within this are a double click (as libui's and solitaire's) */
#define FILE_SIZE 1024

typedef struct desk_icon_t {
    char label[LABEL_SIZE];
    char icon[ICON_NAME_SIZE];
    char command[COMMAND_SIZE];
} desk_icon_t;

win_t desk_win;
static desk_icon_t icons[ICONS_MAX];
static int count;
static int chosen = -1;
static int last_click = -1;
static unsigned long last_ms;
static unsigned pressed;

static int cell_x(int i)
{
    return FIRST_X + i / PER_COLUMN * (CELL_W + CELL_GAP);
}

static int cell_y(int i)
{
    return FIRST_Y + i % PER_COLUMN * CELL_H;
}

/* label: icon I's label in its pill, the accent's when it is the chosen one. */
static void label(int i)
{
    int n = strlen(icons[i].label), on = i == chosen;
    int x, y = cell_y(i) + LABEL_Y;

    if (n > LABEL_SHOWN)
        n = LABEL_SHOWN;
    x = cell_x(i) + ((CELL_W - n * 8) / 2 & ~7);
    out_round(on ? C_ACCENT : C_SURFACE, x - 4, y - 1, n * 8 + 8, 18, 6);
    out_text(on ? C_SURFACE : C_BRIGHT, on ? C_ACCENT : C_SURFACE, x, y, icons[i].label, LABEL_SHOWN);
}

/* draw: the icons whose cells meet the rectangle (X, Y, W, H) of the screen. */
static void draw(int x, int y, int w, int h)
{
    int i, cx, cy;

    out_begin(&desk_win);
    for (i = 0; i < count; i++) {
        cx = cell_x(i);
        cy = cell_y(i);
        if (cx >= x + w || cx + CELL_W <= x || cy >= y + h || cy + CELL_H <= y)
            continue;
        out_icon(cx + (CELL_W - ICON_LARGE) / 2, cy, icons[i].icon);
        label(i);
    }
    out_flush();
}

/* choose: the choice to icon I (-1: none), its pill and the one before drawn again. */
static void choose(int i)
{
    int before = chosen;

    if (i == chosen)
        return;
    chosen = i;
    out_begin(&desk_win);
    if (before >= 0)
        label(before);
    if (i >= 0)
        label(i);
    out_flush();
}

/* start: open icon I: the manifest's rule when its command is a manifest's, else the command alone. */
static void start(int i)
{
    int a;

    apps_load();
    for (a = 0; a < app_count; a++)
        if (strcmp(apps[a].exec, icons[i].command) == 0) {
            app_start(&apps[a]);
            return;
        }
    desk_spawn(icons[i].command);
}

/* at: the icon whose cell holds (X, Y), or -1. */
static int at(int x, int y)
{
    int i;

    for (i = 0; i < count; i++)
        if (x >= cell_x(i) && x < cell_x(i) + CELL_W && y >= cell_y(i) && y < cell_y(i) + CELL_H)
            return i;
    return -1;
}

/* field: the next comma-separated field of *P (blanks round it taken off) into TO of SIZE bytes; 0 when it is
 * empty or too long. The last field takes the rest of the line, commas and all. */
static int field(char **p, char *to, int size, int last)
{
    char *s = *p, *e;

    while (*s == ' ' || *s == '\t')
        s++;
    for (e = s; *e && (last || *e != ','); e++)
        ;
    *p = *e ? e + 1 : e;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
        e--;
    if (e == s || e - s >= size)
        return 0;
    memcpy(to, s, e - s);
    to[e - s] = 0;
    return 1;
}

/* load: the icons of /etc/desktop whose programs are there, each label once. */
static void load(void)
{
    static char text[FILE_SIZE + 1];
    char *line, *next, *p;
    int fd, n, i;

    fd = open("/etc/desktop", O_RDONLY, 0);
    if (fd < 0)
        return;
    n = read(fd, text, FILE_SIZE);
    close(fd);
    if (n <= 0)
        return;
    text[n] = 0;
    for (line = text; *line && count < ICONS_MAX; line = next) {
        for (next = line; *next && *next != '\n'; next++)
            ;
        if (*next)
            *next++ = 0;
        for (p = line; *p == ' ' || *p == '\t'; p++)
            ;
        if (*p == '#' || *p == 0)
            continue;
        if (!field(&p, icons[count].label, LABEL_SIZE, 0) || !field(&p, icons[count].icon, ICON_NAME_SIZE, 0)
            || !field(&p, icons[count].command, COMMAND_SIZE, 1) || !program_found(icons[count].command))
            continue;
        for (i = 0; i < count && strcmp(icons[i].label, icons[count].label) != 0; i++)
            ;
        if (i == count)
            count++;
    }
}

void icons_start(void)
{
    load();
}

static void key(void)
{
    switch (WIN_KEY_CODE(desk_win.event)) {
    case KEY_ENTER:
        if (chosen >= 0)
            start(chosen);
        break;
    case KEY_UP:
        if (chosen > 0)
            choose(chosen - 1);
        break;
    case KEY_DOWN:
        if (chosen + 1 < count)
            choose(chosen + 1);
        break;
    case KEY_LEFT:
        if (chosen >= PER_COLUMN)
            choose(chosen - PER_COLUMN);
        break;
    case KEY_RIGHT:
        if (chosen + PER_COLUMN < count)
            choose(chosen + PER_COLUMN);
        break;
    }
}

/* click: the left button pressed at (X, Y): the icon there chosen, or opened when it is the second click. */
static void click(int x, int y)
{
    int i = at(x, y);
    unsigned long now = desk_ms();

    if (i >= 0 && i == last_click && now - last_ms < DOUBLE_MS) {
        last_click = -1;
        start(i);
        return;
    }
    last_click = i;
    last_ms = now;
    choose(i);
}

void icons_event(void)
{
    unsigned buttons;

    if (win_next_event(&desk_win) < 0)
        return;
    switch (desk_win.event.type) {
    case WIN_EV_EXPOSE:
        draw(desk_win.ex, desk_win.ey, desk_win.ew, desk_win.eh);
        break;
    case WIN_EV_KEY:
        key();
        break;
    case WIN_EV_POINTER:
        buttons = desk_win.event.c;
        if ((buttons & WIN_BUTTON_LEFT) && !(pressed & WIN_BUTTON_LEFT))
            click(desk_win.event.a, desk_win.event.b);
        pressed = buttons;
        break;
    case WIN_EV_CLOSE:
        _exit(0);
    }
}
