/* user/libtui/tui_int.h: what libtui's own files share and programs do not see.
 *
 * libtui's files: term.c (the terminal's modes, its size, the signals, the bytes going out), keys.c (the bytes coming
 * in, decoded into keys), screen.c (the grid of cells and its flush), menu.c, dialog.c and list.c (the widgets).
 * The program's side is user/include/tui.h.
 */
#ifndef TUI_INT_H
#define TUI_INT_H

#include <tui.h>

/* term.c */
void tui_out(const char *s, int n);     /* bytes for the terminal, sent at the next tui_out_flush */
void tui_out_str(const char *s);
void tui_out_num(unsigned n);
void tui_out_flush(void);
int tui_read_byte(int timed);           /* the next byte typed; -1 when TIMED and none came in a tenth of a second;
                                           TUI_READ_SIGNAL when a signal came first, TUI_READ_END at the end */
void tui_unread_byte(void);             /* the last byte read is read again next */
void tui_size(void);                    /* tui_rows and tui_cols from the terminal */
extern volatile int tui_resized;        /* SIGWINCH came */
extern volatile int tui_ended;          /* SIGTERM or SIGHUP came */
extern int tui_mouse_on;
#define TUI_READ_NONE (-1)
#define TUI_READ_SIGNAL (-2)
#define TUI_READ_END (-3)

/* screen.c */
void tui_screen_reset(void);            /* the terminal was cleared: what it shows is blank, in TUI_A_NORMAL */

/* dialog.c: a frame in the middle of the screen, over the program's own screen. */
void tui_dialog_frame(int height, int width, const char *title, int *row, int *col);

#endif
