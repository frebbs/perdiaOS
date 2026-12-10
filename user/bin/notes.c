/* user/bin/notes.c: /bin/notes (on the applications disk: /apps/bin/notes), the text editor in a window.
 *
 * Job: edit a text file in a graphical window, in both sessions (a tile of any size, or a window resized by hand),
 * with the mouse and the keys a person knows from other systems (PLAN.md, "the applications after the desktop
 * session": (2), the windowed editor). The text, its undo and its search are libtext's (user/include/textbuf.h), the
 * same as /bin/edit's, and so are the colours of source files (syntax.h: assembly, C, shell, configuration). The
 * window is libui's (user/include/ui.h): a row of buttons at the top (New, Open, Save, Save as, Find, Replace; those
 * that would not fit a narrow window are left out, and their keys still work), the text area (user/notes/view.c), the
 * bar for questions (user/notes/bar.c), and the status line.
 *
 * Decided 2026-12-10 (step notes): the multi-line text area is the program's own C, not a libui widget. libui is a
 * shared library in assembly with no variables, and a text area needs libtext's buffer, a static C library the shared
 * one cannot call; a widget would have to keep a text of its own, or call back into the program, which a library in
 * another segment cannot do (docs/APPLICATIONS.md, ui_run). So the area is a UI_KIND_SPACE the program draws, as the
 * games' boards are; a second windowed program that edits text would share user/notes/view.c as a static library.
 *
 * The keys: the arrows, Home and End (the line's ends; with Ctrl the text's), Page Up and Page Down move the caret;
 * with Shift they select. Ctrl+A selects all; Ctrl+C, Ctrl+X and Ctrl+V copy, cut and paste through a clipboard of the
 * program's own (CLIP_SIZE bytes); Ctrl+Z and Ctrl+Y undo and redo; Ctrl+F finds, F3 finds again, Ctrl+H replaces;
 * Ctrl+S saves, Ctrl+Shift+S saves as, Ctrl+O opens, Ctrl+N starts a new text; Ctrl+L shows or hides the line
 * numbers; Ctrl+Q quits, asking first whether to save changes (so do New and Open). Esc drops the selection. Typing
 * replaces the selection; Enter keeps the line's indentation. libui gives a program Tab while no widget has the focus
 * when it asks (UI_STATE_TAB), so Tab types a tab. Alt+Q (the window server's close) cannot wait for an answer (the
 * program is killed two seconds later): changes not saved go to FILE.save, as /bin/edit's do when its terminal goes.
 *
 * MEMORY: a program is one 64 KB segment (docs/C.md): the code, the stack, HISTORY_SIZE bytes of undo, the clipboard,
 * and the largest block malloc gives after them for the text; a file must leave TYPE_ROOM of it free for typing. A
 * larger file is refused (on the command line before the window opens, with its size and the limit; from Open in a
 * message box).
 *
 * -v tells the state on standard output after every change ("notes: Ln 2, Col 5, sel 3-7, 2 lines, 20 bytes, top 0"), the
 * area's place at each layout, and each file written: the tests read it on the serial line.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys.h>
#include "../notes/notes.h"

#define HISTORY_SIZE 4096
#define CLIP_SIZE 4096                  /* the clipboard's most bytes */
#define TYPE_ROOM 1024                  /* bytes left free for typing in a file just read */
#define TEXT_MOST 0xB000u               /* the largest text block asked of malloc first */
#define TEXT_STEP 512
#define TEXT_LEAST 4096
#define CODE_F3 0x3D

