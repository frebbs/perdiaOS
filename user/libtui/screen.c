/* user/libtui/screen.c: the grid of cells a program draws into, and its flush to the terminal.
 *
 * Job: CELLS is the screen the program wants, SHOWN the one the terminal has (as far as libtui knows: what it sent
 * since the last clear). A cell is a word: the character in the low byte, the attribute (foreground | background << 4,
 * ANSI's colour numbers) in the high one. Drawing changes only CELLS; tui_flush walks the rows and sends each cell that
 * differs from SHOWN: ESC [ row ; col H when the terminal's cursor is not already there (after a cell it is on the
 * next), ESC [ ... m when the colours change, then the character. The grids are TUI_MAX_ROWS x TUI_MAX_COLS (9 600
 * bytes for both) whatever the terminal's size, in the program's bss: no allocation, nothing to fail.
 *
 * The colours go out as ESC [ 22 ; 3f ; 4b m for the dark eight (22 takes "bright" off: kernel/ansi.inc keeps the
 * bright bit through 30-37) and ESC [ 9f ; 10b m for the bright ones, at most three numbers (the terminals keep four).
 * A character below 20h or 7Fh would be taken by the terminal as a control: it is shown as "?". The cell in the last
 * column of the last row is never sent: writing it would move the cursor past the end and scroll the screen.
 */
#include "tui_int.h"

#define CELL(ch, attr) ((unsigned short)((unsigned char)(ch) | ((unsigned short)(attr) << 8)))
#define NO_CELL 0xFFFFu                 /* a cell the terminal's copy does not know */
#define AT(row, col) ((row) * TUI_MAX_COLS + (col))

static unsigned short cells[TUI_MAX_ROWS * TUI_MAX_COLS];
static unsigned short shown[TUI_MAX_ROWS * TUI_MAX_COLS];
static int cursor_row, cursor_col;      /* where tui_flush leaves the cursor */

/* tui_screen_reset: clear the terminal in the normal colours and know it is blank; the program's grid is cleared too. */
void tui_screen_reset(void)
{
    unsigned i;
    unsigned short blank = CELL(' ', TUI_A_NORMAL);

    tui_out_str("\x1b[22;37;40m\x1b[2J");
    tui_out_flush();
    for (i = 0; i < TUI_MAX_ROWS * TUI_MAX_COLS; i++)
        shown[i] = cells[i] = blank;
}

/* tui_invalidate: the terminal's screen is not what libtui sent (another program wrote on it): it is cleared, and the
 * next flush sends every cell of the program's grid that is not blank. */
void tui_invalidate(void)
{
    unsigned i;
    unsigned short blank = CELL(' ', TUI_A_NORMAL);

    tui_out_str("\x1b[22;37;40m\x1b[2J");
    tui_out_flush();
    for (i = 0; i < TUI_MAX_ROWS * TUI_MAX_COLS; i++)
        shown[i] = blank;
}

/* tui_clear: every cell blank in ATTR. */
void tui_clear(unsigned char attr)
{
    tui_fill(0, 0, tui_rows, tui_cols, ' ', attr);
}

/* tui_put: one cell: character CH (a byte of code page 437) in ATTR at ROW, COL; nothing when outside the screen. */
void tui_put(int row, int col, int ch, unsigned char attr)
{
    if (row < 0 || col < 0 || row >= tui_rows || col >= tui_cols)
        return;
    cells[AT(row, col)] = CELL(ch, attr);
}

/* tui_textn: at most N characters of S (it may end sooner, at its zero) from ROW, COL in ATTR; gives the column after
 * them. */
int tui_textn(int row, int col, const char *s, int n, unsigned char attr)
{
    while (n-- > 0 && *s)
        tui_put(row, col++, (unsigned char)*s++, attr);
    return col;
}

/* tui_text: the string S from ROW, COL in ATTR; gives the column after it. */
int tui_text(int row, int col, const char *s, unsigned char attr)
{
    return tui_textn(row, col, s, 0x7FFF, attr);
}

/* tui_label: a label such as "&File" from ROW, COL: the "&" is not shown and the letter after it is in KEY_ATTR;
 * gives the column after it. */
