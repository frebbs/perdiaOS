/* user/edit/edit.h: what /bin/edit's files share: the text, the cursor, the view and the commands.
 *
 * /bin/edit (user/bin/edit.c: the start, the keys, the menus) is a terminal program on libtui (user/include/tui.h)
 * with its text in libtext (user/include/textbuf.h). Its other files: user/edit/view.c draws the screen and keeps the
 * cursor in it, colouring a line by the file's language with libtext's syntax.c (user/include/syntax.h, shared with
 * the windowed editor), user/edit/cmds.c is the commands that ask questions (save, find, replace, go to a line) and
 * the cut and paste of lines.
 */
#ifndef EDIT_H
#define EDIT_H

#include <syntax.h>
#include <textbuf.h>
#include <tui.h>

#define EDIT_NAME_MAX 128               /* a file's path */
#define EDIT_TAB 8                      /* a tab moves on to the next multiple of 8 columns, as the terminals' do */
#define EDIT_LINE_MAX 256               /* a line's bytes that are coloured (the rest is drawn plain) */

/* The colours of the text (view.c turns syntax.h's classes into them). */
#define EDIT_A_TEXT TUI_A_NORMAL
#define EDIT_A_KEYWORD TUI_ATTR(TUI_ACCENT, TUI_BLACK)  /* keywords, instructions, a setting's name */
#define EDIT_A_TYPE TUI_ATTR(TUI_VIOLET, TUI_BLACK)     /* C's types, registers, sections */
#define EDIT_A_PREPROC TUI_ATTR(TUI_PINK, TUI_BLACK)    /* #include, %define, db, $variables */
#define EDIT_A_STRING TUI_ATTR(TUI_AMBER, TUI_BLACK)
#define EDIT_A_NUMBER TUI_ATTR(TUI_YELLOW, TUI_BLACK)
#define EDIT_A_COMMENT TUI_ATTR(TUI_GREEN, TUI_BLACK)
#define EDIT_A_LABEL TUI_ATTR(TUI_BRIGHT, TUI_BLACK)
#define EDIT_A_GUTTER TUI_ATTR(TUI_DIM, TUI_BLACK)      /* line numbers */
#define EDIT_A_GUTTER_NOW TUI_ATTR(TUI_BRIGHT, TUI_BLACK)
#define EDIT_A_CONTROL TUI_ATTR(TUI_ROSE, TUI_BLACK)    /* a control byte in the text, drawn as "?" */

extern text_t text;
extern char name[EDIT_NAME_MAX];        /* the file's path; "" before it has one */
extern unsigned cur;                    /* the cursor: a position in the text */
extern unsigned want;                   /* the column Up and Down aim for */
extern unsigned top;                    /* the first line shown */
extern unsigned left;                   /* the first column shown */
extern unsigned mark_pos, mark_len;     /* text shown chosen (a match found); mark_len 0: none */
extern int lang;                        /* the file's language: syntax.h's SYN_NONE ... */
extern char message[80];                /* said on the status line until the next key */
extern const tui_menu_t edit_menus[];
extern const int edit_menu_count;

/* view.c */
void view_draw(void);                   /* the whole screen into libtui's grid (tui_redraw) */
void view_follow(void);                 /* top and left moved so the cursor is on the screen */
int view_height(void);                  /* the lines of text shown */
unsigned view_col(unsigned pos);        /* the column POS is drawn at */
unsigned view_pos_at(unsigned line, unsigned col);   /* the position in LINE at column COL, or its end */
void view_say(const char *a, const char *b);         /* message = A followed by B */
void view_click(int row, int col);      /* the cursor to the text drawn at screen cell ROW, COL */
int view_bar(int row, int col);         /* a click on the scroll bar: the cursor to that part of the file; 1 if on it */

/* cmds.c */
int cmd_save(int ask);                  /* 1 when the text was written */
void cmd_find(int again);
void cmd_replace(void);
void cmd_goto(void);
void cmd_cut(int again);                /* AGAIN: the last command was a cut: the line is added to the cut text */
void cmd_paste(void);
void cmd_help(void);

#endif