ui_widget_t widgets[] = {
    UI_VBOX(8, 4, 0, 0),
        UI_HBOX(0, 8, 0, 3),            /* the buttons */
            UI_BUTTON("New", 0, 0, 0),
            UI_BUTTON("Open", 0, 0, 0),
            UI_BUTTON("Save", 0, 0, 0),
            UI_BUTTON("Save as", 0, 0, 0),
            UI_BUTTON("Find", 0, 0, 0),
            UI_BUTTON("Replace", 0, 0, 0),
        UI_END,
        UI_SPACE(0, 0),                 /* the text area */
        UI_HBOX(0, 8, 0, 3),            /* the bar (bar.c): a prompt, a field, three buttons */
            UI_LABEL(0, UI_TEXT, 0, 6),
            UI_FIELD(0, 0, 0),
            UI_BUTTON(0, 6, 0, 0),
            UI_BUTTON(0, 6, 0, 0),
            UI_BUTTON(0, 8, 0, 0),
        UI_END,
        UI_HBOX(0, 8, 0, 3),            /* its second row: the replacement */
            UI_LABEL("With:", UI_TEXT, 0, 6),
            UI_FIELD(0, 0, 0),
            UI_BUTTON("Replace", 9, 0, 0),
            UI_BUTTON("All", 6, 0, 0),
        UI_END,
        UI_HBOX(0, 8, 0, 2),            /* the status line */
            UI_LABEL(0, UI_TEXT, 0, 0),
            UI_LABEL(0, UI_TEXT, UI_RIGHT, 14),
        UI_END,
    UI_END
};
/* The buttons a narrow window leaves out, the first first. */
static ui_widget_t *const optional[] = { W_REPLACE, W_SAVE_AS, W_NEW };
#define OPTIONAL (sizeof optional / sizeof optional[0])

ui_t ui;
text_t text;
char name[NOTES_NAME_MAX];
unsigned cur, anchor, want, top, left;
int lang, numbers = 1, verbose, closing, full_due;
char said[NOTES_SAY_MAX];
unsigned char said_colour;

static char *clip;                      /* the clipboard */
static unsigned clip_len;
static char why[NOTES_NAME_MAX + 64];   /* why a file could not be read */
static int lost;                        /* the text was emptied by a read that failed */
static int last_edit = -1;              /* what the last key did: KEY_TYPE, KEY_ERASE, or -1 */
static unsigned last_cur;               /* where the caret was after it */
#define KEY_TYPE 1
#define KEY_ERASE 2

/* ---- Small things the files share ---- */

static void say_in(unsigned char colour, const char *a, const char *b)
{
    unsigned n = 0;

    while (*a && n < sizeof said - 1)
        said[n++] = *a++;
    while (b && *b && n < sizeof said - 1)
        said[n++] = *b++;
    said[n] = 0;
    said_colour = colour;
}

void say(const char *a, const char *b)
{
    say_in(UI_TEXT, a, b);
}

void say_error(const char *a, const char *b)
{
    say_in(UI_ERROR, a, b);
}

unsigned sel_start(void)
{
    return cur < anchor ? cur : anchor;
}

unsigned sel_end(void)
{
    return cur > anchor ? cur : anchor;
}

int edit_insert(unsigned pos, const char *s, unsigned n)
{
    unsigned lines = text_lines(&text), line = text_line_of(&text, pos);

    if (text_insert(&text, pos, s, n) < 0) {
        say_error("The text is full: no room for more", 0);
        return -1;
    }
    view_mark_lines(line, text_lines(&text) != lines);
    return 0;
}

void edit_delete(unsigned pos, unsigned n)
{
    unsigned lines = text_lines(&text), line = text_line_of(&text, pos);

    text_delete(&text, pos, n);
    view_mark_lines(line, text_lines(&text) != lines);
}

/* ---- The window ---- */

/* toolbar_fit: leave out the buttons a narrow window has no room for (OPTIONAL's first first); 1 when that
 * changed (the window is then laid out again). */
static int toolbar_fit(void)
{
    int inner = (int)(ui.win.w & ~7u) - 2 * 8, share = 0, most, n, k, changed = 0;
    unsigned i;
    ui_widget_t *w;

    for (k = 0; k <= (int)OPTIONAL; k++) {
        for (n = 0, most = 0, w = W_NEW; w <= W_REPLACE; w++) {
            for (i = 0; i < (unsigned)k && optional[i] != w; i++)
                ;
            if (i < (unsigned)k)
                continue;               /* left out */
            n++;
            if ((int)strlen(w->text) + 2 > most)
                most = (int)strlen(w->text) + 2;
        }
        share = (inner - 8 * (n - 1)) / n & ~7;
        if (share >= most * 8 || k == (int)OPTIONAL)
            break;
    }
    for (i = 0; i < OPTIONAL; i++) {
        unsigned char was = optional[i]->flags;

        if ((int)i < k)
            optional[i]->flags |= UI_HIDDEN;
        else
            optional[i]->flags &= ~UI_HIDDEN;
        changed |= was != optional[i]->flags;
    }
    return changed;
}

