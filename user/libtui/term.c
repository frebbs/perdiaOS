/* user/libtui/term.c: libtui's terminal: its raw mode, its size, its signals, and the bytes that go out to it.
 *
 * Job: tui_init puts the terminal in the raw mode a full-screen program needs (termios, kernel/syscall/sys_tty.inc):
 * ICANON off (a read gives keys as they come, not lines), ECHO off (what is typed is not shown by the kernel), ISIG
 * off (Ctrl+C, Ctrl+\ and Ctrl+Z come as keys, not signals), ICRNL off (Enter is CR); VMIN 1 and VTIME 0, so a read
 * waits for one key and gives its bytes whole. The modes in use before are kept and put back by tui_end. SIGWINCH
 * (a terminal window resized: kernel/fs/pty.inc) and SIGTERM and SIGHUP are caught: their handlers only set a flag,
 * and the read they interrupt (-EINTR: the handlers have no SA_RESTART) lets tui_getkey see it.
 *
 * The bytes for the terminal are gathered in OUT and written in one call when it is full or flushed, so a screen's
 * changes go out in a few writes, not a write a cell.
 */
#include <string.h>
#include <sys.h>
#include "tui_int.h"

#define OUT_SIZE 256
#define WAIT_TENTHS 1                   /* how long a sequence's next byte is waited for */

int tui_rows = TUI_DEFAULT_ROWS, tui_cols = TUI_DEFAULT_COLS;
volatile int tui_resized;
volatile int tui_ended;
int tui_mouse_on;
void (*tui_redraw)(void);

static termios_t saved;                 /* the terminal's modes before tui_init */
static termios_t raw;
static int timed_now;                   /* raw's VMIN and VTIME are those of a timed read */
static char out[OUT_SIZE];
static int out_len;

/* tui_out_flush: write the gathered bytes to standard output, all of them (a short write is written on). */
void tui_out_flush(void)
{
    int done = 0, n;

    while (done < out_len) {
        n = write(STDOUT_FILENO, out + done, (unsigned)(out_len - done));
        if (n <= 0)
            break;                      /* the terminal is gone: nothing to do about it */
        done += n;
    }
    out_len = 0;
}

/* tui_out: add N bytes of S to what goes out. */
void tui_out(const char *s, int n)
{
    while (n-- > 0) {
        if (out_len == OUT_SIZE)
            tui_out_flush();
        out[out_len++] = *s++;
    }
}

/* tui_out_str: add the string S to what goes out. */
void tui_out_str(const char *s)
{
    tui_out(s, (int)strlen(s));
}

/* tui_utoa: N in decimal at OUT, with its zero; gives the number of digits. */
unsigned tui_utoa(unsigned long n, char *out_text)
{
    char digits[11];
    unsigned len = 0, i;

    do {
        digits[len++] = (char)('0' + (int)(n % 10));
        n /= 10;
    } while (n);
    for (i = 0; i < len; i++)
        out_text[i] = digits[len - 1 - i];
    out_text[len] = 0;
    return len;
}

/* tui_out_num: add N in decimal to what goes out. */
void tui_out_num(unsigned n)
{
    char text[8];

    tui_out(text, (int)tui_utoa(n, text));
}

/* on_signal: SIGWINCH, SIGTERM and SIGHUP: note it; tui_getkey acts on it (Watcom passes SIG in AX). */
static void on_signal(int sig)
{
    if (sig == SIGWINCH)
        tui_resized = 1;
    else
        tui_ended = 1;
}

/* catch_signal: SIG goes to on_signal, with no SA_RESTART, so a read it interrupts gives -EINTR. */
static void catch_signal(int sig)
{
    sigaction_t act;

    memset(&act, 0, sizeof act);
    act.handler = (unsigned)on_signal;
    sigaction(sig, &act, 0);
}

