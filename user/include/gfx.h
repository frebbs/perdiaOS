/* user/include/gfx.h: libgfx, the drawing library (/lib/libgfx.so), called from C.
 *
 * libgfx builds DRAWING REQUESTS for a graphical window (docs/WINDOWS.md: a fill, a line, an ellipse, text, a clip)
 * into a BATCH in the program's memory, a gfx_t, and gfx_flush sends the batch to the window in one write. It is
 * written in assembly (user/libgfx/gfx.inc): each routine takes its arguments in registers, keeps every other
 * register, and sets CF with AX = the errno when a batch it had to send could not be. As libc_so.h does for libc,
 * each routine here is a "#pragma aux" whose code is the far call through the routine's pointer in the program's
 * import table ("call dword ptr import_gfx_fill"), its registers named in "parm" and "value"; tools/mkpex.py makes
 * the import table from the import_ names the program uses, with the ordinals of user/libgfx/exports.inc.
 *
 * C cannot see CF, so after a routine that may fail the pragma adds two instructions that need no label:
 *     sbb cx, cx           CX = FFFFh when CF was set, 0 when not
 *     and ax, cx           AX = the errno, or 0
 * and the C function returns 0, or the errno (a positive number: ENOENT, not -ENOENT).
 *
 * Coordinates are signed pixels of the window's inside; a colour is 0-15 (the theme's sixteen, by role: 0 the
 * background, 7 text, 8 lines, 14 the accent; docs/GUI.md, "Themes") or a role the window server turns into the
 * theme's colour (WIN_COLOUR_BACKGROUND ...). Text is the 8 x 16 font, its x rounded down to a multiple of 8.
 * The window's own constants and records (WIN_REQ_*, WIN_EV_*, win_event_t) are perdia_win.h, made by the build
 * from kernel/syscall/win_format.inc (tools/inc2h.py), so that they cannot drift from the kernel's.
 */
#ifndef GFX_H
#define GFX_H

#include <stddef.h>
#include "perdia_win.h"

typedef void (__far *gfx_entry_t)(void);        /* a routine's far pointer in the import table */

#define GFX_BATCH 256                   /* bytes of requests sent in one write */
#define GFX_TEXT_MAX (GFX_BATCH - 8)    /* the longest text in one request (WIN_REQ_TEXT is 8) */
#define GFX_TEXT_HEIGHT 16              /* the font's cells: 8 x 16 */
#define GFX_CHAR_WIDTH 8

/* gfx_t: a batch of requests, in the program's memory (user/libgfx/exports.inc). */
#pragma pack(push, 1)
typedef struct gfx_t {
    unsigned short fd;                  /* the window's descriptor (/dev/win) */
    unsigned short used;                /* bytes of requests waiting in batch */
    unsigned char batch[GFX_BATCH];
} gfx_t;
#pragma pack(pop)
typedef char gfx_t_is_260_bytes[sizeof(gfx_t) == 260 ? 1 : -1];

/* GFX_COLOURS: gfx_text's two colours in one word, the text's in the low byte and its cells' background's above. */
#define GFX_COLOURS(text, background) ((unsigned)(text) | (unsigned)(background) << 8)

/* gfx_begin: start drawing into a window: an empty batch for its descriptor. */
extern gfx_entry_t import_gfx_begin;
void gfx_begin(gfx_t *g, int fd);
#pragma aux gfx_begin = "call dword ptr import_gfx_begin" parm [bx] [ax] modify exact [];

/* gfx_flush: send the batch (one write) and start an empty one. 0, or the errno (the batch is dropped either way). */
extern gfx_entry_t import_gfx_flush;
int gfx_flush(gfx_t *g);
#pragma aux gfx_flush = "call dword ptr import_gfx_flush" "sbb cx, cx" "and ax, cx" \
    parm [bx] value [ax] modify exact [ax cx];

/* gfx_fill: a filled rectangle at (x, y), w by h. 0, or the errno. */
extern gfx_entry_t import_gfx_fill;
int gfx_fill(gfx_t *g, unsigned char colour, int x, int y, int w, int h);
#pragma aux gfx_fill = "call dword ptr import_gfx_fill" "sbb cx, cx" "and ax, cx" \
    parm [bx] [al] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

/* gfx_line: a line from (x0, y0) to (x1, y1), both ends drawn. 0, or the errno. */
extern gfx_entry_t import_gfx_line;
int gfx_line(gfx_t *g, unsigned char colour, int x0, int y0, int x1, int y1);
#pragma aux gfx_line = "call dword ptr import_gfx_line" "sbb cx, cx" "and ax, cx" \
    parm [bx] [al] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

/* gfx_ellipse: an ellipse's outline round (x, y), radii rx and ry (ry at most 255). 0, or the errno. */
extern gfx_entry_t import_gfx_ellipse;
int gfx_ellipse(gfx_t *g, unsigned char colour, int x, int y, int rx, int ry);
#pragma aux gfx_ellipse = "call dword ptr import_gfx_ellipse" "sbb cx, cx" "and ax, cx" \
    parm [bx] [al] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

/* gfx_fill_ellipse: a filled ellipse round (x, y), radii rx and ry. 0, or the errno. */
extern gfx_entry_t import_gfx_fill_ellipse;
int gfx_fill_ellipse(gfx_t *g, unsigned char colour, int x, int y, int rx, int ry);
#pragma aux gfx_fill_ellipse = "call dword ptr import_gfx_fill_ellipse" "sbb cx, cx" "and ax, cx" \
    parm [bx] [al] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

/* gfx_text: text with its first cell's corner at (x rounded down to a multiple of 8, y), in the colours of
 * GFX_COLOURS(text, background); past GFX_TEXT_MAX characters it is cut. 0, or the errno. */
extern gfx_entry_t import_gfx_text;
int gfx_text(gfx_t *g, unsigned colours, int x, int y, const char *s);
#pragma aux gfx_text = "call dword ptr import_gfx_text" "sbb cx, cx" "and ax, cx" \
    parm [bx] [ax] [cx] [dx] [si] value [ax] modify exact [ax cx];

/* gfx_clip: from here to the end of the batch, draw only inside this rectangle. 0, or the errno. */
extern gfx_entry_t import_gfx_clip;
int gfx_clip(gfx_t *g, int x, int y, int w, int h);
#pragma aux gfx_clip = "call dword ptr import_gfx_clip" "sbb cx, cx" "and ax, cx" \
    parm [bx] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

/* gfx_text_width: how wide a text is drawn, in pixels (8 a character, at most GFX_TEXT_MAX of them). */
extern gfx_entry_t import_gfx_text_width;
unsigned gfx_text_width(const char *s);
#pragma aux gfx_text_width = "call dword ptr import_gfx_text_width" parm [si] value [ax] modify exact [ax];

/* gfx_send: one request of four numbers (WIN_REQ_FILL, _LINE, _ELLIPSE, _FILL_ELLIPSE, _CLIP, _INVALIDATE) written
 * to the window FD at once, with no batch: OP_COLOUR is the operation in its low byte and the colour above
 * (GFX_COLOURS(op, colour)). 0, or the errno. */
extern gfx_entry_t import_gfx_send;
int gfx_send(int fd, unsigned op_colour, int a, int b, int c, int d);
#pragma aux gfx_send = "call dword ptr import_gfx_send" "sbb cx, cx" "and ax, cx" \
    parm [bx] [ax] [cx] [dx] [si] [di] value [ax] modify exact [ax cx];

#endif
