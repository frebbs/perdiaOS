/* user/bin/edit.c: /bin/edit, the text editor of the terminal: nano's keys, menus, undo, search, syntax colours.
 *
 * Job: edit FILE in whatever terminal it runs in (the console, a terminal window, a serial terminal), as nano does,
 * with a text-UI look (PLAN.md, "the applications after the desktop session"): a menu bar (F10, Esc, or Alt and a
 * menu's letter), dialogs, line numbers, a scroll bar, a status line. The screen and the keys are libtui's
 * (user/include/tui.h); the text, its undo and its search are libtext's (user/include/textbuf.h), which a windowed
 * editor shares, and so is the colouring of source files (user/include/syntax.h); user/edit/ has the drawing and the
 * commands. The keys are nano's core ones:
 *   Ctrl+O save  Ctrl+X quit  Ctrl+W find  Ctrl+\ replace  Ctrl+K cut a line  Ctrl+U paste  Ctrl+G help
 *   Ctrl+Z undo  Ctrl+Y redo  Ctrl+_ go to a line  (and Ctrl+S save without asking, F3 find again, Ctrl+A and Ctrl+E
 *   the line's ends)
 * Ctrl+X always ends the program, asking first whether to save changes, and the terminal is given back as it was
 * (tui_end: its modes, the screen cleared). If the terminal hangs up or SIGTERM comes, changes not saved go to
 * FILE.save.
 *
 * MEMORY: a program is one 64 KB segment (docs/C.md). The code, the screen's two grids (9 600 bytes) and the stack
 * take part of it; the history of edits takes HISTORY_SIZE bytes; the text takes the largest block malloc can give
 * after that (about 24 KB), less TYPE_ROOM kept free for typing when a file is read. A file larger than that is
 * refused before the screen is touched, with its size and the limit (status 1).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys.h>
#include "../edit/edit.h"

#define HISTORY_SIZE 4096
#define TYPE_ROOM 1024                  /* bytes left free for typing in a file just read */
#define TEXT_MOST 0xB000u               /* the largest text block asked of malloc first */
#define TEXT_STEP 512
#define TEXT_LEAST 4096

enum { C_SAVE = 1, C_SAVE_AS, C_QUIT, C_UNDO, C_REDO, C_CUT, C_PASTE, C_FIND, C_FIND_AGAIN, C_REPLACE, C_GOTO,
       C_HELP, C_ABOUT };

static const tui_item_t file_items[] = {
    { "&Save", "Ctrl+S", C_SAVE }, { "Save &as...", "Ctrl+O", C_SAVE_AS }, { 0, 0, 0 }, { "&Quit", "Ctrl+X", C_QUIT } };
static const tui_item_t edit_items[] = {
    { "&Undo", "Ctrl+Z", C_UNDO }, { "&Redo", "Ctrl+Y", C_REDO }, { 0, 0, 0 },
    { "&Cut line", "Ctrl+K", C_CUT }, { "&Paste", "Ctrl+U", C_PASTE } };
static const tui_item_t search_items[] = {
    { "&Find...", "Ctrl+W", C_FIND }, { "Find &again", "F3", C_FIND_AGAIN }, { "&Replace...", "Ctrl+\\", C_REPLACE },
    { "&Go to line...", "Ctrl+_", C_GOTO } };
static const tui_item_t help_items[] = { { "&Keys", "Ctrl+G", C_HELP }, { "&About edit", 0, C_ABOUT } };
const tui_menu_t edit_menus[] = {
    { "&File", file_items, 4 }, { "&Edit", edit_items, 5 }, { "&Search", search_items, 4 }, { "&Help", help_items, 2 } };
const int edit_menu_count = 4;

text_t text;
char name[EDIT_NAME_MAX];
unsigned cur, want, top, left, mark_pos, mark_len;
int lang;
char message[80];

static int last_edit = -1;              /* what the last key did: KEY_TYPE, KEY_ERASE, the cut, or -1 */
static unsigned last_cur;               /* where the cursor was after it */
#define KEY_TYPE 1
#define KEY_ERASE 2
#define KEY_CUT 3

/* load: read PATH into the text: 0; 1 for a file not there (a new one); -1 when it cannot be edited (said). */
static int load(const char *path)
{
    stat_t st;
    int fd, got;
    unsigned limit = text.size - TYPE_ROOM;

    if (stat(path, &st) < 0)
        return 1;
    if (S_ISDIR(st.mode)) {
        fprintf(stderr, "edit: %s: Is a directory\n", path);
        return -1;
    }
    if (st.size > limit) {
        fprintf(stderr, "edit: %s is %lu bytes: edit holds files of up to %u bytes\n", path, st.size, limit);
        return -1;
    }
    fd = open(path, O_RDONLY, 0);
    got = fd < 0 ? fd : text_read(&text, fd);
    if (fd >= 0)
        close(fd);
    if (got < 0) {
        fprintf(stderr, "edit: %s: %s\n", path, strerror(-got));
        return -1;
    }
    return 0;
}

