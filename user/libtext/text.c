/* user/libtext/text.c: the gap buffer: the text's bytes, its lines, its edits and the search.
 *
 * Job: textbuf.h's text (its header says what a gap buffer is). The invariants, which every routine keeps:
 *   - data[0 .. gap) is the text's start and data[gap_end .. size) its end; the text's length is size minus the gap's;
 *   - lines is one more than the newlines in the text;
 *   - cache_pos is the start of line cache_line (0 or a position just after a newline), so a line's start is found
 *     by scanning from there: forward, or back, or from the text's start when that is nearer.
 * An insert or a delete before the cached line moves it with them (by the bytes and the newlines); one that cuts
 * through it drops it back to line 0. Each edit goes through text_raw_insert or text_raw_delete, which write no history;
 * text_insert and text_delete write it first (undo.c) and are what a program calls.
 */
#include <string.h>
#include "text_int.h"

/* text_init: T holds no text, in the SIZE bytes at DATA, with UNDO_SIZE bytes at UNDO for its history (0: none). */
void text_init(text_t *t, char *data, unsigned size, unsigned char *undo, unsigned undo_size)
{
    t->data = data;
    t->size = size;
    t->undo = undo;
    t->undo_size = undo_size;
    text_clear(t);
}

/* text_clear: no text, no history, not modified. */
void text_clear(text_t *t)
{
    t->gap = 0;
    t->gap_end = t->size;
    t->lines = 1;
    t->cache_line = t->cache_pos = 0;
    t->undo_len = t->undo_pos = 0;
    t->group = 0;
    t->clean = 0;
    t->merge = 0;
    t->lost = 0;
    t->skip = 0;
}

/* text_length: the text's bytes. */
unsigned text_length(const text_t *t)
{
    return t->size - (t->gap_end - t->gap);
}

/* text_room: the bytes that can still be added: the gap's. */
unsigned text_room(const text_t *t)
{
    return t->gap_end - t->gap;
}

/* text_at: the byte at POS, which must be below the length. */
int text_at(const text_t *t, unsigned pos)
{
    return TEXT_AT(t, pos);
}

/* text_get: copy N bytes from POS to OUT (fewer when the text ends first); gives the bytes copied. */
unsigned text_get(const text_t *t, unsigned pos, unsigned n, char *out)
{
    unsigned length = text_length(t), i;

    if (pos >= length)
        return 0;
    if (n > length - pos)
        n = length - pos;
    for (i = 0; i < n; i++)
        out[i] = (char)TEXT_AT(t, pos + i);
    return n;
}

/* text_lines: the lines: one more than the newlines (a text ending in a newline has an empty last line). */
unsigned text_lines(const text_t *t)
{
    return t->lines;
}

/* newlines: the newlines among the N bytes from POS. */
static unsigned newlines(const text_t *t, unsigned pos, unsigned n)
{
    unsigned count = 0;

    for (; n; n--, pos++)
        if (TEXT_AT(t, pos) == '\n')
            count++;
    return count;
}

/* text_line_start: the position where LINE starts (the last line's start for a LINE past it); it is remembered. */
unsigned text_line_start(text_t *t, unsigned line)
{
    unsigned pos = t->cache_pos, at = t->cache_line;

    if (line >= t->lines)
        line = t->lines - 1;
    if (line < at && line < at - line) {
        pos = 0;                        /* nearer the start than the line known */
        at = 0;
    }
    while (at < line) {                 /* forward: past each newline */
        while (TEXT_AT(t, pos) != '\n')
            pos++;
        pos++;
        at++;
    }
    while (at > line) {                 /* back: over the newline ending the line before, to its start */
        pos--;
        while (pos > 0 && TEXT_AT(t, pos - 1) != '\n')
            pos--;
        at--;
    }
    t->cache_line = line;
    t->cache_pos = pos;
    return pos;
}

/* text_line_end: the position of the newline that ends the line POS is in, or the text's length on the last line. */
unsigned text_line_end(const text_t *t, unsigned pos)
{
    unsigned length = text_length(t);

    while (pos < length && TEXT_AT(t, pos) != '\n')
        pos++;
    return pos;
}

