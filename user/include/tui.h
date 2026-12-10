/* user/include/tui.h: libtui, the text-UI library: a screen of character cells, keys, and widgets drawn in cells.
 *
 * libtui (user/libtui/, a static library: a program carries only the objects it calls) is for programs that run in a
 * terminal: the console (tty1), a terminal window of the window server, or a serial terminal on COM1. A terminal
 * understands a few ANSI escape sequences (kernel/ansi.inc, user/wm/ansi.inc): ESC [ row ; col H moves the cursor,
 * ESC [ ... m sets the colours (at most four numbers), ESC [ 2 J clears. There is no sequence to clear a line, hide
 * the cursor or scroll a region, so libtui keeps the whole screen as a grid of CELLS in memory (a character and its
 * colours) and the grid it last sent; tui_flush sends only the cells that differ, a run at a time, and leaves the
 * cursor where the program wants it. A character written in the last column of the last row would scroll the
 * terminal, so that one cell is never written.
 *
 * Colours are the terminal's 16, by ANSI number (docs/GUI.md, "Themes": perdia night): 0 the background, 7 text, 8
 * lines and dimmed text, 14 the accent, 15 bright text. An ATTRIBUTE is the foreground in its low four bits and the
 * background in its high four: TUI_ATTR(fg, bg).
 *
 * Keys come from the terminal in its raw mode (termios: no canonical lines, no echo, no signal characters), one
 * key's bytes whole in each read (kernel/syscall/sys_tty.inc): a character, or an escape sequence (ESC [ A for Up,
 * ESC [ 3 ~ for Delete, ESC [ P for F1). tui_getkey decodes them, and xterm's other forms (ESC O P, ESC [ 21 ~ for
 * F10, ESC [ 1 ; 5 A), into one number: a character as itself (Ctrl+O is 15, TUI_CTRL('O')), Enter TUI_KEY_ENTER,
 * the keys without a character TUI_KEY_*, and ESC followed by a character (what a terminal sends for Alt+x) as
 * TUI_ALT(x). The size of the terminal comes from TIOCGWINSZ (80 x 25 when it does not answer), and again after
 * SIGWINCH, when tui_getkey gives TUI_KEY_RESIZE. Mouse reports are decoded too (xterm's SGR form, mode 1006, and
 * the window server's three-byte click: user/wm/term_mouse.inc) once tui_mouse(1) has asked for them: a press of a
 * button or a turn of the wheel is a key; releases and drags are dropped. tui_end turns the reports off again.
 *
 * A program calls tui_init first and tui_end before it ends: tui_end puts the terminal's modes back and clears the
 * screen, so the shell finds its terminal as it left it.
 */
#ifndef TUI_H
#define TUI_H

#define TUI_MAX_ROWS 30                 /* the largest terminal perdiaOS has: the console's 80 x 30 */
#define TUI_MAX_COLS 80
#define TUI_DEFAULT_ROWS 25             /* when the terminal does not say */
#define TUI_DEFAULT_COLS 80

/* Colours (ANSI's numbers, perdia night's roles) and attributes. */
#define TUI_ATTR(fg, bg) ((unsigned char)((fg) | ((bg) << 4)))
#define TUI_BLACK 0                     /* the background, surfaces */
#define TUI_RED 1
#define TUI_GREEN 2
#define TUI_AMBER 3
#define TUI_INDIGO 4
#define TUI_MAGENTA 5
#define TUI_TEAL 6
#define TUI_TEXT 7
#define TUI_DIM 8                       /* lines, borders, dimmed text */
#define TUI_ROSE 9                      /* an error */
#define TUI_LIME 10                     /* good */
#define TUI_YELLOW 11                   /* a warning */
#define TUI_VIOLET 12                   /* the second accents */
#define TUI_PINK 13
#define TUI_ACCENT 14                   /* focus and selection, with text in 0 on it */
#define TUI_BRIGHT 15                   /* headings */