/* quit: end the program if the text is saved, or once asked: 1 when it may end. */
static int quit(void)
{
    static const char *const answers[] = { "&Yes", "&No", "&Cancel" };
    char question[EDIT_NAME_MAX + 32];
    int answer;

    if (!text_modified(&text))
        return 1;
    strcpy(question, "Save the changes to ");
    strcpy(question + strlen(question), name[0] ? name : "the new file");
    strcpy(question + strlen(question), "?");
    answer = tui_choice("Quit", question, answers, 3);
    if (answer == 1)
        return 1;
    return answer == 0 && cmd_save(0);
}

/* rescue: the terminal is gone (or SIGTERM): changes not saved are written to NAME.save. */
static void rescue(void)
{
    char path[EDIT_NAME_MAX + 8];
    int fd;

    if (!text_modified(&text))
        return;
    strcpy(path, name[0] ? name : "edit");
    strcpy(path + strlen(path), ".save");
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        text_write(&text, fd);
        close(fd);
    }
}

/* edit_begin: before an edit of kind KIND: a new step for undo unless it continues the last one where it ended. */
static void edit_begin(int kind)
{
    if (kind != last_edit || cur != last_cur)
        text_mark(&text);
    last_edit = kind;
}

/* insert: N bytes of S typed at the cursor. */
static void insert(const char *s, unsigned n)
{
    if (text_insert(&text, cur, s, n) < 0) {
        view_say("The file is full: no room for more text", 0);
        return;
    }
    cur += n;
}

/* newline: Enter: a newline and the indentation of the line it ends (its leading spaces and tabs). */
static void newline(void)
{
    char indent[41];
    unsigned start = text_line_start(&text, text_line_of(&text, cur)), n = 1;

    indent[0] = '\n';
    while (n < sizeof indent && start + n - 1 < cur
           && (text_at(&text, start + n - 1) == ' ' || text_at(&text, start + n - 1) == '\t')) {
        indent[n] = (char)text_at(&text, start + n - 1);
        n++;
    }
    text_mark(&text);
    insert(indent, n);
    text_mark(&text);
}

/* command: a command of the menus (and of the keys that have one). Gives 1 when the program is to end. */
static int command(int c)
{
    unsigned at;

    switch (c) {
    case C_SAVE: cmd_save(0); break;
    case C_SAVE_AS: cmd_save(1); break;
    case C_QUIT: return quit();
    case C_UNDO:
        if (text_undo(&text, &at))
            cur = at;
        else
            view_say("Nothing to undo", 0);
        break;
    case C_REDO:
        if (text_redo(&text, &at))
            cur = at;
        else
            view_say("Nothing to redo", 0);
        break;
    case C_CUT: cmd_cut(last_edit == KEY_CUT); last_edit = KEY_CUT; return 0;
    case C_PASTE: cmd_paste(); break;
    case C_FIND: cmd_find(0); break;
    case C_FIND_AGAIN: cmd_find(1); break;
    case C_REPLACE: cmd_replace(); break;
    case C_GOTO: cmd_goto(); break;
    case C_HELP: cmd_help(); break;
    case C_ABOUT:
        tui_message("About edit", "edit: the text editor of perdiaOS.\nIts keys are nano's: Ctrl+G lists them.\n"
                    "man edit says more.");
        break;
    }
    last_edit = -1;
    return 0;
}

/* key_command: the command a key gives, or 0 (Ctrl+\ is 1Ch, Ctrl+_ 1Fh: Ctrl+Shift+-). */
static int key_command(int key)
{
    switch (key) {
    case TUI_CTRL('O'): return C_SAVE_AS;      /* nano's: the name is asked, the file's offered */
    case TUI_CTRL('S'): return C_SAVE;
    case TUI_CTRL('X'): return C_QUIT;
    case TUI_CTRL('Z'): return C_UNDO;
    case TUI_CTRL('Y'): return C_REDO;
    case TUI_CTRL('K'): return C_CUT;
    case TUI_CTRL('U'): return C_PASTE;
    case TUI_CTRL('W'): return C_FIND;
    case TUI_KEY_F(3): return C_FIND_AGAIN;
    case 0x1c: return C_REPLACE;
    case 0x1f: return C_GOTO;
    case TUI_CTRL('G'): case TUI_KEY_F(1): return C_HELP;
    }
    return 0;
}

