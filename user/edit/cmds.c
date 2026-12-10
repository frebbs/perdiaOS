/* user/edit/cmds.c: /bin/edit's commands that ask a question or keep text aside: save, find, replace, go to a line,
 * cut and paste lines, help.
 *
 * Job: each command is a function the keys and the menus share (user/bin/edit.c). The questions are libtui's
 * dialogs (a field, a choice of buttons), drawn over the editor's screen. Saving opens the file with O_TRUNC and
 * writes the text (libtext's text_write): on the system floppy, which is read-only, the kernel says EROFS and the
 * dialog says so; the text stays as it was, still modified. Find looks for the text from just after the cursor, then
 * from the start ("search wrapped"), letters in either case. Replace asks at each place (Yes, No, All, Cancel); all
 * that one replace changes is one step for undo. CUT takes the cursor's whole line (its newline too) into the cut
 * text, adding to it while Ctrl+K is pressed again and again; PASTE puts the cut text in at the cursor.
 */
#include <errno.h>
#include <string.h>
#include <sys.h>
#include "edit.h"

#define CUT_MAX 2048                    /* the cut text's most bytes */
#define FIND_MAX 64

static char cut_text[CUT_MAX];
static unsigned cut_len;
static char find_text[FIND_MAX];
static char replace_text[FIND_MAX];

/* number_text: "N" followed by WORD ("s" added when N is not 1) at OUT, for messages. */
static void number_text(unsigned long n, const char *word, char *out)
{
    unsigned len = tui_utoa(n, out);

    out[len++] = ' ';
    strcpy(out + len, word);
    if (n != 1)
        strcpy(out + strlen(out), "s");
}

/* cmd_save: write the text to its file, asking the name first when ASK or when it has none; 1 when it was written. */
int cmd_save(int ask)
{
    char path[EDIT_NAME_MAX], said[24];
    int fd, got;

    strcpy(path, name);
    if ((ask || !path[0]) && (!tui_input("Save", "File name to write:", path, sizeof path) || !path[0]))
        return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    got = fd < 0 ? fd : text_write(&text, fd);
    if (fd >= 0)
        close(fd);
    if (got < 0) {
        char text_of[EDIT_NAME_MAX + 48];

        strcpy(text_of, "Cannot write ");
        strcpy(text_of + strlen(text_of), path);
        strcpy(text_of + strlen(text_of), ":\n");
        strcpy(text_of + strlen(text_of), strerror(-got));
        tui_message("Not saved", text_of);
        return 0;
    }
    if (strcmp(path, name)) {
        strcpy(name, path);
        lang = syntax_of(name);
    }
    text_saved(&text);
    number_text(text_lines(&text) - 1 + (text_length(&text) && text_at(&text, text_length(&text) - 1) != '\n'), "line",
                said);
    view_say("Wrote ", said);
    return 1;
}

/* show_match: the cursor on a match of N bytes at POS, which is marked. */
static void show_match(unsigned pos, unsigned n)
{
    cur = pos;
    want = view_col(cur);
    mark_pos = pos;
    mark_len = n;
    view_follow();
}

/* find_next: the next place of the search text after FROM, round the end; TEXT_NONE when there is none. WRAPPED is
 * set when it was found before FROM. */
static unsigned find_next(unsigned from, int *wrapped)
{
    unsigned n = (unsigned)strlen(find_text), pos = text_find(&text, from, find_text, n, TEXT_IGNORE_CASE);

    *wrapped = 0;
    if (pos == TEXT_NONE) {
        pos = text_find(&text, 0, find_text, n, TEXT_IGNORE_CASE);
        *wrapped = pos != TEXT_NONE;
    }
    return pos;
}

/* cmd_find: look for text (asked for, unless AGAIN and there is a search already) after the cursor. */
void cmd_find(int again)
{
    unsigned pos;
    int wrapped;

    if ((!again || !find_text[0]) && (!tui_input("Find", "Search for:", find_text, FIND_MAX) || !find_text[0]))
        return;
    pos = find_next(cur + 1 <= text_length(&text) ? cur + 1 : cur, &wrapped);
    if (pos == TEXT_NONE) {
        view_say("Not found: ", find_text);
        return;
    }
    show_match(pos, (unsigned)strlen(find_text));
    view_say(wrapped ? "Search wrapped: " : "Found: ", find_text);
}

/* cmd_replace: replace the search text by another, asking at each place (Yes, No, All, Cancel), from the cursor round
 * the end to where it started. */
