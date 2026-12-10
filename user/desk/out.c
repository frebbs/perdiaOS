/* user/desk/out.c: /bin/desk's drawing requests, gathered and sent to a window in one write.
 *
 * Job: draw the desk's windows with as few writes as possible. Every write to /dev/win is copied twice (from the
 * program into the kernel's ring, from the ring into the window server: docs/WINDOWS.md), and each one hands the
 * CPU to the server, so on a 16 MHz 286 the number of writes counts more than their bytes. libgfx's batch
 * (gfx.h) holds 256 bytes and no icon; here the records (kernel/syscall/win_format.inc: win_req_t, a header of 8
 * bytes and four numbers) go into one buffer of OUT_SIZE bytes with the icons among them, a 16 x 16 icon as its
 * whole picture (WIN_REQ_ICON with WIN_ICON_DATA: 174 bytes), so that a whole menu is one write.
 *
 * The small icons' pictures are read here once each and kept (ICONS_KEPT of them): the menu shows one an
 * application, and reading a file each time it opens would cost the PS/2's floppy seconds. A missing one is drawn
 * as "app16", the picture of any application (docs/ICONS.md). The large icons (32 x 32: 646 bytes, too large for a
 * record) are named to the server, which reads each once and keeps it.
 *
 * Rounded rectangles are three rectangles and four discs, as libui's pills and libgame's boxes are.
 */
#include "desk.h"

#define OUT_SIZE 1024
#define ICONS_KEPT 24
#define PICTURE_SMALL 166               /* "PIC1", the size, 16 x 16 pixels at 4 bits, the mask: docs/ICONS.md */
#define ICON_FALLBACK "app16"

typedef struct icon_t {
    char name[ICON_NAME_SIZE];
    unsigned char picture[PICTURE_SMALL];
} icon_t;

static unsigned char out[OUT_SIZE];
static unsigned used;
static int out_fd = -1;
static icon_t icons[ICONS_KEPT];
static int icon_count;

void out_flush(void)
{
    if (used && out_fd >= 0)
        write(out_fd, out, used);
    used = 0;
}

void out_begin(win_t *w)
{
    if (out_fd != (int)w->fd)
        out_flush();
    out_fd = w->fd;
}

/* room: a place for a record of BYTES, the batch sent first when it is full. */
static win_req_t *room(unsigned bytes)
{
    win_req_t *r;

    if (used + bytes > OUT_SIZE)
        out_flush();
    r = (win_req_t *)(out + used);
    used += bytes;
    r->size = (unsigned char)bytes;
    return r;
}

static void request(int op, int colour, int x, int y, int w, int h)
{
    win_req_t *r = room(sizeof(win_req_t));

    r->op = (unsigned char)op;
    r->colour = (unsigned char)colour;
    r->colour2 = 0;
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
}

void out_fill(int colour, int x, int y, int w, int h)
{
    if (w > 0 && h > 0)
        request(WIN_REQ_FILL, colour, x, y, w, h);
}

void out_invalidate(int x, int y, int w, int h)
{
    request(WIN_REQ_INVALIDATE, 0, x, y, w, h);
}

void out_round(int colour, int x, int y, int w, int h, int r)
{
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 1) {
        out_fill(colour, x, y, w, h);
        return;
    }
    out_fill(colour, x + r, y, w - 2 * r, h);
    out_fill(colour, x, y + r, r, h - 2 * r);
    out_fill(colour, x + w - r, y + r, r, h - 2 * r);
    request(WIN_REQ_FILL_ELLIPSE, colour, x + r, y + r, r, r);
    request(WIN_REQ_FILL_ELLIPSE, colour, x + w - 1 - r, y + r, r, r);
    request(WIN_REQ_FILL_ELLIPSE, colour, x + r, y + h - 1 - r, r, r);
    request(WIN_REQ_FILL_ELLIPSE, colour, x + w - 1 - r, y + h - 1 - r, r, r);
}

void out_text(int fg, int bg, int x, int y, const char *s, int most)
{
    int n = strlen(s);
    win_req_t *r;
    char *to;

    if (most <= 0)
        return;
    r = room(WIN_REQ_TEXT + (n < most ? n : most));
    r->op = WIN_REQ_PRINT;
    r->colour = (unsigned char)fg;
    r->colour2 = (unsigned char)bg;
    r->x = x;
    r->y = y;
    to = (char *)r + WIN_REQ_TEXT;
    if (n <= most) {
        memcpy(to, s, n);
    } else if (most > 3) {
        memcpy(to, s, most - 3);        /* cut, with dots to say so */
        memcpy(to + most - 3, "...", 3);
    } else {
        memcpy(to, s, most);
    }
}

void out_icon(int x, int y, const char *name)
{
    int n = strlen(name) + 1;
    win_req_t *r;

    if (n > ICON_NAME_SIZE)
        return;
    r = room(WIN_REQ_TEXT + n);
    r->op = WIN_REQ_ICON;
    r->colour = 0;
    r->colour2 = 0;                     /* a name, not a picture */
    r->x = x;
    r->y = y;
    memcpy((char *)r + WIN_REQ_TEXT, name, n);
}

/* picture: the small icon NAME's picture, read the first time and kept; 0 when there is no such file (or no room
 * to keep it: the oldest is not given up, as the menu's icons are few). */
static const unsigned char *picture(const char *name)
{
    char path[48];
    int i, fd, n;

    for (i = 0; i < icon_count; i++)
        if (strcmp(icons[i].name, name) == 0)
            return icons[i].picture;
    if (icon_count == ICONS_KEPT || strlen(name) >= ICON_NAME_SIZE)
        return 0;
    strcpy(path, "/usr/share/icons/");
    strcpy(path + strlen(path), name);
    strcpy(path + strlen(path), ".icn");
    fd = open(path, O_RDONLY, 0);
    if (fd < 0)
        return 0;
    n = read(fd, icons[icon_count].picture, PICTURE_SMALL);
    close(fd);
    if (n != PICTURE_SMALL || memcmp(icons[icon_count].picture, "PIC1", 4) != 0
        || icons[icon_count].picture[4] != ICON_SMALL || icons[icon_count].picture[5] != ICON_SMALL)
        return 0;
    strcpy(icons[icon_count].name, name);
    return icons[icon_count++].picture;
}

void out_icon_small(int x, int y, const char *name)
{
    const unsigned char *p = picture(name);
    win_req_t *r;

    if (p == 0)
        p = picture(ICON_FALLBACK);
    if (p == 0)
        return;
    r = room(WIN_REQ_TEXT + PICTURE_SMALL);
    r->op = WIN_REQ_ICON;
    r->colour = 0;
    r->colour2 = WIN_ICON_DATA;
    r->x = x;
    r->y = y;
    memcpy((char *)r + WIN_REQ_TEXT, p, PICTURE_SMALL);
}