/* text_line_of: the line POS is in (POS may be the length: the last line). */
unsigned text_line_of(text_t *t, unsigned pos)
{
    unsigned length = text_length(t), at;

    if (pos > length)
        pos = length;
    if (pos >= t->cache_pos) {          /* forward from the line known, remembering each line passed */
        for (at = t->cache_pos; at < pos; at++)
            if (TEXT_AT(t, at) == '\n') {
                t->cache_line++;
                t->cache_pos = at + 1;
            }
        return t->cache_line;
    }
    if (pos < t->cache_pos - pos)       /* nearer the start */
        return newlines(t, 0, pos);
    return t->cache_line - newlines(t, pos, t->cache_pos - pos);
}

/* move_gap: put the gap at POS: the bytes between it and POS go to its other side. */
static void move_gap(text_t *t, unsigned pos)
{
    unsigned n;

    if (pos < t->gap) {
        n = t->gap - pos;
        memmove(t->data + t->gap_end - n, t->data + pos, n);
        t->gap = pos;
        t->gap_end -= n;
    } else if (pos > t->gap) {
        n = pos - t->gap;
        memmove(t->data + t->gap, t->data + t->gap_end, n);
        t->gap += n;
        t->gap_end += n;
    }
}

/* text_raw_insert: N bytes of S at POS, with no history; 0, or -1 when the gap is too small (nothing changes). */
int text_raw_insert(text_t *t, unsigned pos, const char *s, unsigned n)
{
    unsigned count = 0, i;

    if (n > t->gap_end - t->gap)
        return -1;
    move_gap(t, pos);
    memcpy(t->data + t->gap, s, n);
    t->gap += n;
    for (i = 0; i < n; i++)
        if (s[i] == '\n')
            count++;
    t->lines += count;
    if (pos < t->cache_pos) {           /* before the line known: it moves on (at its start it stays its start) */
        t->cache_pos += n;
        t->cache_line += count;
    }
    return 0;
}

/* text_raw_delete: the N bytes from POS go, with no history. */
void text_raw_delete(text_t *t, unsigned pos, unsigned n)
{
    unsigned count = newlines(t, pos, n);

    if (pos + n < t->cache_pos) {       /* wholly before the newline ending the line before: it moves back */
        t->cache_pos -= n;
        t->cache_line -= count;
    } else if (pos < t->cache_pos) {    /* through that newline or its start: forget it */
        t->cache_pos = 0;
        t->cache_line = 0;
    }
    move_gap(t, pos);
    t->gap_end += n;
    t->lines -= count;
}

/* text_insert: N bytes of S at POS, written in the history; 0, or -1 when there is no room (nothing changes). */
int text_insert(text_t *t, unsigned pos, const char *s, unsigned n)
{
    if (n == 0)
        return 0;
    if (n > text_room(t))
        return -1;
    text_record(t, TEXT_INSERTED, pos, s, n);
    return text_raw_insert(t, pos, s, n);
}

/* text_delete: the N bytes from POS go (fewer at the end), written in the history. */
void text_delete(text_t *t, unsigned pos, unsigned n)
{
    unsigned length = text_length(t);

    if (pos >= length)
        return;
    if (n > length - pos)
        n = length - pos;
    if (n == 0)
        return;
    move_gap(t, pos);                   /* the bytes going are just past the gap, whole: the history copies them */
    text_record(t, TEXT_DELETED, pos, t->data + t->gap_end, n);
    text_raw_delete(t, pos, n);
}

/* lower: C in lower case, for a letter of ASCII. */
static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* text_find: the first position from FROM where the N bytes of S are, or TEXT_NONE; TEXT_IGNORE_CASE in FLAGS makes
 * letters match in either case. */
unsigned text_find(const text_t *t, unsigned from, const char *s, unsigned n, int flags)
{
    unsigned length = text_length(t), pos, i;
    int a, b;

    if (n == 0 || n > length)
        return TEXT_NONE;
    for (pos = from; pos <= length - n; pos++) {
        for (i = 0; i < n; i++) {
            a = TEXT_AT(t, pos + i);
            b = (unsigned char)s[i];
            if (flags & TEXT_IGNORE_CASE) {
                a = lower(a);
                b = lower(b);
            }
            if (a != b)
                break;
        }
        if (i == n)
            return pos;
    }
    return TEXT_NONE;
}
