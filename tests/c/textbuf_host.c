/* tests/c/textbuf_host.c: libtext's gap buffer and history, checked on the host against a plain array.
 *
 * Job: the test repo.textbuf (tests/textbuf_test.py) compiles user/libtext/text.c and undo.c with the host's C compiler
 * and this file, and runs it. A MODEL of the text is kept as a plain array; random inserts and deletes (single bytes
 * typed and erased, and runs with newlines), with marks between groups, are made on both, and after each one the
 * text, its length, its line count, every line's start and the line of positions are compared. Then every group is
 * undone (the text must come back to each earlier state, checked against snapshots) and redone (to the last), and the
 * modified flag is followed through a save. A small history block forces the oldest groups out: undo must stop at a
 * state the text really had. The search is checked against the model. Exit status 0 when all agree; else the first
 * difference is printed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "textbuf.h"

#define SIZE 3000
#define STEPS 400
#define SNAPSHOTS 400

static char data[SIZE];
static unsigned char history[SIZE * 40];     /* room for every group of a run (the first two) */
static char model[SIZE];
static unsigned model_len;
static char snap[SNAPSHOTS][SIZE];
static unsigned snap_len[SNAPSHOTS];
static int failures;

static void fail(const char *what, int step)
{
    printf("textbuf_host: step %d: %s\n", step, what);
    failures++;
    exit(1);
}

/* check: T must hold MODEL exactly, with the right lines. */
static void check(text_t *t, int step)
{
    unsigned i, line = 0, start = 0, lines = 1;
    char out[SIZE];

    if (text_length(t) != model_len)
        fail("length", step);
    if (text_get(t, 0, SIZE, out) != model_len || memcmp(out, model, model_len) != 0)
        fail("bytes", step);
    for (i = 0; i < model_len; i++)
        if (model[i] == '\n')
            lines++;
    if (text_lines(t) != lines)
        fail("line count", step);
    for (i = 0; i <= model_len; i++) {
        if (text_line_of(t, i) != line)
            fail("line_of", step);
        if (i < model_len && model[i] == '\n')
            line++;
    }
    line = (unsigned)(rand() % (int)lines);     /* starts, in a random order through the cache */
    for (i = 0; i < 8; i++, line = (unsigned)(rand() % (int)lines)) {
        unsigned l = 0, p = 0;
        for (p = 0; l < line; p++)
            if (model[p] == '\n')
                l++;
        start = text_line_start(t, line);
        if (start != p)
            fail("line_start", step);
        if (text_line_end(t, start) != (unsigned)(memchr(model + p, '\n', model_len - p)
            ? (unsigned)((char *)memchr(model + p, '\n', model_len - p) - model) : model_len))
            fail("line_end", step);
    }
}

static void model_insert(unsigned pos, const char *s, unsigned n)
{
    memmove(model + pos + n, model + pos, model_len - pos);
    memcpy(model + pos, s, n);
    model_len += n;
}

static void model_delete(unsigned pos, unsigned n)
{
    memmove(model + pos, model + pos + n, model_len - pos - n);
    model_len -= n;
}