void paint(void)
{
    if (full_due || (ui.win.ex <= 0 && ui.win.ey <= 0 && ui.win.ew >= ui.win.w && ui.win.eh >= ui.win.h)) {
        full_due = 0;
        if (toolbar_fit()) {
            ui_redraw(&ui, 0);          /* laid out again: the PAINT after it draws the text */
            full_due = 1;
            return;
        }
        view_layout();
    } else
        view_expose(ui.win.ex, ui.win.ey, (int)ui.win.ew, (int)ui.win.eh);
}

/* complain: a message box: A, PATH and the error's text. */
static void complain(const char *a, const char *path, int error)
{
    char text_of[NOTES_NAME_MAX + 64];

    snprintf(text_of, sizeof text_of, "%s%s: %s", a, path, strerror(-error));
    if (ui_message(&ui, text_of, UI_ERROR) < 0)
        closing = 1;
    full_due = 1;
}

/* ---- Files ---- */

/* set_lang: the language by the file's name, or by "#!" at its start. */
static void set_lang(void)
{
    lang = syntax_of(name);
    if (lang == SYN_NONE && text_length(&text) > 1 && text_at(&text, 0) == '#' && text_at(&text, 1) == '!')
        lang = SYN_SH;
    view_mark_all();
}

/* load: read PATH into the text: 0; 1 for a file not there; -1 when it cannot be (WHY says why; LOST when the text
 * was emptied on the way). */
static int load(const char *path)
{
    stat_t st;
    int fd, got;
    unsigned limit = text.size - TYPE_ROOM;

    lost = 0;
    if (stat(path, &st) < 0)
        return 1;
    if (S_ISDIR(st.mode)) {
        snprintf(why, sizeof why, "%s is a directory", path);
        return -1;
    }
    if (st.size > limit) {
        snprintf(why, sizeof why, "%s is %lu bytes: notes holds files of up to %u bytes", path, st.size, limit);
        return -1;
    }
    fd = open(path, O_RDONLY, 0);
    if (fd < 0) {
        snprintf(why, sizeof why, "%s: %s", path, strerror(-fd));
        return -1;
    }
    got = text_read(&text, fd);
    close(fd);
    if (got < 0) {
        lost = 1;
        snprintf(why, sizeof why, "%s: %s", path, strerror(-got));
        return -1;
    }
    return 0;
}

/* fresh: the caret at the start of a text just read or emptied, shown from its start. */
static void fresh(void)
{
    cur = anchor = want = top = left = 0;
    last_edit = -1;
    set_lang();
}

/* save: write the text to its file, asking the name first when ASK or when it has none; 1 when it was written. */
static int save(int ask)
{
    char path[NOTES_NAME_MAX];
    unsigned lines;
    int fd, got;

    strcpy(path, name);
    if ((ask || !path[0]) && !bar_prompt("Save as:", path, sizeof path))
        return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    got = fd < 0 ? fd : text_write(&text, fd);
    if (fd >= 0)
        close(fd);
    if (got < 0) {
        complain("Cannot write ", path, got);
        return 0;
    }
    if (strcmp(path, name)) {
        strcpy(name, path);
        set_lang();
    }
    text_saved(&text);
    lines = text_lines(&text) - 1 + (text_length(&text) && text_at(&text, text_length(&text) - 1) != '\n');
    snprintf(said, sizeof said, "Wrote %u line%s", lines, lines == 1 ? "" : "s");
    said_colour = UI_TEXT;
    if (verbose)
        printf("notes: wrote %s, %u bytes\n", name, text_length(&text));
    return 1;
}

/* may_discard: the text may be dropped: it is saved, or the person says so (or saves it now). */
static int may_discard(void)
{
    if (!text_modified(&text))
        return 1;
    switch (bar_ask("Save changes?")) {
    case 0: return save(0);
    case 1: return 1;
    }
    return 0;
}