void cmd_replace(void)
{
    static const char *const answers[] = { "&Yes", "&No", "&All", "&Cancel" };
    unsigned n, m, pos, from = cur, start = cur, done = 0;
    int wrapped, passed = 0, all = 0, answer;
    char said[24];

    if (!tui_input("Replace", "Search for:", find_text, FIND_MAX) || !find_text[0])
        return;
    if (!tui_input("Replace", "Replace with:", replace_text, FIND_MAX))
        return;
    n = (unsigned)strlen(find_text);
    m = (unsigned)strlen(replace_text);
    text_mark(&text);
    for (;;) {
        pos = find_next(from, &wrapped);
        if (pos == TEXT_NONE)
            break;
        if (wrapped) {
            if (passed)
                break;                  /* round the end a second time: nothing more after where it began */
            passed = 1;
        }
        if (passed && pos >= start)
            break;                      /* round to where it began */
        if (!all) {
            show_match(pos, n);
            view_say("Replace this one?", 0);
            answer = tui_choice("Replace", "Replace this one?", answers, 4);
            if (answer == 3 || answer < 0)
                break;
            all = answer == 2;
            if (answer == 1) {
                from = pos + 1;
                continue;
            }
        }
        text_delete(&text, pos, n);
        if (text_insert(&text, pos, replace_text, m) < 0) {
            text_insert(&text, pos, find_text, n);
            view_say("The file is full", 0);
            break;
        }
        done++;
        if (pos < start)
            start = start + m - n;      /* the place it began moves with what is replaced before it */
        from = pos + m;
        cur = from;
    }
    text_mark(&text);
    mark_len = 0;
    want = view_col(cur);
    number_text(done, "replacement", said);
    view_say(said, 0);
}

/* cmd_goto: the cursor to the start of a line asked for by its number. */
void cmd_goto(void)
{
    char number[8];
    unsigned long line = 0;
    int i;

    number[0] = 0;
    if (!tui_input("Go to line", "Line number:", number, sizeof number))
        return;
    for (i = 0; number[i] >= '0' && number[i] <= '9'; i++)
        line = line * 10 + (unsigned)(number[i] - '0');
    if (i == 0 || number[i] || line == 0) {
        view_say("Not a line number: ", number);
        return;
    }
    if (line > text_lines(&text))
        line = text_lines(&text);
    cur = text_line_start(&text, (unsigned)line - 1);
    want = 0;
}

/* cmd_cut: the cursor's line, its newline included, into the cut text (added to it when AGAIN), out of the text. */
void cmd_cut(int again)
{
    unsigned start = text_line_start(&text, text_line_of(&text, cur)), end = text_line_end(&text, start);

    if (end < text_length(&text))
        end++;                          /* the newline goes too */
    if (!again)
        cut_len = 0;
    if (end == start)
        return;
    if (end - start > CUT_MAX - cut_len) {
        view_say("Too long to cut: the cut text holds 2048 bytes", 0);
        return;
    }
    text_get(&text, start, end - start, cut_text + cut_len);
    cut_len += end - start;
    text_mark(&text);
    text_delete(&text, start, end - start);
    cur = start;
    want = 0;
}

/* cmd_paste: the cut text into the text at the cursor, which goes after it. */
void cmd_paste(void)
{
    if (!cut_len) {
        view_say("Nothing cut: Ctrl+K cuts a line", 0);
        return;
    }
    text_mark(&text);
    if (text_insert(&text, cur, cut_text, cut_len) < 0) {
        view_say("The file is full", 0);
        return;
    }
    cur += cut_len;
    want = view_col(cur);
}

/* cmd_help: the keys, in a list to read. */
void cmd_help(void)
{
    static const char *const lines[] = {
        "edit: a text editor. Its keys:",
        "",
        "Ctrl+O   save, asking for the file name",
        "Ctrl+S   save, not asking",
        "Ctrl+X   quit (asks whether to save the changes)",
        "Ctrl+W   find               F3      find again",
        "Ctrl+\\   replace (asks at each place)",
        "Ctrl+_   go to a line (Ctrl+Shift+-)",
        "Ctrl+K   cut the line       Ctrl+U  paste",
        "Ctrl+Z   undo               Ctrl+Y  redo",
        "Ctrl+A   start of the line  Ctrl+E  end of the line",
        "Ctrl+G   this help (also F1)",
        "F10, Esc the menus (or Alt and a menu's letter)",
        "",
        "The arrows, Home, End, Page Up and Page Down move.",
        "Esc or Enter closes this list.",
    };
    tui_list_t list;

    list.items = lines;
    list.count = (int)(sizeof lines / sizeof lines[0]);
    list.chosen = -1;
    list.top = 0;
    tui_list_run("Help", &list);
}
