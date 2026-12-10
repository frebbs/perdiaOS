/* user/notes/bar.c: /apps/bin/notes' bar under the text (questions, find, replace) and its status line.
 *
 * Job: libui has one dialog of its own, ui_message (an OK box); a program that needs more makes it of widgets
 * (docs/APPLICATIONS.md). notes keeps the text in sight while it asks: the BAR is two rows of the widget table under
 * the text area (W_BAR, W_ROW2), hidden (UI_HIDDEN) until a question shows them, and laid out again each time
 * (ui_redraw 0). Its first row is a prompt, a field and up to three buttons, its second the replacement's field and
 * Replace and All. Each question is a loop of its own on ui_next_event (as ui_message's is): the window is still
 * drawn (UI_EV_PAINT), the pointer still selects in the text while the find bar is open, and the loop ends on a
 * button, Enter in a field, or Esc. Alt+Q (or the window gone) ends it with Cancel and sets CLOSING.
 *   bar_prompt  "Open:" or "Save as:", a field with the file's name, OK and Cancel
 *   bar_ask     "Save changes?" with Yes, No and Cancel (y and n are keys for the first two)
 *   bar_find    "Find:" (and "With:" for replace): Next (or Enter, or F3) finds the next place, from the caret round
 *               the end, letters in either case, and selects it; Replace puts the replacement for the selection when
 *               it is the text looked for, then finds the next; All replaces every place, one step for Ctrl+Z.
 * The status line under the bar shows the last message (until the next key) or the file's name and "[modified]",
 * and at its right the caret's line and column; each label is drawn again only when its text changed.
 */
#include <errno.h>
#include <string.h>
#include "notes.h"

enum { ANSWER_A = 1, ANSWER_B, ANSWER_C, ANSWER_ONE, ANSWER_ALL, ANSWER_CANCEL, ANSWER_NEXT };
#define CODE_F3 0x3D

static char field_text[NOTES_NAME_MAX];        /* the first field's buffer: a name, or the text to find */
static char find_text[NOTES_FIND_MAX];
static char with_text[NOTES_FIND_MAX];
static int finding;                     /* the find bar is shown: the pointer selects in the text meanwhile */
static char status_left[NOTES_NAME_MAX + 16];
static char status_right[24];
extern char said[NOTES_SAY_MAX];        /* notes.c's message, "" for none, */
extern unsigned char said_colour;       /*   and its colour */

/* shown: show or hide the widgets FROM to TO (TO included). */
static void shown(ui_widget_t *from, ui_widget_t *to, int on)
{
    for (; from <= to; from++)  /* (a box's children too: libui draws a hidden box's children if they are shown) */
        if (on)
            from->flags &= ~UI_HIDDEN;
        else
            from->flags |= UI_HIDDEN;
}

void bar_init(void)
{
    shown(W_BAR, W_ROW2_END, 0);
    W_FIELD->text = field_text;
    W_FIELD2->text = with_text;
    W_FIELD2->max = NOTES_FIND_MAX - 1;
    W_STATUS->text = status_left;
    W_WHERE->text = status_right;
}

/* set_field: a field's text is TEXT (MOST characters at most), its cursor at its end. */
static void set_field(ui_widget_t *field, const char *s, unsigned most)
{
    unsigned n = (unsigned)strlen(s);

    if (n > most)
        n = most;
    memmove(field->text, s, n);
    field->text[n] = 0;
    field->max = most;
    field->value = n;
    field->top = 0;
}

/* button_cells: a button's width for CAPTION: the caption and a cell each side (the pill's ends), 5 cells at least. */
static unsigned char button_cells(const char *caption)
{
    unsigned n = (unsigned)strlen(caption) + 2;

    return (unsigned char)(n < 5 ? 5 : n);
}

/* show: the bar's first row with LABEL, the field (when FIELD) and the buttons whose captions are given; the second
 * row too when ROW2. The focus goes to the field, or to the first button. */
static void show(const char *label, int field, const char *a, const char *b, const char *c, int row2)
{
    shown(W_BAR, W_BAR_END, 1);
    W_PROMPT->text = (char *)label;
    W_PROMPT->cells = field ? (unsigned char)(strlen(label) + 1) : 0;   /* a question takes the row's room */
    W_BUTTON_A->text = (char *)a;
    W_BUTTON_B->text = (char *)b;
    W_BUTTON_C->text = (char *)c;
    W_BUTTON_A->cells = button_cells(a);
    W_BUTTON_B->cells = button_cells(b);
    if (!field)
        W_FIELD->flags |= UI_HIDDEN;
    if (c)
        W_BUTTON_C->cells = button_cells(c);
    else
        W_BUTTON_C->flags |= UI_HIDDEN;
    shown(W_ROW2, W_ROW2_END, row2);
    ui_redraw(&ui, 0);
    full_due = 1;
    ui_focus(&ui, field ? W_FIELD : W_BUTTON_A);
}

static void hide(void)
{
    shown(W_BAR, W_ROW2_END, 0);
    ui_redraw(&ui, 0);
    full_due = 1;
    ui_focus(&ui, 0);
    finding = 0;
}