int tui_label(int row, int col, const char *s, unsigned char attr, unsigned char key_attr)
{
    for (; *s; s++) {
        if (*s == '&' && s[1]) {
            s++;
            tui_put(row, col++, (unsigned char)*s, key_attr);
        } else
            tui_put(row, col++, (unsigned char)*s, attr);
    }
    return col;
}

/* tui_label_key: a label's key: the letter after its "&", in lower case; 0 when it has none. */
int tui_label_key(const char *s)
{
    for (; *s; s++)
        if (*s == '&' && s[1])
            return s[1] >= 'A' && s[1] <= 'Z' ? s[1] + ('a' - 'A') : (unsigned char)s[1];
    return 0;
}

/* tui_label_len: the cells a label takes: its characters but the "&". */
int tui_label_len(const char *s)
{
    int n = 0;

    for (; *s; s++)
        if (*s != '&' || !s[1])
            n++;
    return n;
}

/* tui_fill: HEIGHT rows of WIDTH cells from ROW, COL, each CH in ATTR. */
void tui_fill(int row, int col, int height, int width, int ch, unsigned char attr)
{
    int r, c;

    for (r = row; r < row + height; r++)
        for (c = col; c < col + width; c++)
            tui_put(r, c, ch, attr);
}

/* tui_box: a frame of single lines in ATTR around HEIGHT x WIDTH cells from ROW, COL (the frame included), blank inside
 * in the same colours. */
void tui_box(int row, int col, int height, int width, unsigned char attr)
{
    int r;

    tui_fill(row, col, height, width, ' ', attr);
    tui_fill(row, col + 1, 1, width - 2, TUI_CH_HLINE, attr);
    tui_fill(row + height - 1, col + 1, 1, width - 2, TUI_CH_HLINE, attr);
    for (r = row + 1; r < row + height - 1; r++) {
        tui_put(r, col, TUI_CH_VLINE, attr);
        tui_put(r, col + width - 1, TUI_CH_VLINE, attr);
    }
    tui_put(row, col, TUI_CH_TL, attr);
    tui_put(row, col + width - 1, TUI_CH_TR, attr);
    tui_put(row + height - 1, col, TUI_CH_BL, attr);
    tui_put(row + height - 1, col + width - 1, TUI_CH_BR, attr);
}

/* tui_cursor: where the terminal's cursor is left by the next flush (the place of the text being typed). */
void tui_cursor(int row, int col)
{
    cursor_row = row;
    cursor_col = col;
}

/* move: ESC [ ROW+1 ; COL+1 H. */
static void move(int row, int col)
{
    tui_out_str("\x1b[");
    tui_out_num((unsigned)row + 1);
    tui_out(";", 1);
    tui_out_num((unsigned)col + 1);
    tui_out("H", 1);
}

/* colours: ESC [ ... m for ATTR (the file's header). */
static void colours(unsigned char attr)
{
    int fg = attr & 15, bg = attr >> 4;

    tui_out_str(fg < 8 ? "\x1b[22;3" : "\x1b[9");
    tui_out_num((unsigned)(fg & 7));
    tui_out_str(bg < 8 ? ";4" : ";10");
    tui_out_num((unsigned)(bg & 7));
    tui_out("m", 1);
}

/* tui_flush: send the cells that changed since the last flush (the file's header), then put the cursor in its place. */
void tui_flush(void)
{
    int row, col, at_row = -1, at_col = -1, attr = -1;
    unsigned i;
    char ch;

    for (row = 0; row < tui_rows; row++) {
        for (col = 0; col < tui_cols; col++) {
            i = AT(row, col);
            if (cells[i] == shown[i] || (row == tui_rows - 1 && col == tui_cols - 1))
                continue;
            if (row != at_row || col != at_col)
                move(row, col);
            if ((cells[i] >> 8) != attr) {
                attr = cells[i] >> 8;
                colours((unsigned char)attr);
            }
            ch = (char)(cells[i] & 0xFF);
            if ((unsigned char)ch < 0x20 || ch == 0x7f)
                ch = '?';
            tui_out(&ch, 1);
            shown[i] = cells[i];
            at_row = row;
            at_col = col + 1;
            if (at_col == tui_cols)
                at_row = -1;            /* the terminal wrapped to the next row: say where again */
        }
    }
    move(cursor_row, cursor_col);
    tui_out_flush();
}