/* move: a key that moves the cursor; 1 when KEY was one. */
static int move(int key)
{
    unsigned line = text_line_of(&text, cur), length = text_length(&text), height = (unsigned)view_height();

    switch (key) {
    case TUI_KEY_LEFT: if (cur > 0) cur--; break;
    case TUI_KEY_RIGHT: if (cur < length) cur++; break;
    case TUI_KEY_HOME: case TUI_CTRL('A'): cur = text_line_start(&text, line); break;
    case TUI_KEY_END: case TUI_CTRL('E'): cur = text_line_end(&text, cur); break;
    case TUI_KEY_UP: if (line > 0) cur = view_pos_at(line - 1, want); return 1;
    case TUI_KEY_DOWN: if (line + 1 < text_lines(&text)) cur = view_pos_at(line + 1, want); return 1;
    case TUI_KEY_PGUP:
        line = line > height ? line - height : 0;
        top = top > height ? top - height : 0;
        cur = view_pos_at(line, want);
        return 1;
    case TUI_KEY_PGDN:
        line = line + height < text_lines(&text) ? line + height : text_lines(&text) - 1;
        top += height;
        if (top > line)
            top = line;
        cur = view_pos_at(line, want);
        return 1;
    case TUI_ALT('\\'): cur = 0; break;
    case TUI_ALT('/'): cur = length; break;
    default: return 0;
    }
    want = view_col(cur);
    return 1;
}

/* key: act on one key; 1 when the program is to end. */
static int key(int k)
{
    char c;

    if (k == TUI_KEY_RESIZE)
        return 0;
    if (tui_menu_key(edit_menus, edit_menu_count, k) || (k == TUI_KEY_MOUSE && tui_mouse_event.row == 0
                                                        && tui_mouse_event.press))
        return command(tui_menu_run(edit_menus, edit_menu_count, k));
    if (key_command(k))
        return command(key_command(k));
    if (move(k)) {
        last_edit = -1;
        return 0;
    }
    if (k == TUI_KEY_MOUSE) {
        if (tui_mouse_event.button == TUI_MOUSE_WHEEL_UP || tui_mouse_event.button == TUI_MOUSE_WHEEL_DOWN)
            move(tui_mouse_event.button == TUI_MOUSE_WHEEL_UP ? TUI_KEY_UP : TUI_KEY_DOWN);
        else if (tui_mouse_event.press && !view_bar(tui_mouse_event.row, tui_mouse_event.col))
            view_click(tui_mouse_event.row, tui_mouse_event.col);
        last_edit = -1;
        return 0;
    }
    if (k == TUI_KEY_ENTER) {
        newline();
        last_edit = -1;
    } else if (k == TUI_KEY_BACKSPACE) {
        if (cur > 0) {
            edit_begin(KEY_ERASE);
            text_delete(&text, --cur, 1);
        }
    } else if (k == TUI_KEY_DELETE) {
        edit_begin(KEY_ERASE);
        text_delete(&text, cur, 1);
    } else if (k == TUI_KEY_TAB || (k >= 0x20 && k <= 0xFF && k != 0x7f)) {
        c = (char)k;
        edit_begin(KEY_TYPE);
        insert(&c, 1);
    } else
        return 0;
    want = view_col(cur);
    last_cur = cur;
    return 0;
}

/* main: edit [FILE]. */
int main(int argc, char **argv)
{
    unsigned size = TEXT_MOST;
    char *block;
    unsigned char *history = malloc(HISTORY_SIZE);
    int got = 1, k;

    while ((block = malloc(size)) == 0 && size >= TEXT_LEAST + TEXT_STEP)
        size -= TEXT_STEP;              /* the largest block the segment has room for */
    if (!block || !history) {
        fprintf(stderr, "edit: no memory for the text\n");
        return 1;
    }
    text_init(&text, block, size, history, HISTORY_SIZE);
    if (argc > 2 || (argc == 2 && argv[1][0] == '-')) {
        fprintf(stderr, "usage: edit [FILE]\n");
        return 2;
    }
    if (argc == 2) {
        if (strlen(argv[1]) >= EDIT_NAME_MAX) {
            fprintf(stderr, "edit: the file's name is too long\n");
            return 1;
        }
        strcpy(name, argv[1]);
        got = load(name);
        if (got < 0)
            return 1;
        lang = syntax_of(name);
        if (lang == SYN_NONE && text_length(&text) > 1 && text_at(&text, 0) == '#' && text_at(&text, 1) == '!')
            lang = SYN_SH;
    }
    if (tui_init() < 0) {
        fprintf(stderr, "edit: standard input and output must be a terminal\n");
        return 1;
    }
    tui_redraw = view_draw;
    tui_mouse(1);
    if (got == 1)
        view_say(name[0] ? "New file" : "Ctrl+G: the keys   F10: the menus", 0);
    for (;;) {
        view_follow();
        view_draw();
        tui_flush();
        k = tui_getkey();
        message[0] = 0;
        mark_len = 0;
        if (k == TUI_KEY_EOF) {
            rescue();
            break;
        }
        if (key(k))
            break;
    }
    tui_end();
    return 0;
}