/* bar_wait: the bar's events, until an answer (ANSWER_*). */
static int bar_wait(void)
{
    ui_event_t e;
    unsigned char c;
    int r;

    for (;;) {
        refresh();
        r = ui_next_event(&ui, &e);
        if (r == EINTR)
            continue;
        if (r || e.type == UI_EV_CLOSE) {
            closing = 1;
            return ANSWER_CANCEL;
        }
        switch (e.type) {
        case UI_EV_PAINT:
            paint();
            break;
        case UI_EV_ACTIVATE:
            if (e.widget == W_FIELD || e.widget == W_BUTTON_A)
                return ANSWER_A;
            if (e.widget == W_BUTTON_B)
                return ANSWER_B;
            if (e.widget == W_BUTTON_C)
                return ANSWER_C;
            if (e.widget == W_FIELD2 || e.widget == W_ONE)
                return ANSWER_ONE;
            if (e.widget == W_ALL)
                return ANSWER_ALL;
            break;
        case UI_EV_KEY:
            c = UI_EVENT_CHAR(&e);
            if (c == UI_KEY_ESC)
                return ANSWER_CANCEL;
            if (!c && UI_EVENT_CODE(&e) == CODE_F3)
                return ANSWER_NEXT;
            if (!(W_FIELD->flags & UI_HIDDEN))
                break;
            if (c == 'y' || c == 'Y')   /* a question: y and n answer it */
                return ANSWER_A;
            if (c == 'n' || c == 'N')
                return ANSWER_B;
            break;
        case UI_EV_POINTER:
            if (finding)
                view_pointer((short)e.a, (short)e.b, e.mods);
            break;
        }
    }
}

int bar_prompt(const char *label, char *buffer, unsigned size)
{
    int answer;

    set_field(W_FIELD, buffer, (size < sizeof field_text ? size : sizeof field_text) - 1);
    show(label, 1, "OK", "Cancel", 0, 0);
    answer = bar_wait();
    hide();
    if (answer != ANSWER_A || !field_text[0])
        return 0;
    strcpy(buffer, field_text);
    return 1;
}

int bar_ask(const char *question)
{
    int answer;

    show(question, 0, "Yes", "No", "Cancel", 0);
    answer = bar_wait();
    hide();
    return answer == ANSWER_A ? 0 : answer == ANSWER_B ? 1 : 2;
}

/* ---- Find and replace ---- */

/* found_here: is the selection the text looked for (letters in either case)? */
static int found_here(void)
{
    unsigned n = (unsigned)strlen(find_text);

    return n && sel_end() - sel_start() == n
        && text_find(&text, sel_start(), find_text, n, TEXT_IGNORE_CASE) == sel_start();
}

/* next: select the next place of the text looked for after the caret, round the end. */
static void next(void)
{
    unsigned n = (unsigned)strlen(find_text), pos;
    int wrapped = 0;

    if (!n)
        return;
    pos = text_find(&text, cur, find_text, n, TEXT_IGNORE_CASE);
    if (pos == TEXT_NONE) {
        pos = text_find(&text, 0, find_text, n, TEXT_IGNORE_CASE);
        wrapped = 1;
    }
    if (pos == TEXT_NONE) {
        say_error("Not found: ", find_text);
        return;
    }
    anchor = pos;
    cur = pos + n;
    want = view_col(cur);
    say(wrapped ? "Search wrapped: " : "Found: ", find_text);
}

/* replace_one: the replacement for the selection, when it is the text looked for; then the next place. */
static void replace_one(void)
{
    unsigned at = sel_start(), m = (unsigned)strlen(with_text);

    if (found_here()) {
        text_mark(&text);
        edit_delete(at, sel_end() - at);
        if (edit_insert(at, with_text, m) < 0)
            return;
        text_mark(&text);
        cur = anchor = at + m;
    }
    next();
}

/* replace_all: every place of the text looked for, from the start: one step for undo. */
static void replace_all(void)
{
    unsigned n = (unsigned)strlen(find_text), m = (unsigned)strlen(with_text), pos = 0, done = 0;
    char number[UI_NUMBER_SIZE];

    if (!n)
        return;
    text_mark(&text);
    while ((pos = text_find(&text, pos, find_text, n, TEXT_IGNORE_CASE)) != TEXT_NONE) {
        edit_delete(pos, n);
        if (edit_insert(pos, with_text, m) < 0) {
            edit_insert(pos, find_text, n);
            break;
        }
        done++;
        pos += m;
        cur = anchor = pos;
    }
    text_mark(&text);
    want = view_col(cur);
    view_mark_all();
    ui_number(done, number);
    say(number, done == 1 ? " replacement" : " replacements");
}

void bar_find(int replace)
{
    int answer;

    set_field(W_FIELD, find_text, NOTES_FIND_MAX - 1);
    set_field(W_FIELD2, with_text, NOTES_FIND_MAX - 1);
    show("Find:", 1, "Next", "Close", 0, replace);
    finding = 1;
    for (;;) {
        answer = bar_wait();
        strcpy(find_text, field_text);
        if (answer == ANSWER_A || answer == ANSWER_NEXT)
            next();
        else if (answer == ANSWER_ONE)
            replace_one();
        else if (answer == ANSWER_ALL)
            replace_all();
        else
            break;
    }
    hide();
}

void find_again(void)
{
    if (find_text[0])
        next();
    else
        bar_find(0);
}

/* ---- The status line ---- */

void status_update(void)
{
    static char now[NOTES_NAME_MAX + 16];
    unsigned char colour = said[0] ? said_colour : UI_TEXT;

    if (said[0])
        strcpy(now, said);
    else {
        strcpy(now, name[0] ? name : "(new file)");
        if (text_modified(&text))
            strcpy(now + strlen(now), " [modified]");
    }
    if (strcmp(status_left, now) || W_STATUS->colour != colour) {
        strcpy(status_left, now);
        W_STATUS->colour = colour;
        ui_redraw(&ui, W_STATUS);
    }
    strcpy(now, "Ln ");
    strcpy(ui_number((unsigned long)text_line_of(&text, cur) + 1, now + 3), ", Col ");
    ui_number((unsigned long)view_col(cur) + 1, now + strlen(now));
    if (strcmp(status_right, now)) {
        strcpy(status_right, now);
        ui_redraw(&ui, W_WHERE);
    }
}