static void new_text(void)
{
    if (!may_discard())
        return;
    text_clear(&text);
    name[0] = 0;
    fresh();
    say("New text", 0);
}

static void open_file(void)
{
    char path[NOTES_NAME_MAX];
    int got;

    strcpy(path, name);
    if (!bar_prompt("Open:", path, sizeof path) || !may_discard())
        return;
    got = load(path);
    if (got == 1) {
        say_error("No such file: ", path);
        return;
    }
    if (got < 0) {
        if (ui_message(&ui, why, UI_ERROR) < 0)
            closing = 1;
        full_due = 1;
        if (lost) {
            name[0] = 0;
            fresh();
        }
        return;
    }
    strcpy(name, path);
    fresh();
    say("Opened ", name);
    if (verbose)
        printf("notes: read %s, %u bytes\n", name, text_length(&text));
}

/* rescue: the window is closing with changes not saved: they go to NAME.save. */
static void rescue(void)
{
    char path[NOTES_NAME_MAX + 8];
    int fd;

    if (!text_modified(&text))
        return;
    strcpy(path, name[0] ? name : "notes");
    strcpy(path + strlen(path), ".save");
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        text_write(&text, fd);
        close(fd);
    }
}

/* ---- Editing ---- */

/* edit_begin: before an edit of kind KIND: a new step for undo unless it continues the last one where it ended. */
static void edit_begin(int kind)
{
    if (kind != last_edit || cur != last_cur)
        text_mark(&text);
    last_edit = kind;
}

/* drop_selection: the selected text out (a step of its own for undo); 1 when there was one. */
static int drop_selection(void)
{
    unsigned at = sel_start();

    if (cur == anchor)
        return 0;
    text_mark(&text);
    edit_delete(at, sel_end() - at);
    cur = anchor = at;
    return 1;
}

/* type: N bytes of S typed at the caret, in the selection's place. */
static void type(const char *s, unsigned n)
{
    if (drop_selection()) {
        last_edit = KEY_TYPE;           /* the typing joins the step that took the selection */
        last_cur = cur;
    }
    edit_begin(KEY_TYPE);
    if (edit_insert(cur, s, n) == 0)
        cur += n;
}

/* newline: Enter: a newline and the indentation of the line it ends (its leading spaces and tabs). */
static void newline(void)
{
    char indent[41];
    unsigned start = text_line_start(&text, text_line_of(&text, cur)), n = 1;

    drop_selection();
    indent[0] = '\n';
    while (n < sizeof indent && start + n - 1 < cur
           && (text_at(&text, start + n - 1) == ' ' || text_at(&text, start + n - 1) == '\t')) {
        indent[n] = (char)text_at(&text, start + n - 1);
        n++;
    }
    text_mark(&text);
    if (edit_insert(cur, indent, n) == 0)
        cur += n;
    text_mark(&text);
    last_edit = -1;
}

/* erase: Backspace (BACK) or Delete: the selection, or a byte. */
static void erase(int back)
{
    if (drop_selection()) {
        last_edit = -1;
        return;
    }
    if (back ? cur == 0 : cur >= text_length(&text))
        return;
    edit_begin(KEY_ERASE);
    if (back)
        cur--;
    edit_delete(cur, 1);
}

/* copy: the selection into the clipboard; 1 when it was. */
static int copy(void)
{
    unsigned n = sel_end() - sel_start();

    if (!n) {
        say("Nothing is selected", 0);
        return 0;
    }
    if (n > CLIP_SIZE) {
        snprintf(said, sizeof said, "Too much to copy: the clipboard holds %u bytes", CLIP_SIZE);
        said_colour = UI_ERROR;
        return 0;
    }
    clip_len = text_get(&text, sel_start(), n, clip);
    snprintf(said, sizeof said, "Copied %u byte%s", n, n == 1 ? "" : "s");
    said_colour = UI_TEXT;
    return 1;
}

static void paste(void)
{
    if (!clip_len) {
        say("Nothing to paste", 0);
        return;
    }
    drop_selection();
    text_mark(&text);
    if (edit_insert(cur, clip, clip_len) == 0)
        cur += clip_len;
    anchor = cur;
    text_mark(&text);
    last_edit = -1;
}

