/* user/bin/desktest.c: /bin/desktest, the tests' stand-in for /bin/desk: it speaks the desktop session's protocol.
 *
 * Job: let the short check drive the window server's half of the desktop session (docs/WINDOWS.md, "The desktop's
 * protocol") before /bin/desk exists, and use every routine of the C binding of libwin (user/include/win.h) on the
 * way. It is on the tests' floppy only (CMakeLists.txt, PERDIA_TEST_PROGRAMS). Run in a terminal window of the desktop
 * session (the console's serial line cannot be polled: its keys are read when a program reads), it opens a DOCK (a
 * bar 32 pixels tall at the bottom: win_open_kind, win_place), fills it in the line colour and prints, in its
 * terminal:
 *   desktest: ready                    once its dock is open (and the list, as it is then)
 *   desktest: list N                   at each WIN_EV_LIST, then a line a window:
 *   desktest: I SERIAL FLAGS TITLE     its place in the list, its serial, its flags (win_entry_t) in hex, its title
 *   desktest: menu                     at WIN_EV_MENU (Alt+Space)
 *   desktest: dismissed                at its popup's WIN_EV_DISMISS (it closes the popup)
 * and reads lines from standard input, waiting in poll for both:
 *   l          print the list (win_list)
 *   a I N      action N (WIN_ACT_*) on the list's entry I (win_act)
 *   p          open a popup (win_open_kind) over the dock's left end, filled in the accent
 *   i          draw icons in the dock: "terminal16" by its name (win_icon) and folder16's picture, read from its
 *              file here (win_icon_data)
 *   d          open a DESKTOP window: the wallpaper under it, the icon "folder" drawn on it at each expose
 *   q          close the windows and end
 */
#include <sys.h>
#include <stdio.h>
#include <win.h>

#define DOCK_X 8
#define DOCK_Y 444
#define DOCK_W 624
#define DOCK_H 32
#define POPUP_X 8
#define POPUP_Y 220
#define POPUP_W 160
#define POPUP_H 200
#define LINE 80
#define PICTURE 166                     /* a 16 x 16 icon's bytes */

static win_t dock;
static win_t popup;
static int popup_open;
static win_t desk;
static int desk_open;
static win_list_t list;
static unsigned char picture[PICTURE];

/* fill: fill W's inside with COLOUR (a request record written at once). */
static void fill(win_t *w, int colour)
{
    win_req_t r;

    r.op = WIN_REQ_FILL;
    r.size = sizeof r;
    r.colour = (unsigned char)colour;
    r.colour2 = 0;
    r.x = 0;
    r.y = 0;
    r.w = w->w;
    r.h = w->h;
    write(w->fd, &r, sizeof r);
}

/* show_list: read the list of windows and print it. */
static void show_list(void)
{
    int i;
    win_entry_t *e;

    if (win_list(&dock, &list) < 0) {
        printf("desktest: no list\n");
        return;
    }
    printf("desktest: list %u\n", list.count);
    for (i = 0; i < list.count; i++) {
        e = WIN_ENTRY(&list, i);
        printf("desktest: %d %u %x %s\n", i, e->serial, e->flags, (char *)e->title);
    }
}

/* number: the decimal number at *P, which is moved past it and the spaces after it. */
static int number(char **p)
{
    int n = 0;

    while (**p == ' ')
        (*p)++;
    while (**p >= '0' && **p <= '9')
        n = n * 10 + *(*p)++ - '0';
    return n;
}

/* icons: draw the two icons in the dock, one by its name, one from its picture. */
static void icons(void)
{
    int fd;

    win_icon(&dock, 16, 8, "terminal16");
    fd = open("/usr/share/icons/folder16.icn", O_RDONLY, 0);
    if (fd < 0)
        return;
    if (read(fd, picture, PICTURE) == PICTURE)
        win_icon_data(&dock, 40, 8, picture);
    close(fd);
}

