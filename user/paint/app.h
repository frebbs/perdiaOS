/* user/paint/app.h: what the files of /bin/paint's window share (user/bin/paint.c, user/paint/view.c, stroke.c).
 *
 * Job: the program's STATE, which every part of the window reads (the view, the tool and the colours, the stroke being
 * drawn, the keyboard's pixel) and the functions of view.c (the view and the drawing: what is shown) and stroke.c
 * (what the pointer and the keys do to the picture). The picture itself is paint.h's. One file would be past
 * the 800 lines the repository allows a source file; the split follows the program's own parts.
 */
#ifndef PAINT_APP_H
#define PAINT_APP_H

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys.h>
#include <ui.h>
#include "paint.h"

enum { T_PENCIL, T_LINE, T_ERASER, T_RECT, T_FRECT, T_FILL, T_OVAL, T_FOVAL, T_PICK, TOOLS };
enum { M_MAIN, M_OPEN, M_SAVE, M_NEW };         /* the window's table: the editor, or one of the dialogs */

#define TILE 24                                 /* a tool's square, in the tool box (3 x 3) */
#define MARGIN 4                                /* the canvas's room round the picture, for its frame and bars */
#define PATH_LEN 63

#define low(a, b) ((a) < (b) ? (a) : (b))       /* (their arguments have no side effects) */
#define high(a, b) ((a) > (b) ? (a) : (b))

/* The widget table of the editor (paint.c) and the three places the program draws in itself. */
extern ui_widget_t widgets[];
#define TOOLBOX (&widgets[10])
#define CANVAS (&widgets[11])
#define PALETTE (&widgets[13])
#define STATUS (&widgets[14])

extern ui_t ui;
#define G (&ui.gfx)
extern const char *const tool_name[TOOLS];
extern char status[80];

extern int mode, drawn, verbose;
extern int zoom, vx, vy, vw, vh, ox, oy;        /* the view: first pixel shown, how many, where on the window */
extern int cax, cay, caw, cah;                  /* the canvas's inside, less the margin */
extern int tool, fg, bg;                        /* the tool; the colours: 0-15, or PAINT_CLEAR */
extern char name[PATH_LEN + 1];                 /* the file the picture came from or went to; "" for none */
extern int modified, warned;                    /* unsaved changes; the program has warned about them */
extern char notice[48];                         /* a line to show in place of the usual status, until the next key */
extern int hover_x, hover_y;                    /* the picture pixel under the pointer, or -1 */
extern int held;                                /* the button drawing now (UI_BUTTON_LEFT, _RIGHT), or 0 */
extern int kb_held;                             /* ... and it was a key that pressed it */
extern int cursor_x, cursor_y, cursor_on;       /* the keyboard's pixel */

/* view.c: where the picture is on the window, and drawing. */
void fit_view(void);                            /* the canvas's inside and the view; tells the geometry (-v) */
int pixel_at(int x, int y, int *px, int *py);   /* the picture pixel under a window point; 1 when over it */
void draw_pixels(int x0, int y0, int x1, int y1);       /* picture pixels, if the view shows them */
void draw_canvas(int x, int y, int w, int h, int clear);        /* the part of the window the canvas covers */
void draw_all_canvas(void);
void draw_toolbox(void);
void draw_tool(int i);                          /* one tile of it */
void draw_palette(void);
int palette_at(int x, int y);                   /* the colour under a window point, or -1 */
void show_status(void);                         /* the status line, drawn again when its text changed */
void say(const char *text);                     /* a line in its place until the next key */
void flush_dirty(void);                         /* draw what the picture says has changed */

/* stroke.c: the pointer's and the keys' effects on the picture. */
void set_colour(int button, int value);         /* the foreground (left button) or background colour */
void stroke_begin(int px, int py, int button);  /* a button went down on a picture pixel */
void stroke_move(int px, int py);
void stroke_end(int cancel);                    /* it came up (CANCEL: a shape is taken back) */
void set_tool(int t);
void do_undo(void);
void set_zoom(int z);
void zoom_step(int d);                          /* the next zoom, up (1) or down (-1) */
void scroll_to(int x, int y);                   /* the view's first pixel */
void stroke_reset(void);                        /* a different picture: no stroke or outline is under way */

#endif
