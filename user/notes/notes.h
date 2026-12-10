/* user/notes/notes.h: what /apps/bin/notes' files share: the text, the caret and selection, the window's widgets.
 *
 * /apps/bin/notes (user/bin/notes.c: the start, the keys, the commands, the clipboard) is a graphical text editor on
 * libui (user/include/ui.h) with its text in libtext (user/include/textbuf.h), the buffer, undo and search /bin/edit
 * has too. Its other files: user/notes/view.c draws the TEXT AREA (a UI_KIND_SPACE of the widget table: line numbers,
 * the text in syntax.h's colours, the selection, the caret, a scroll bar) and turns the pointer into a place in the
 * text; user/notes/bar.c is the BAR under the text, where the program asks a file's name, asks whether to save, and
 * finds and replaces, and the status line.
 *
 * A POSITION is a byte's offset in the text (libtext's). The CARET is at position cur; the SELECTION runs from anchor
 * to cur (either may be the smaller); anchor == cur is no selection.
 */
#ifndef NOTES_H
#define NOTES_H

#include <syntax.h>
#include <textbuf.h>
#include <ui.h>

#define NOTES_NAME_MAX 128              /* a file's path */
#define NOTES_TAB 8                     /* a tab moves on to the next multiple of 8 columns, as in /bin/edit */
#define NOTES_LINE_MAX 256              /* a line's bytes that are coloured (the rest is drawn plain) */
#define NOTES_FIND_MAX 64               /* the text looked for, and its replacement */
#define NOTES_SAY_MAX 80                /* the status line's message */

/* The widget table (notes.c) and the entries the files reach. */
extern ui_widget_t widgets[];
#define W_TOOLS (&widgets[1])           /* the row of buttons at the top: */
#define W_NEW (&widgets[2])
#define W_OPEN (&widgets[3])
#define W_SAVE (&widgets[4])
#define W_SAVE_AS (&widgets[5])
#define W_FIND (&widgets[6])
#define W_REPLACE (&widgets[7])
#define W_AREA (&widgets[9])            /* the text area (a space this program draws) */
#define W_BAR (&widgets[10])            /* the bar's first row: */
#define W_PROMPT (&widgets[11])         /*   what is asked */
#define W_FIELD (&widgets[12])          /*   the answer, a name or the text to find */
#define W_BUTTON_A (&widgets[13])       /*   OK, Yes, Next */
#define W_BUTTON_B (&widgets[14])       /*   Cancel, No, Close */
#define W_BUTTON_C (&widgets[15])       /*   Cancel */
#define W_BAR_END (&widgets[16])
#define W_ROW2 (&widgets[17])           /* the bar's second row (replace): */
#define W_WITH (&widgets[18])
#define W_FIELD2 (&widgets[19])         /*   the replacement */
#define W_ONE (&widgets[20])            /*   Replace */
#define W_ALL (&widgets[21])            /*   All */
#define W_ROW2_END (&widgets[22])
#define W_STATUS (&widgets[24])         /* the status line: the file and the messages, */
#define W_WHERE (&widgets[25])          /*   the caret's line and column */

extern ui_t ui;
extern text_t text;
extern char name[NOTES_NAME_MAX];      /* the file's path; "" before it has one */
extern unsigned cur, anchor;            /* the caret, and the selection's other end */
extern unsigned want;                   /* the column Up and Down aim for */
extern unsigned top, left;              /* the first line and the first column shown */
extern int lang;                        /* the file's language (syntax.h) */
extern int numbers;                     /* line numbers are shown */
extern int verbose;                     /* -v: the state on standard output, for the tests */
extern int closing;                     /* the window is to close (Alt+Q, or gone): the program ends */
extern int full_due;                    /* the next UI_EV_PAINT is the whole window (after ui_redraw 0, ui_message) */

/* notes.c */
void paint(void);                       /* UI_EV_PAINT: the program's part of what was drawn again */
void refresh(void);                     /* before each wait: what changed drawn, the status line, -v's state */
void say(const char *a, const char *b); /* the status line's message: A then B (B may be 0) */
void say_error(const char *a, const char *b);   /* the same in the error's colour */
unsigned sel_start(void);
unsigned sel_end(void);
int edit_insert(unsigned pos, const char *s, unsigned n);  /* 0, or -1 (and said) when the text is full */
void edit_delete(unsigned pos, unsigned n);

/* view.c */
void view_layout(void);                 /* the area was laid out (a whole paint): all of it is drawn */
void view_expose(int x, int y, int w, int h);   /* that part of the window was cleared: drawn again */
void view_mark_all(void);               /* draw all of the area at the next view_update */
void view_mark_lines(unsigned from, int to_end);  /* draw line FROM again (and every line after it: TO_END) */
void view_update(void);                 /* after an event: the caret kept in sight, what changed drawn */
void view_pointer(int x, int y, unsigned char buttons);   /* the pointer over the area: the caret, a selection */
int view_rows(void);                    /* the lines of text shown */
unsigned view_col(unsigned pos);        /* the column POS is drawn at */
unsigned view_pos_at(unsigned line, unsigned col);   /* the position in LINE at column COL, or its end */

/* bar.c */
void bar_init(void);                    /* the bar hidden (before ui_open) */
int bar_prompt(const char *label, char *buffer, unsigned size);  /* 1: a name was given in BUFFER */
int bar_ask(const char *question);      /* 0 yes, 1 no, 2 cancel */
void bar_find(int replace);             /* the find bar (and the replace row), until closed */
void find_again(void);                  /* F3: the next place of the text last looked for */
void status_update(void);               /* the status line, drawn again when it changed */

#endif