/* command: one line typed. Gives 0 to go on, 1 to end. */
static int command(char *line)
{
    char *p = line + 1;
    int i, action;

    switch (line[0]) {
    case 'l':
        show_list();
        break;
    case 'a':
        i = number(&p);
        action = number(&p);
        if (win_list(&dock, &list) < 0 || i >= list.count)
            printf("desktest: no entry %d\n", i);
        else
            win_act(&dock, action, WIN_ENTRY(&list, i)->serial);
        break;
    case 'p':
        if (!popup_open && win_open_kind(&popup, "popup", "desktest", WIN_KIND_POPUP) == 0) {
            popup_open = 1;
            win_place(&popup, POPUP_X, POPUP_Y, POPUP_W, POPUP_H);
        }
        break;
    case 'i':
        icons();
        break;
    case 'd':
        if (!desk_open && win_open_kind(&desk, "desktop", "desktest", WIN_KIND_DESKTOP) == 0)
            desk_open = 1;
        break;
    case 'q':
        return 1;
    }
    return 0;
}

/* dock_event: an event of the dock's. */
static void dock_event(void)
{
    if (win_next_event(&dock) < 0)
        return;
    switch (dock.event.type) {
    case WIN_EV_EXPOSE:
        fill(&dock, 8);
        break;
    case WIN_EV_LIST:
        show_list();
        break;
    case WIN_EV_MENU:
        printf("desktest: menu\n");
        break;
    }
}

/* popup_event: an event of the popup's: drawn in the accent; closed when dismissed. */
static void popup_event(void)
{
    if (win_next_event(&popup) < 0)
        return;
    if (popup.event.type == WIN_EV_EXPOSE) {
        fill(&popup, 14);
    } else if (popup.event.type == WIN_EV_DISMISS || popup.event.type == WIN_EV_CLOSE) {
        printf("desktest: dismissed\n");
        win_close(&popup);
        popup_open = 0;
    }
}

/* desk_event: an event of the desktop's window: its icon drawn again at each expose (the wallpaper is the server's). */
static void desk_event(void)
{
    if (win_next_event(&desk) < 0)
        return;
    if (desk.event.type == WIN_EV_EXPOSE)
        win_icon(&desk, 32, 32, "folder");
}

/* main: open the dock, then serve the lines typed and the windows' events until "q". */
int main(void)
{
    pollfd_t fds[4];
    char line[LINE];
    int n;

    if (win_open_kind(&dock, "dock", "desktest", WIN_KIND_DOCK) < 0) {
        printf("desktest: no window\n");
        return 1;
    }
    win_place(&dock, DOCK_X, DOCK_Y, DOCK_W, DOCK_H);
    printf("desktest: ready\n");
    show_list();                        /* (the list as it is: the events say only when it changes) */
    for (;;) {
        fds[0].fd = STDIN_FILENO;
        fds[1].fd = (unsigned)dock.fd;
        fds[2].fd = popup_open ? (unsigned)popup.fd : 0xFFFFFFFFUL;     /* (a negative descriptor: passed by) */
        fds[3].fd = desk_open ? (unsigned)desk.fd : 0xFFFFFFFFUL;
        fds[0].events = fds[1].events = fds[2].events = fds[3].events = POLLIN;
        fds[0].revents = fds[1].revents = fds[2].revents = fds[3].revents = 0;
        if (poll(fds, 4, 1000) <= 0)
            continue;
        if (desk_open && (fds[3].revents & POLLIN))
            desk_event();
        if (fds[1].revents & POLLIN)
            dock_event();
        if (popup_open && (fds[2].revents & POLLIN))
            popup_event();
        if (fds[0].revents & POLLIN) {
            n = read(STDIN_FILENO, line, LINE - 1);
            if (n <= 0)
                break;
            line[n] = 0;
            if (command(line))
                break;
        }
    }
    if (popup_open)
        win_close(&popup);
    if (desk_open)
        win_close(&desk);
    win_close(&dock);
    return 0;
}