/* tui_size: tui_rows and tui_cols from TIOCGWINSZ, the defaults when the terminal does not say, at most the grid's. */
void tui_size(void)
{
    winsize_t size;

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) < 0 || size.row == 0 || size.col == 0) {
        size.row = TUI_DEFAULT_ROWS;
        size.col = TUI_DEFAULT_COLS;
    }
    tui_rows = size.row > TUI_MAX_ROWS ? TUI_MAX_ROWS : size.row;
    tui_cols = size.col > TUI_MAX_COLS ? TUI_MAX_COLS : size.col;
}

/* tui_init: the terminal in raw mode, its size known, the screen cleared; 0, or -1 when standard input or output is
 * not a terminal (TCGETS fails on it). */
int tui_init(void)
{
    if (ioctl(STDIN_FILENO, TCGETS, &saved) < 0 || ioctl(STDOUT_FILENO, TCGETS, &raw) < 0)
        return -1;
    raw = saved;
    raw.lflag &= ~(unsigned long)(ICANON | ECHO | ISIG);
    raw.iflag &= ~(unsigned long)ICRNL;
    raw.cc[VMIN] = 1;
    raw.cc[VTIME] = 0;
    timed_now = 0;
    ioctl(STDIN_FILENO, TCSETSF, &raw);
    catch_signal(SIGWINCH);
    catch_signal(SIGTERM);
    catch_signal(SIGHUP);
    tui_size();
    tui_screen_reset();
    return 0;
}

/* tui_end: the terminal as tui_init found it: the mouse's reports off, the colours normal, the screen cleared with the
 * cursor at its top left, the modes put back. */
void tui_end(void)
{
    if (tui_mouse_on)
        tui_mouse(0);
    tui_out_str("\x1b[0m\x1b[2J\x1b[H");
    tui_out_flush();
    ioctl(STDIN_FILENO, TCSETS, &saved);
}

/* tui_mouse: ask the terminal to report the mouse (ON 1) or to stop: xterm's private modes 1000 (clicks) and 1006
 * (reported as ESC [ < b ; x ; y M). A terminal that knows neither ignores them. */
void tui_mouse(int on)
{
    tui_mouse_on = on;
    tui_out_str(on ? "\x1b[?1000h\x1b[?1006h" : "\x1b[?1006l\x1b[?1000l");
    tui_out_flush();
}

/* set_timed: make the next reads wait for a byte without limit (TIMED 0: VMIN 1), or a tenth of a second at most
 * (TIMED 1: VMIN 0, VTIME 1). */
static void set_timed(int timed)
{
    if (timed == timed_now)
        return;
    timed_now = timed;
    raw.cc[VMIN] = (unsigned char)(timed ? 0 : 1);
    raw.cc[VTIME] = (unsigned char)(timed ? WAIT_TENTHS : 0);
    ioctl(STDIN_FILENO, TCSETS, &raw);
}

static unsigned char in[16];            /* the bytes of the last read not yet taken */
static int in_len, in_next;

/* tui_unread_byte: the byte tui_read_byte gave last is given again by the next call (it is still in IN). */
void tui_unread_byte(void)
{
    if (in_next > 0)
        in_next--;
}

/* tui_read_byte: the next byte from the terminal: from the last read's, or a new read (TIMED: waiting at most a tenth
 * of a second; TUI_READ_NONE when nothing came). TUI_READ_SIGNAL when a signal interrupted the wait, TUI_READ_END at the
 * end of the input (a terminal that hung up). */
int tui_read_byte(int timed)
{
    int n;

    if (in_next < in_len)
        return in[in_next++];
    set_timed(timed);
    n = read(STDIN_FILENO, in, sizeof in);
    if (n == -EINTR)
        return TUI_READ_SIGNAL;
    if (n == 0 && timed)
        return TUI_READ_NONE;
    if (n <= 0)
        return TUI_READ_END;
    in_len = n;
    in_next = 1;
    return in[0];
}
