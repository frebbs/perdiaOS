/* user/libtui/keys.c: the keys typed at the terminal, decoded from its bytes: tui_getkey.
 *
 * Job: a terminal sends a key with a character as that byte, and a key without one as an ESCAPE SEQUENCE. perdiaOS's
 * terminals send the console's set (kernel/console.inc, console_esc_final and console_esc_tilde): ESC [ A to D for
 * the arrows, ESC [ H and F (or 1 ~ and 4 ~) for Home and End, ESC [ 2 ~, 3 ~, 5 ~, 6 ~ for Insert, Delete, Page Up
 * and Page Down, ESC [ P to S for F1 to F4. Other terminals (one on the serial line) may send xterm's: ESC O and a
 * letter, ESC [ n ~ for F1 to F12 (11-15, 17-21, 23, 24), a key with a modifier as ESC [ 1 ; m A; the Linux console's
 * ESC [ [ A to E for F1 to F5. A terminal sends Alt+x as ESC x. The modifiers are not kept: Ctrl+Up is Up.
 *
 * Telling the Esc key from a sequence's start: perdiaOS gives a key's bytes whole in one read, and another terminal
 * sends them together, so a byte that is not there within a tenth of a second (tui_read_byte's timed wait) is not part
 * of the sequence: an ESC alone is the Esc key. Esc then a letter typed quickly reads as Alt+letter, which in a
 * menu bar does what the letter would have done after Esc.
 *
 * MOUSE REPORTS, once tui_mouse(1) asked for them: xterm's SGR form, ESC [ < b ; x ; y M (pressed) or m (released),
 * x and y counted from 1, b the button (0 left, 1 middle, 2 right; 64 and 65 the wheel; 32 added while moving, 4, 8
 * and 16 for Shift, Alt and Ctrl, which are dropped); and the window server's own click, GS (1Dh), 33 + the column,
 * 33 + the row (user/wm/term_mouse.inc). Each press becomes TUI_KEY_MOUSE with tui_mouse_event filled in; releases and
 * drags are read and dropped (mouse_key).
 */
#include "tui_int.h"

#define CSI_PARAMS 4

tui_mouse_t tui_mouse_event;

/* tilde_key: the key of ESC [ N ~. */
static int tilde_key(int n)
{
    static const unsigned char fkeys[] = { 11, 12, 13, 14, 15, 17, 18, 19, 20, 21, 23, 24 };
    int i;

    switch (n) {
    case 1: case 7: return TUI_KEY_HOME;
    case 2: return TUI_KEY_INSERT;
    case 3: return TUI_KEY_DELETE;
    case 4: case 8: return TUI_KEY_END;
    case 5: return TUI_KEY_PGUP;
    case 6: return TUI_KEY_PGDN;
    }
    for (i = 0; i < (int)sizeof fkeys; i++)
        if (fkeys[i] == n)
            return TUI_KEY_F(i + 1);
    return TUI_KEY_NONE;
}

/* letter_key: the key of ESC [ C or ESC O C (C a letter). */
static int letter_key(int c)
{
    switch (c) {
    case 'A': return TUI_KEY_UP;
    case 'B': return TUI_KEY_DOWN;
    case 'C': return TUI_KEY_RIGHT;
    case 'D': return TUI_KEY_LEFT;
    case 'H': return TUI_KEY_HOME;
    case 'F': return TUI_KEY_END;
    case 'P': return TUI_KEY_F(1);
    case 'Q': return TUI_KEY_F(2);
    case 'R': return TUI_KEY_F(3);
    case 'S': return TUI_KEY_F(4);
    }
    return TUI_KEY_NONE;
}

/* mouse_key: TUI_KEY_MOUSE for a report of BUTTON at the 1-based X and Y, PRESS 1 or 0; TUI_KEY_NONE for a move or a
 * release. Decided 2026-12-10 (step/term-mouse): a release is dropped here, since every press comes with one: a
 * dialog that any key closes would close at the release of the click that opened it, and nothing in libtui or edit
 * acts on a release. */
