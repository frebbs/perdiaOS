/* user/desk/desk.h: what the files of /bin/desk share: its windows, its requests, the applications, the clock.
 *
 * /bin/desk (user/bin/desk.c and the files here) is the desktop session's taskbar, launcher menu and desktop icons
 * (docs/GUI.md, "The desktop session"). Each part is a file of its own: bar.c the taskbar (a DOCK window), menu.c the
 * launcher menu (a POPUP), icons.c the desktop's icons (the DESKTOP window), apps.c the applications' manifests and
 * the small icons' pictures, clock.c the time of day in the zone of /etc/TZ, out.c the drawing requests.
 *
 * The screen is 640 x 480 (mode 12h). The colours are the theme's by role (docs/GUI.md, "Themes"): surfaces 0, lines
 * and dimmed text 8, text 7, bright text 15, the accent 14 with text in 0 on it.
 */
#ifndef DESK_H
#define DESK_H

#include <sys.h>
#include <string.h>
#include <win.h>

#define SCREEN_W 640
#define SCREEN_H 480

#define C_SURFACE 0
#define C_TEXT 7
#define C_LINE 8
#define C_ACCENT 14
#define C_BRIGHT 15

#define ICON_SMALL 16                   /* a NAME16 icon's side (docs/ICONS.md) */
#define ICON_LARGE 32                   /* a NAME icon's side */
#define ICON_NAME_SIZE 12               /* an icon's name, its zero included ("terminal16" is 10 characters) */

/* The keyboard driver's key codes (kernel/drivers/kbd.inc), in WIN_KEY_CODE of a key event. */
#define KEY_ESC 0x01
#define KEY_BACKSPACE 0x0E
#define KEY_TAB 0x0F
#define KEY_ENTER 0x1C
#define KEY_HOME 0x47
#define KEY_UP 0x48
#define KEY_PGUP 0x49
#define KEY_LEFT 0x4B
#define KEY_RIGHT 0x4D
#define KEY_END 0x4F
#define KEY_DOWN 0x50
#define KEY_PGDN 0x51

/* desk.c: the windows and what starts programs. */
extern win_t bar_win;                   /* the taskbar: a DOCK */
extern win_t desk_win;                  /* the desktop's icons: the DESKTOP window */
extern win_t menu_win;                  /* the launcher menu, a POPUP, while menu_open */
extern int menu_open;
int desk_spawn(const char *command);    /* the window server starts COMMAND in a window of its own; 0 or -errno */
void desk_logoff(void);                 /* the session ends: the login screen comes back */
void desk_shutdown(void);               /* the disks written, the console shown, the machine halted */
unsigned long desk_ms(void);            /* milliseconds since the start, for double clicks */

/* out.c: drawing requests, gathered and written to one window in one write (out_flush). */
void out_begin(win_t *w);               /* the requests that follow are W's (a batch for another is sent first) */
void out_flush(void);
void out_fill(int colour, int x, int y, int w, int h);
void out_round(int colour, int x, int y, int w, int h, int r);  /* a filled rectangle with corners of radius R */
void out_text(int fg, int bg, int x, int y, const char *s, int most);  /* cut to MOST characters, "..." at its end */
void out_icon(int x, int y, const char *name);          /* a 32 x 32 icon of /usr/share/icons, by its name */
void out_icon_small(int x, int y, const char *name);    /* a 16 x 16 one (NAME16), its picture kept here */
void out_invalidate(int x, int y, int w, int h);        /* cleared by the server, then an expose for it */

/* apps.c: the applications of /usr/share/apps and /apps/share/apps (docs/APPLICATIONS.md, "Manifests"). */
#define APPS_MAX 32
#define APP_NAME_SIZE 24
#define APP_EXEC_SIZE 64
typedef struct app_t {
    char name[APP_NAME_SIZE];
    char exec[APP_EXEC_SIZE];
    char icon[ICON_NAME_SIZE];          /* "terminal": its small picture is terminal16; empty: app */
    unsigned char workspace;            /* 1-9, 0: none */
    unsigned char floating;
    unsigned w, h;                      /* "size = WxH": 0 when none */
} app_t;
extern app_t apps[APPS_MAX];
extern int app_count;                   /* sorted by name, case ignored */
extern int apps_loaded;
void apps_load(void);                   /* read the manifests (once: later calls do nothing) */
int app_start(const app_t *app);        /* its spawn request, with its manifest's rule */
const app_t *app_for_program(const char *program);      /* the application whose command runs PROGRAM, or 0 */
const char *app_small_icon(const app_t *app, char *name);       /* its NAME16 in NAME (ICON_NAME_SIZE bytes) */
int program_found(const char *command); /* 1 when the command's program is in /bin or /apps/bin (or its path) */
int command_program(const char *command, char *program, int size);     /* its program's bare name; 0: none */
int text_has(const char *text, const char *part);       /* PART in TEXT, case ignored */
int text_compare(const char *a, const char *b);         /* as strcmp, case ignored */

/* bar.c: the taskbar. */
void bar_start(void);                   /* placed, its list read, its clock's timer set */
void bar_event(void);
void bar_list_changed(void);            /* read the list again and draw the buttons that changed */
void bar_launcher(void);                /* the launcher button drawn again (the menu opened or closed) */
void bar_icons(void);                   /* the buttons again, with their applications' icons (the manifests read) */

/* menu.c: the launcher menu. */
void menu_show(void);
void menu_hide(void);
void menu_event(void);

/* icons.c: the desktop's icons, from /etc/desktop. */
void icons_start(void);
void icons_event(void);

/* clock.c: the time on the wall. */
void clock_load(void);                  /* read /etc/TZ */
int clock_text(char *date, char *time); /* "Mon 7 Dec", "10:15"; gives the seconds left in this minute */

#endif
