/* user/include/win.h: the window library, /lib/libwin.so, and the window device's language, called from C.
 *
 * A graphical program has a WINDOW through /dev/win (docs/WINDOWS.md): it sends DRAWING REQUESTS (records written to
 * the window's descriptor) and reads EVENTS (an expose, a key, the pointer...). /lib/libwin.so (user/libwin, written in
 * assembly) gives the window and its event loop: win_open, win_next_event, win_close and the rest below, each
 * keeping its state in a win_t the program provides (a library has no variables of its own). The drawing itself is
 * libgfx's (gfx.h). The desktop session's part of the protocol is here too: windows of a KIND (the desk's taskbar,
 * its desktop, its menu), the LIST of windows, ACTING on one of them, PLACING one's own, ICONS (docs/WINDOWS.md,
 * "The desktop's protocol").
 *
 * The constants and the records (WIN_EV_*, WIN_REQ_*, WIN_KIND_*, win_event_t, win_req_t, win_list_t ...) are the
 * kernel's own: kernel/syscall/win_format.inc made into build/include/perdia_win.h by tools/inc2h.py, so they cannot
 * drift. Each routine is a "#pragma aux" far call through its import pointer, as libc_so.h's are (docs/C.md): its
 * registers are libwin's (user/libwin/win.inc, desk.inc). libwin reports an error in CF with the errno in AX; the
 * pragmas turn that into C's way: every routine here gives 0, or -errno ("sbb dx, dx" is -1 after an error, 0 after
 * none; "and ax, dx" keeps the errno or makes 0; "neg ax" gives -errno).
 *
 * The usual loop:
 *     win_t w;
 *     if (win_open(&w, "Title", "class") < 0) return 1;
 *     for (;;) {
 *         if (win_next_event(&w) < 0) continue;        (EINTR: a signal came first)
 *         switch (w.event.type) {
 *         case WIN_EV_EXPOSE: draw w.ex, w.ey, w.ew, w.eh (or all of w.w x w.h); break;
 *         case WIN_EV_KEY: the character is w.event.a & 0xFF, the key's code w.event.a >> 8; break;
 *         case WIN_EV_CLOSE: win_close(&w); return 0;
 *         }
 *     }
 */
#ifndef WIN_H
#define WIN_H

#include "libc_so.h"
#include "perdia_win.h"

/* win_t: a program's window, as libwin keeps it (user/libwin/exports.inc's win_t: 22 bytes). */
#pragma pack(push, 1)
typedef struct win_t {
    unsigned short fd;                  /* the descriptor of /dev/win */
    unsigned short w, h;                /* the inside's size, from the last WIN_EV_RESIZE */
    win_event_t event;                  /* the last event read */
    short ex, ey;                       /* the part the last WIN_EV_EXPOSE names (the whole inside: 0, 0, w, h) */
    unsigned short ew, eh;
} win_t;
#pragma pack(pop)
typedef char win_t_is_22_bytes[sizeof(win_t) == 22 ? 1 : -1];

/* The list's entries, one after the other in win_list_t.entries. */
#define WIN_ENTRY(list, i) ((win_entry_t *)((list)->entries + (i) * win_entry_t_size))

/* A key event's character and key code (the keyboard driver's, kernel/drivers/kbd.inc). */
#define WIN_KEY_CHAR(event) ((event).a & 0xFF)
#define WIN_KEY_CODE(event) (((unsigned)(event).a >> 8) & 0xFF)

/* The error's pragma tail: 0, or -errno (the file's header). */
#define WIN_RESULT "sbb dx, dx" "and ax, dx" "neg ax"

/* win_open: open a window, TITLE (shown in its title bar and the bar) and CLASS (what a windowrule matches). Its
 * first events are a resize and an expose. Gives 0, or -errno (-ENODEV: no window server). */
extern libc_entry_t import_win_open;
int win_open(win_t *w, const char *title, const char *wclass);
#pragma aux win_open = "call dword ptr import_win_open" WIN_RESULT parm [bx] [si] [di] value [ax] modify exact [ax dx];

/* win_open_kind: open a window of a KIND (WIN_KIND_DESKTOP, _DOCK, _POPUP: the desktop session's; WIN_KIND_NORMAL
 * is win_open's). The tiling session opens every kind as a normal window. */