/* The widgets' colours. */
#define TUI_A_NORMAL TUI_ATTR(TUI_TEXT, TUI_BLACK)
#define TUI_A_BAR TUI_ATTR(TUI_TEXT, TUI_DIM)           /* the menu bar, the status line */
#define TUI_A_BAR_KEY TUI_ATTR(TUI_ACCENT, TUI_DIM)     /*   a title's key letter */
#define TUI_A_SELECT TUI_ATTR(TUI_BLACK, TUI_ACCENT)    /* a chosen title, item or button */
#define TUI_A_FRAME TUI_ATTR(TUI_ACCENT, TUI_BLACK)     /* a drop-down's or a dialog's border */
#define TUI_A_TITLE TUI_ATTR(TUI_BRIGHT, TUI_BLACK)     /* a dialog's title */
#define TUI_A_KEY TUI_ATTR(TUI_ACCENT, TUI_BLACK)       /* an item's key letter, its shortcut */
#define TUI_A_FIELD TUI_ATTR(TUI_BRIGHT, TUI_DIM)       /* a text field */
#define TUI_A_BUTTON TUI_ATTR(TUI_TEXT, TUI_DIM)        /* a button not chosen */
#define TUI_A_TRACK TUI_ATTR(TUI_DIM, TUI_BLACK)        /* a scroll bar's track */
#define TUI_A_THUMB TUI_ATTR(TUI_ACCENT, TUI_BLACK)     /*   and its thumb */

/* Code page 437's lines and shades (fonts/perdia8x16.txt). */
#define TUI_CH_HLINE 0xC4
#define TUI_CH_VLINE 0xB3
#define TUI_CH_TL 0xDA
#define TUI_CH_TR 0xBF
#define TUI_CH_BL 0xC0
#define TUI_CH_BR 0xD9
#define TUI_CH_LTEE 0xC3
#define TUI_CH_RTEE 0xB4
#define TUI_CH_SHADE 0xB0
#define TUI_CH_BLOCK 0xDB

/* Keys: a character is itself (0x20-0xFF, Tab 9, Esc 27, Ctrl+A to Ctrl+_ 1-31), the rest are these. */
#define TUI_CTRL(c) ((c) & 0x1F)
#define TUI_ALT(c) (0x200 | (c))        /* ESC then c (Alt+c), letters in lower case */
#define TUI_IS_ALT(k) (((k) & 0xFF00) == 0x200)
#define TUI_KEY_NONE 0                  /* nothing: a sequence not understood */
#define TUI_KEY_BACKSPACE 8             /* Backspace (08h or 7Fh) */
#define TUI_KEY_TAB 9
#define TUI_KEY_ENTER 13                /* Enter (CR or LF) */
#define TUI_KEY_ESC 27
#define TUI_KEY_UP 0x101
#define TUI_KEY_DOWN 0x102
#define TUI_KEY_RIGHT 0x103
#define TUI_KEY_LEFT 0x104
#define TUI_KEY_HOME 0x105
#define TUI_KEY_END 0x106
#define TUI_KEY_INSERT 0x107
#define TUI_KEY_DELETE 0x108
#define TUI_KEY_PGUP 0x109
#define TUI_KEY_PGDN 0x10A
#define TUI_KEY_F(n) (0x110 + (n))      /* F1 to F12 */
#define TUI_KEY_MOUSE 0x130             /* a mouse report: tui_mouse_event */
#define TUI_KEY_RESIZE 0x131            /* the terminal's size changed (the grid is new and blank) */
#define TUI_KEY_EOF 0x132               /* the terminal hung up, or SIGTERM came: the program should end */

/* A mouse report, the last one tui_getkey gave as TUI_KEY_MOUSE. */
#define TUI_MOUSE_LEFT 0
#define TUI_MOUSE_MIDDLE 1
#define TUI_MOUSE_RIGHT 2
#define TUI_MOUSE_WHEEL_UP 64
#define TUI_MOUSE_WHEEL_DOWN 65
typedef struct tui_mouse_t {
    int button;                         /* TUI_MOUSE_* */
    int press;                          /* 1 pressed (or a wheel's click): tui_getkey gives no releases */
    int row, col;                       /* the cell, counted from 0 */
} tui_mouse_t;