static int mouse_key(int button, int x, int y, int press)
{
    if ((button & 32) || !press)
        return TUI_KEY_NONE;            /* a move with a button held, or a release: not used */
    button &= ~(4 | 8 | 16);
    tui_mouse_event.button = button;
    tui_mouse_event.press = press;
    tui_mouse_event.col = x - 1;
    tui_mouse_event.row = y - 1;
    return TUI_KEY_MOUSE;
}

/* csi: the rest of ESC [ ...: numbers split by ";", maybe "<" first (a mouse report), and a final byte. */
static int csi(void)
{
    int params[CSI_PARAMS];
    int count = 0, mark = 0, c, i;

    for (i = 0; i < CSI_PARAMS; i++)
        params[i] = 0;
    c = tui_read_byte(1);
    if (c == '[') {                     /* the Linux console's F1-F5: ESC [ [ A to E */
        c = tui_read_byte(1);
        return c >= 'A' && c <= 'E' ? TUI_KEY_F(c - 'A' + 1) : TUI_KEY_NONE;
    }
    if (c == '<' || c == '?') {
        mark = c;
        c = tui_read_byte(1);
    }
    for (;;) {
        if (c < 0)
            return TUI_KEY_NONE;        /* cut short */
        if (c >= '0' && c <= '9') {
            if (count == 0)
                count = 1;
            if (count <= CSI_PARAMS)
                params[count - 1] = params[count - 1] * 10 + (c - '0');
        } else if (c == ';') {
            if (count == 0)
                count = 1;
            count++;
        } else
            break;
        c = tui_read_byte(1);
    }
    if (mark == '<' && (c == 'M' || c == 'm'))
        return mouse_key(params[0], params[1], params[2], c == 'M');
    if (mark)
        return TUI_KEY_NONE;
    if (c == '~')
        return tilde_key(params[0]);
    return letter_key(c);
}

/* escape: what follows an ESC: a sequence, Alt and a character, or nothing (the Esc key). */
static int escape(void)
{
    int c = tui_read_byte(1);

    if (c == TUI_READ_NONE || c == TUI_READ_END)
        return TUI_KEY_ESC;
    if (c == TUI_READ_SIGNAL)
        return TUI_KEY_ESC;
    if (c == '[')
        return csi();
    if (c == 'O') {
        c = tui_read_byte(1);
        if (c < 0)
            return TUI_ALT('o');
        return letter_key(c);
    }
    if (c < 0x20 || c >= 0x7f) {        /* Esc, then another key typed at once (Ctrl+X): both are keys */
        tui_unread_byte();
        return TUI_KEY_ESC;
    }
    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    return TUI_ALT(c);
}

/* window_click: the window server's report after its GS: 33 + the column, 33 + the row; a left button's press. */
static int window_click(void)
{
    int x = tui_read_byte(1), y;

    if (x < 33)
        return TUI_KEY_NONE;
    y = tui_read_byte(1);
    if (y < 33)
        return TUI_KEY_NONE;
    return mouse_key(TUI_MOUSE_LEFT, x - 32, y - 32, 1);
}

/* tui_getkey: wait for the next key and give it (the file's header and tui.h: TUI_KEY_*). A change of the terminal's
 * size gives TUI_KEY_RESIZE, with tui_rows and tui_cols new and the screen to be drawn whole; SIGTERM, SIGHUP or the
 * end of the input give TUI_KEY_EOF. */
int tui_getkey(void)
{
    int c, key;

    for (;;) {
        if (tui_ended)
            return TUI_KEY_EOF;
        if (tui_resized) {
            tui_resized = 0;
            tui_size();
            tui_screen_reset();
            return TUI_KEY_RESIZE;
        }
        c = tui_read_byte(0);
        if (c == TUI_READ_SIGNAL || c == TUI_READ_NONE)
            continue;
        if (c == TUI_READ_END)
            return TUI_KEY_EOF;
        if (c == 0x1b)
            key = escape();
        else if (c == 0x1d && tui_mouse_on)
            key = window_click();
        else if (c == 0x7f || c == 8)
            key = TUI_KEY_BACKSPACE;
        else if (c == 10 || c == 13)
            key = TUI_KEY_ENTER;
        else
            key = c;
        if (key != TUI_KEY_NONE)
            return key;
    }
}