extern libc_entry_t import_win_open_kind;
int win_open_kind(win_t *w, const char *title, const char *wclass, int kind);
#pragma aux win_open_kind = "call dword ptr import_win_open_kind" WIN_RESULT parm [bx] [si] [di] [ax] value [ax] \
    modify exact [ax dx];

/* win_close: close the window and its descriptor. */
extern libc_entry_t import_win_close;
int win_close(win_t *w);
#pragma aux win_close = "call dword ptr import_win_close" WIN_RESULT parm [bx] value [ax] modify exact [ax dx];

/* win_timer: a WIN_EV_TIMER event every JIFFIES (100 a second); 0: none. */
extern libc_entry_t import_win_timer;
int win_timer(win_t *w, unsigned jiffies);
#pragma aux win_timer = "call dword ptr import_win_timer" WIN_RESULT parm [bx] [cx] value [ax] modify exact [ax dx];

/* win_next_event: wait for the next event, into W->event (W->w, W->h and the exposed part kept up to date). When
 * the window is gone the event is WIN_EV_CLOSE. Gives 0, or -errno (-EINTR: a signal came first). */
extern libc_entry_t import_win_next_event;
int win_next_event(win_t *w);
#pragma aux win_next_event = "call dword ptr import_win_next_event" WIN_RESULT parm [bx] value [ax] \
    modify exact [ax cx dx];

/* win_invalidate: the rectangle X, Y, WIDTH x HEIGHT of the inside is to be drawn again: an expose naming it follows. */
extern libc_entry_t import_win_invalidate;
int win_invalidate(win_t *w, int x, int y, int width, int height);
#pragma aux win_invalidate = "call dword ptr import_win_invalidate" WIN_RESULT parm [bx] [cx] [dx] [si] [di] \
    value [ax] modify exact [ax dx];

/* win_theme: the theme's sixteen colours, WIN_THEME_SIZE (48) bytes: red, green and blue of each, 0-63. */
extern libc_entry_t import_win_theme;
int win_theme(win_t *w, unsigned char *colours);
#pragma aux win_theme = "call dword ptr import_win_theme" WIN_RESULT parm [bx] [di] value [ax] modify exact [ax dx];

/* win_list: the list of the session's windows (win_list_t; read it again at each WIN_EV_LIST). */
extern libc_entry_t import_win_list;
int win_list(win_t *w, win_list_t *list);
#pragma aux win_list = "call dword ptr import_win_list" WIN_RESULT parm [bx] [di] value [ax] modify exact [ax dx];

/* win_act: ACTION (WIN_ACT_FOCUS, _MINIMISE, _RESTORE, _MAXIMISE, _CLOSE; WIN_ACT_LOGOFF ends the session) on the
 * window whose serial is SERIAL (win_entry_t.serial). Nothing comes back: the list changes. */
extern libc_entry_t import_win_act;
int win_act(win_t *w, int action, unsigned serial);
#pragma aux win_act = "call dword ptr import_win_act" WIN_RESULT parm [bx] [ax] [cx] value [ax] modify exact [ax dx];

/* win_place: put the caller's window at X, Y, WIDTH x HEIGHT on the screen, its border included (a dock, a popup, a
 * floating window; x and the width are made multiples of 8). */
extern libc_entry_t import_win_place;
int win_place(win_t *w, int x, int y, int width, int height);
#pragma aux win_place = "call dword ptr import_win_place" WIN_RESULT parm [bx] [cx] [dx] [si] [di] value [ax] \
    modify exact [ax dx];

/* win_icon: draw the icon NAME of /usr/share/icons ("folder", "folder16": docs/ICONS.md) with its mask at X (a
 * multiple of 8), Y of the inside. */
extern libc_entry_t import_win_icon;
int win_icon(win_t *w, int x, int y, const char *name);
#pragma aux win_icon = "call dword ptr import_win_icon" WIN_RESULT parm [bx] [cx] [dx] [si] value [ax] \
    modify exact [ax dx];

/* win_icon_data: draw a PIC1 picture the program holds, one that fits a request (16 x 16: 166 bytes). */
extern libc_entry_t import_win_icon_data;
int win_icon_data(win_t *w, int x, int y, const void *picture);
#pragma aux win_icon_data = "call dword ptr import_win_icon_data" WIN_RESULT parm [bx] [cx] [dx] [si] value [ax] \
    modify exact [ax dx];

#endif