/* history: Ctrl+Z (UNDO) or Ctrl+Y. */
static void history(int undo)
{
    unsigned at;

    if (undo ? text_undo(&text, &at) : text_redo(&text, &at)) {
        cur = anchor = at;
        view_mark_all();
    } else
        say(undo ? "Nothing to undo" : "Nothing to redo", 0);
    last_edit = -1;
}

/* ---- Keys ---- */

/* move: a key that moves the caret (with Shift: the selection's end; with Ctrl, Home and End go to the text's
 * ends); 1 when CODE was one. */
static int move(unsigned char code, int shift, int ctrl)
{
    unsigned line = text_line_of(&text, cur), lines = text_lines(&text), rows = (unsigned)view_rows();

    if (!shift && cur != anchor && (code == UI_CODE_LEFT || code == UI_CODE_RIGHT)) {
        cur = code == UI_CODE_LEFT ? sel_start() : sel_end();
        anchor = cur;
        want = view_col(cur);
        return 1;
    }
    switch (code) {
    case UI_CODE_LEFT: if (cur > 0) cur--; break;
    case UI_CODE_RIGHT: if (cur < text_length(&text)) cur++; break;
    case UI_CODE_HOME: cur = ctrl ? 0 : text_line_start(&text, line); break;
    case UI_CODE_END: cur = ctrl ? text_length(&text) : text_line_end(&text, cur); break;
    case UI_CODE_UP: if (line > 0) cur = view_pos_at(line - 1, want); goto vertical;
    case UI_CODE_DOWN: if (line + 1 < lines) cur = view_pos_at(line + 1, want); goto vertical;
    case UI_CODE_PGUP:
        line = line > rows ? line - rows : 0;
        top = top > rows ? top - rows : 0;
        cur = view_pos_at(line, want);
        goto vertical;
    case UI_CODE_PGDN:
        line = line + rows < lines ? line + rows : lines - 1;
        top = top + rows < line ? top + rows : line;
        cur = view_pos_at(line, want);
        goto vertical;
    default:
        return 0;
    }
    want = view_col(cur);
vertical:
    if (!shift)
        anchor = cur;
    return 1;
}

/* control: Ctrl and a letter; 1 when the program is to end. */
static int control(char letter, int shift)
{
    switch (letter) {
    case 'a': anchor = 0; cur = text_length(&text); break;
    case 'c': copy(); break;
    case 'x': if (copy()) drop_selection(); break;
    case 'v': paste(); break;
    case 'z': history(1); break;
    case 'y': history(0); break;
    case 'f': bar_find(0); break;
    case 'h': bar_find(1); break;
    case 's': save(shift); break;
    case 'o': open_file(); break;
    case 'n': new_text(); break;
    case 'l': numbers = !numbers; break;
    case 'q': return may_discard();
    default: return 0;
    }
    last_edit = -1;
    want = view_col(cur);
    return 0;
}

/* key: a key no widget took; 1 when the program is to end. */
static int key(ui_event_t *e)
{
    unsigned char c = UI_EVENT_CHAR(e), code = UI_EVENT_CODE(e), mods = e->mods;
    char byte;

    if (ui.focus)
        ui_focus(&ui, 0);               /* a button clicked kept the focus: the keys are the text's */
    if (mods & UI_MOD_ALT)
        return 0;
    if (mods & UI_MOD_CTRL && c >= 1 && c <= 26)
        return control((char)('a' + c - 1), mods & UI_MOD_SHIFT);
    if (!c && code == CODE_F3) {
        find_again();                   /* (the place found is selected) */
        last_edit = -1;
    } else if (!c && code != UI_CODE_DELETE) {
        if (move(code, mods & UI_MOD_SHIFT, mods & UI_MOD_CTRL))
            last_edit = -1;
        return 0;
    } else {
        if (c == 0x7f || !c)
            erase(0);                   /* Delete */
        else if (c == UI_KEY_BACKSPACE)
            erase(1);
        else if (c == UI_KEY_ENTER)
            newline();
        else if (c == UI_KEY_TAB || (c >= 0x20 && c != UI_KEY_ESC)) {
            byte = (char)c;
            type(&byte, 1);
        }
        anchor = cur;                   /* (Esc only drops the selection) */
        last_cur = cur;
    }
    want = view_col(cur);
    return 0;
}