extern int tui_rows, tui_cols;          /* the terminal's size in cells (at most TUI_MAX_*) */
extern tui_mouse_t tui_mouse_event;
extern void (*tui_redraw)(void);        /* the program's whole screen, drawn into the grid (a dialog draws over it) */

/* The terminal (user/libtui/term.c, keys.c). */
int tui_init(void);                     /* 0, or -1 when standard input or output is not a terminal */
void tui_end(void);
int tui_getkey(void);
void tui_mouse(int on);                 /* ask the terminal for mouse reports (xterm's modes 1000 and 1006), or not */

/* The grid (user/libtui/screen.c). Everything is clipped to the screen. */
void tui_clear(unsigned char attr);
void tui_put(int row, int col, int ch, unsigned char attr);
int tui_text(int row, int col, const char *s, unsigned char attr);              /* gives the column after it */
int tui_textn(int row, int col, const char *s, int n, unsigned char attr);
int tui_label(int row, int col, const char *s, unsigned char attr, unsigned char key_attr); /* "&File": F in KEY_ATTR */
void tui_fill(int row, int col, int height, int width, int ch, unsigned char attr);
void tui_box(int row, int col, int height, int width, unsigned char attr);   /* a frame of lines, filled inside */
void tui_cursor(int row, int col);      /* where the terminal's cursor rests after tui_flush */
void tui_flush(void);
void tui_invalidate(void);              /* the terminal's screen is unknown: the next flush sends every cell */
int tui_label_key(const char *s);       /* the letter after the "&" of a label, in lower case; 0 when none */
int tui_label_len(const char *s);       /* the label's cells (the "&" takes none) */
unsigned tui_utoa(unsigned long n, char *out);   /* N in decimal at OUT, zero-ended; gives its digits */

/* Widgets (user/libtui/menu.c, dialog.c, list.c). */
typedef struct tui_item_t {
    const char *label;                  /* "&Save" (S is its key); 0: a separator line */
    const char *shortcut;               /* "Ctrl+O", shown at the right; or 0 */
    int command;                        /* what tui_menu_run gives when it is chosen */
} tui_item_t;
typedef struct tui_menu_t {
    const char *title;                  /* "&File" */
    const tui_item_t *items;
    int count;
} tui_menu_t;
void tui_menubar_draw(const tui_menu_t *menus, int count, int chosen);         /* on row 0; CHOSEN -1 for none */
int tui_menu_run(const tui_menu_t *menus, int count, int key);    /* KEY opened it; the command chosen, or 0 */
int tui_menu_key(const tui_menu_t *menus, int count, int key);    /* does KEY open the menu bar? (F10, Esc, Alt+x) */

void tui_status(int row, const char *left, const char *right, unsigned char attr);
void tui_scrollbar(int row, int col, int height, unsigned long total, unsigned long first, unsigned visible);
int tui_message(const char *title, const char *text);            /* text of lines split by "\n"; any key closes */
int tui_choice(const char *title, const char *text, const char *const *buttons, int count);  /* index, -1: Esc */
int tui_yesno(const char *title, const char *text);              /* 1 yes, 0 no, -1 Esc */
int tui_input(const char *title, const char *prompt, char *buf, int size);   /* 1 Enter, 0 Esc; BUF is edited */

typedef struct tui_list_t {
    const char *const *items;
    int count;
    int chosen;                         /* the item chosen (-1 when the list is only read) */
    int top;                            /* the first item shown */
} tui_list_t;
void tui_list_draw(tui_list_t *list, int row, int col, int height, int width);
int tui_list_key(tui_list_t *list, int key, int height);         /* 1 when the key moved the list */
int tui_list_run(const char *title, tui_list_t *list);           /* 1 Enter (list->chosen), 0 Esc */

#endif
