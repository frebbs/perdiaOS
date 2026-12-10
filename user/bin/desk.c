/* user/bin/desk.c: /bin/desk, the desktop session's taskbar, launcher menu and desktop icons.
 *
 * Job: the other half of the desktop session (PLAN.md, "the desktop session is two programs"; docs/GUI.md, "The
 * desktop session"): the window server (/bin/wm -s desktop) draws the windows, their title bars and the wallpaper,
 * and starts this program as its child on tty1; the desk draws everything else through /dev/win, as any graphical
 * program does, with the kinds of window, the list of windows and the requests of docs/WINDOWS.md, "The desktop's
 * protocol" (user/include/win.h). It is three windows:
 *   - the DESKTOP window (icons.c): the whole screen below every window, the server's wallpaper under the icons of
 *     /etc/desktop (desktop(5));
 *   - the taskbar, a DOCK (bar.c): the launcher button, a button for each window, the date and the clock;
 *   - the launcher menu, a POPUP (menu.c), while it is open: the applications of /usr/share/apps and
 *     /apps/share/apps (apps.c, read once), a field that filters them, Log off and Shut down.
 * Each window is a descriptor; the desk waits for all of them at once in poll, and each part reads its own window's
 * events. The manifests are read once the bar and the icons are drawn, when the desk has had nothing to do for
 * IDLE_MS (on the PS/2's floppy they take seconds, and the session should show first).
 *
 * Starting a program is the launcher's spawn request on the desk's terminal (ioctl(0, VT_WMSPAWN, command)): the
 * kernel takes it from tty1 because the window server is the desk's parent (kernel/fs/fb.inc), and the server opens
 * the program's window. Log off is WIN_ACT_LOGOFF (the server ends and the login screen comes back). Shut down
 * (decided 2026-12-10, step/desk: perdiaOS has reboot(2), which writes the pfs volumes, marks them clean and halts):
 * the console is shown first (VT_ACTIVATE 1; the server lets the screen go), then reboot(REBOOT_CMD_HALT), whose
 * "System halted." on the console says the machine may be switched off.
 *
 * The desk ends when its windows are gone (WIN_EV_CLOSE: the server has ended, at a log off).
 */
#include "../desk/desk.h"
#include <stdio.h>

#define IDLE_MS 250

int desk_spawn(const char *command)
{
    return ioctl(STDIN_FILENO, VT_WMSPAWN, (void *)command);
}

void desk_logoff(void)
{
    win_act(&bar_win, WIN_ACT_LOGOFF, 0);
}

void desk_shutdown(void)
{
    ioctl(STDIN_FILENO, VT_ACTIVATE, (void *)1);
    fputs("desk: writing the disks, then halting\n", stdout);
    reboot(REBOOT_CMD_HALT);
}

unsigned long desk_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000L;
}

int main(void)
{
    pollfd_t fds[3];
    int n, i;

    clock_load();
    icons_start();
    if (win_open_kind(&desk_win, "desktop", "desk", WIN_KIND_DESKTOP) < 0
        || win_open_kind(&bar_win, "taskbar", "desk", WIN_KIND_DOCK) < 0) {
        fputs("desk: no window server\n", stderr);
        return 1;
    }
    bar_start();
    for (;;) {
        fds[0].fd = bar_win.fd;
        fds[1].fd = desk_win.fd;
        fds[2].fd = menu_open ? (unsigned)menu_win.fd : 0xFFFFFFFFUL;  /* (a negative descriptor: passed by) */
        for (i = 0; i < 3; i++) {
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }
        n = poll(fds, 3, apps_loaded ? -1 : IDLE_MS);
        if (n == 0 && !apps_loaded) {
            apps_load();
            bar_icons();
            continue;
        }
        if (n <= 0)
            continue;
        if (fds[0].revents & (POLLIN | POLLHUP))
            bar_event();
        if (fds[1].revents & (POLLIN | POLLHUP))
            icons_event();
        if (menu_open && fds[2].fd == menu_win.fd && (fds[2].revents & (POLLIN | POLLHUP)))
            menu_event();
    }
}