/* button: a button of the top row pressed. */
static void button(ui_widget_t *w)
{
    if (w == W_NEW)
        new_text();
    else if (w == W_OPEN)
        open_file();
    else if (w == W_SAVE)
        save(0);
    else if (w == W_SAVE_AS)
        save(1);
    else if (w == W_FIND)
        bar_find(0);
    else if (w == W_REPLACE)
        bar_find(1);
    else
        return;
    ui_focus(&ui, 0);
    want = view_col(cur);
    last_edit = -1;
}

/* tell: -v: the state, when it changed. */
static void tell(void)
{
    static unsigned shown[8];
    unsigned now[8];

    if (!verbose)
        return;
    now[0] = text_line_of(&text, cur) + 1;
    now[1] = view_col(cur) + 1;
    now[2] = sel_start();
    now[3] = sel_end();
    now[4] = text_lines(&text);
    now[5] = text_length(&text);
    now[6] = (unsigned)text_modified(&text) + 1;        /* (never 0: the first state is told) */
    now[7] = top;
    if (!memcmp(shown, now, sizeof now))
        return;
    memcpy(shown, now, sizeof now);
    printf("notes: Ln %u, Col %u, sel %u-%u, %u lines, %u bytes, top %u%s\n", now[0], now[1], now[2], now[3], now[4],
           now[5], now[7], now[6] == 2 ? ", modified" : "");
}

void refresh(void)
{
    view_update();
    status_update();
    tell();
}

int main(int argc, char **argv)
{
    unsigned size = TEXT_MOST;
    unsigned char *history_block = malloc(HISTORY_SIZE);
    char *block;
    ui_event_t e;
    int i, got = 1, r;

    clip = malloc(CLIP_SIZE);
    while ((block = malloc(size)) == 0 && size >= TEXT_LEAST + TEXT_STEP)
        size -= TEXT_STEP;              /* the largest block the segment has room for */
    if (!block || !history_block || !clip) {
        fputs("notes: no memory for the text\n", stderr);
        return 1;
    }
    text_init(&text, block, size, history_block, HISTORY_SIZE);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = 1;
        else if (argv[i][0] != '-' && !name[0] && strlen(argv[i]) < NOTES_NAME_MAX)
            strcpy(name, argv[i]);
        else {
            fputs("usage: notes [-v] [FILE]\n", stderr);
            return 2;
        }
    }
    if (name[0]) {
        got = load(name);
        if (got < 0) {
            fprintf(stderr, "notes: %s\n", why);
            return 1;
        }
        set_lang();
    }
    if (verbose)
        printf("notes: holds %u bytes\n", text.size - TYPE_ROOM);
    bar_init();
    r = ui_open(&ui, "Notes", "notes", widgets);
    if (r) {
        fprintf(stderr, "notes: /dev/win: %s\n", strerror(r));
        return 1;
    }
    ui.state |= UI_STATE_TAB;
    ui_focus(&ui, 0);
    if (got == 1 && name[0])
        say("New file", 0);
    for (;;) {
        refresh();
        if (closing) {
            rescue();
            break;
        }
        r = ui_next_event(&ui, &e);
        if (r == EINTR)
            continue;
        if (r || e.type == UI_EV_CLOSE) {
            rescue();
            break;
        }
        if (e.type == UI_EV_KEY || e.type == UI_EV_ACTIVATE)
            said[0] = 0;                /* a message lasts until the next key */
        switch (e.type) {
        case UI_EV_PAINT:
            paint();
            break;
        case UI_EV_POINTER:
            view_pointer((short)e.a, (short)e.b, e.mods);
            break;
        case UI_EV_ACTIVATE:
            button(e.widget);
            break;
        case UI_EV_KEY:
            if (key(&e))
                goto out;
            break;
        }
    }
out:
    ui_close(&ui);
    return 0;
}