/* run: STEPS random groups of edits on a text with HISTORY_SIZE bytes of history. */
static void run(unsigned history_size, unsigned seed)
{
    text_t t;
    int step, groups = 0, g, k, undone, edited;
    unsigned pos, n, i, at;
    char s[40];

    srand(seed);
    text_init(&t, data, SIZE - 1, history, history_size);
    model_len = 0;
    snap_len[0] = 0;
    for (step = 1; step < STEPS && groups < SNAPSHOTS - 1; step++) {
        text_mark(&t);
        edited = 0;
        k = 1 + rand() % 4;
        for (g = 0; g < k; g++) {
            pos = model_len ? (unsigned)(rand() % (int)(model_len + 1)) : 0;
            if (rand() % 3 && model_len < SIZE - 200) {
                n = 1 + (unsigned)(rand() % (rand() % 4 ? 2 : 30));
                for (i = 0; i < n; i++)
                    s[i] = "ab\ncd e\n"[rand() % 8];
                if (text_insert(&t, pos, s, n) == 0)
                    model_insert(pos, s, n);
                edited = 1;
                for (i = 0; i < 5 && model_len < SIZE - 200; i++) {     /* typing on */
                    s[0] = "xy\n"[rand() % 3];
                    text_insert(&t, pos + n + i, s, 1);
                    model_insert(pos + n + i, s, 1);
                }
            } else if (model_len) {
                if (pos == model_len)
                    pos--;
                n = 1 + (unsigned)(rand() % 5);
                if (n > model_len - pos)
                    n = model_len - pos;
                text_delete(&t, pos, n);
                model_delete(pos, n);
                edited = 1;
                for (i = 0; i < 3 && pos > 0; i++) {                    /* Backspace on */
                    pos--;
                    text_delete(&t, pos, 1);
                    model_delete(pos, 1);
                }
            }
            check(&t, step);
        }
        if (!edited)
            continue;                   /* a group with no edit is no step for undo */
        groups++;
        memcpy(snap[groups], model, model_len);
        snap_len[groups] = model_len;
        if (step == STEPS / 2) {
            text_saved(&t);
            if (text_modified(&t))
                fail("modified after save", step);
        }
    }
    /* Undo back as far as the history goes: each state must be a snapshot, in order. */
    for (undone = 0, g = groups; text_undo(&t, &at); undone++) {
        g--;
        if (g < 0)
            fail("undid more groups than were made", undone);
        if (text_length(&t) != snap_len[g] || text_get(&t, 0, SIZE, model) != snap_len[g]
            || memcmp(model, snap[g], snap_len[g]) != 0)
{
            printf("history %u: undo %d reached %u bytes, not group %d's %u\n", history_size, undone, text_length(&t), g,
                   snap_len[g]);
            fail("undo: not the earlier state", undone);
        }
        model_len = snap_len[g];
        check(&t, 10000 + undone);
        if (at > model_len)
            fail("undo: the cursor past the end", undone);
    }
    if (history_size >= sizeof history && g != 0)
        fail("undo stopped before the start with room for all of it", g);
    while (text_redo(&t, &at)) {
        g++;
        if (text_length(&t) != snap_len[g] || text_get(&t, 0, SIZE, model) != snap_len[g]
            || memcmp(model, snap[g], snap_len[g]) != 0)
            fail("redo: not the later state", g);
        model_len = snap_len[g];
        check(&t, 20000 + g);
    }
    if (g != groups)
        fail("redo did not reach the last state", g);
}

int main(void)
{
    text_t t;
    unsigned at;

    run(sizeof history, 1);
    run(sizeof history, 7);
    run(300, 3);                        /* the oldest groups are forgotten */
    run(20, 5);                         /* most edits are too large: history lost */
    /* modified: an edit, its undo, the save point. */
    text_init(&t, data, 100, history, 200);
    if (text_modified(&t))
        fail("a new text is modified", 0);
    text_insert(&t, 0, "abc", 3);
    if (!text_modified(&t))
        fail("an edit did not modify", 0);
    text_undo(&t, &at);
    if (text_modified(&t) || at != 0)
        fail("undo to the start is not clean", 0);
    text_redo(&t, &at);
    text_saved(&t);
    text_insert(&t, 3, "d", 1);         /* must not join the saved record */
    text_undo(&t, &at);
    if (text_modified(&t) || text_length(&t) != 3)
        fail("typing after a save joined the saved record", 0);
    if (text_find(&t, 0, "BC", 2, TEXT_IGNORE_CASE) != 1 || text_find(&t, 0, "BC", 2, 0) != TEXT_NONE)
        fail("find", 0);
    if (text_insert(&t, 0, data, 98) != -1 || text_length(&t) != 3)
        fail("an insert with no room changed the text", 0);
    printf("textbuf_host: ok\n");
    return failures != 0;
}
