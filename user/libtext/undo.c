/* user/libtext/undo.c: the history of a text's edits: undo, redo, and whether the text is modified.
 *
 * Job: textbuf.h's history. The block t->undo holds RECORDS one after another, oldest first:
 *     kind (1 byte: TEXT_INSERTED or TEXT_DELETED), group (2), position (2), length (2), the bytes, size (2)
 * The size at the end (the record's whole length, TEXT_RECORD_HEADER + the bytes) lets undo walk back from the end.
 * Records below undo_pos are DONE (the text has them); those from undo_pos to undo_len were UNDONE and can be redone.
 * A new edit drops the undone ones (the history is a line, not a tree, as in most editors). Undo takes the records of
 * the last group done and plays each backwards (an insert is deleted, a delete inserted again), newest first; redo
 * plays the next group's forwards. Undoing never runs out of room in the text: each step goes back to a state the
 * text has had.
 *
 * A group is undone whole or not at all: when an edit of it is too large for the block, or making room would drop the
 * group's own first records, the history is emptied and the rest of the group is not written (SKIP, until text_mark).
 *
 * CLEAN is undo_pos at the moment the file was read or saved: the text is modified when undo_pos is elsewhere. An edit
 * never adds to a record that ends at CLEAN (it would change the text without moving undo_pos), and CLEAN becomes
 * TEXT_NONE (modified for good, until the next save) when the records it pointed into are dropped.
 */
#include <string.h>
#include "text_int.h"

#define R_KIND 0                        /* a record's fields, by their offsets */
#define R_GROUP 1
#define R_POS 3
#define R_LEN 5
#define R_BYTES 7

/* get16: the little-endian word at P. */
static unsigned get16(const unsigned char *p)
{
    return p[0] | (p[1] << 8);
}

/* put16: V as a little-endian word at P. */
static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

/* drop_oldest: forget the oldest group, to make room (the records move down). */
static void drop_oldest(text_t *t)
{
    unsigned group = get16(t->undo + R_GROUP), gone = 0;

    while (gone < t->undo_len && get16(t->undo + gone + R_GROUP) == group)
        gone += TEXT_RECORD_HEADER + get16(t->undo + gone + R_LEN);
    if (group == t->group) {            /* the group being made is the only one: it cannot be undone whole */
        t->lost = 1;
        t->skip = 1;
    }
    memmove(t->undo, t->undo + gone, t->undo_len - gone);
    t->undo_len -= gone;
    t->undo_pos = t->undo_pos > gone ? t->undo_pos - gone : 0;
    if (t->clean != TEXT_NONE)
        t->clean = t->clean >= gone ? t->clean - gone : TEXT_NONE;
}

/* merge: add the edit (KIND, N bytes of S at POS) to the last record when it continues it: typing at the end of the
 * last insert, Delete at the last delete's place, Backspace just before it. 1 when it did. */
static int merge(text_t *t, int kind, unsigned pos, const char *s, unsigned n)
{
    unsigned char *r;
    unsigned rpos, rlen;

    if (!t->merge || t->undo_len == 0 || t->clean == t->undo_len || t->undo_size - t->undo_len < n)
        return 0;
    r = t->undo + t->undo_len - get16(t->undo + t->undo_len - 2);
    if (r[R_KIND] != kind || get16(r + R_GROUP) != t->group)
        return 0;
    rpos = get16(r + R_POS);
    rlen = get16(r + R_LEN);
    if (pos == rpos + (kind == TEXT_INSERTED ? rlen : 0))
        memcpy(r + R_BYTES + rlen, s, n);                   /* after it */
    else if (kind == TEXT_DELETED && pos + n == rpos) {
        memmove(r + R_BYTES + n, r + R_BYTES, rlen);         /* before it */
        memcpy(r + R_BYTES, s, n);
        put16(r + R_POS, pos);
    } else
        return 0;
    put16(r + R_LEN, rlen + n);
    put16(r + R_BYTES + rlen + n, TEXT_RECORD_HEADER + rlen + n);
    t->undo_len += n;
    t->undo_pos = t->undo_len;
    return 1;
}

/* text_record: write an edit in the history (KIND TEXT_INSERTED or TEXT_DELETED, the N bytes of S, at POS), before it
 * is made. The undone records go; the oldest groups go when the block is full; an edit larger than the block forgets
 * the whole history (lost). */
void text_record(text_t *t, int kind, unsigned pos, const char *s, unsigned n)
{
    unsigned need = TEXT_RECORD_HEADER + n;
    unsigned char *r;

    if (t->undo_size == 0 || t->skip) { /* no history, or this group could not be kept whole */
        t->clean = TEXT_NONE;
        return;
    }
    if (t->undo_pos < t->undo_len) {    /* a new edit after undo: what was undone cannot be redone */
        t->undo_len = t->undo_pos;
        if (t->clean != TEXT_NONE && t->clean > t->undo_len)
            t->clean = TEXT_NONE;
    }
    if (merge(t, kind, pos, s, n))
        return;
    if (t->undo_size < TEXT_RECORD_HEADER || n > t->undo_size - TEXT_RECORD_HEADER) {
        t->undo_len = t->undo_pos = 0;
        t->clean = TEXT_NONE;
        t->lost = 1;
        t->skip = 1;
        t->merge = 0;
        return;
    }
    while (t->undo_size - t->undo_len < need && !t->skip)
        drop_oldest(t);
    if (t->skip) {
        t->clean = TEXT_NONE;
        return;
    }
    r = t->undo + t->undo_len;
    r[R_KIND] = (unsigned char)kind;
    put16(r + R_GROUP, t->group);
    put16(r + R_POS, pos);
    put16(r + R_LEN, n);
    memcpy(r + R_BYTES, s, n);
    put16(r + R_BYTES + n, need);
    t->undo_len += need;
    t->undo_pos = t->undo_len;
    t->merge = 1;
}

/* text_mark: the edits from here on are a new group (a new step for undo), and add to no earlier record. */
void text_mark(text_t *t)
{
    t->group++;
    t->merge = 0;
    t->skip = 0;
}

/* text_undo: undo the last group done; 1 and POS the place of its first edit (where the cursor goes), or 0 when
 * nothing is left to undo. */
int text_undo(text_t *t, unsigned *pos)
{
    unsigned char *r;
    unsigned group, rpos, rlen;

    if (t->undo_pos == 0)
        return 0;
    group = get16(t->undo + t->undo_pos - get16(t->undo + t->undo_pos - 2) + R_GROUP);
    while (t->undo_pos > 0) {
        r = t->undo + t->undo_pos - get16(t->undo + t->undo_pos - 2);
        if (get16(r + R_GROUP) != group)
            break;
        rpos = get16(r + R_POS);
        rlen = get16(r + R_LEN);
        if (r[R_KIND] == TEXT_INSERTED) {
            text_raw_delete(t, rpos, rlen);
            *pos = rpos;
        } else {
            text_raw_insert(t, rpos, (const char *)r + R_BYTES, rlen);
            *pos = rpos + rlen;
        }
        t->undo_pos = (unsigned)(r - t->undo);
    }
    t->merge = 0;
    return 1;
}

/* text_redo: make the next group undone again; 1 and POS the place after its last edit, or 0 when there is none. */
int text_redo(text_t *t, unsigned *pos)
{
    unsigned char *r;
    unsigned group, rpos, rlen;

    if (t->undo_pos == t->undo_len)
        return 0;
    group = get16(t->undo + t->undo_pos + R_GROUP);
    while (t->undo_pos < t->undo_len) {
        r = t->undo + t->undo_pos;
        if (get16(r + R_GROUP) != group)
            break;
        rpos = get16(r + R_POS);
        rlen = get16(r + R_LEN);
        if (r[R_KIND] == TEXT_INSERTED) {
            text_raw_insert(t, rpos, (const char *)r + R_BYTES, rlen);
            *pos = rpos + rlen;
        } else {
            text_raw_delete(t, rpos, rlen);
            *pos = rpos;
        }
        t->undo_pos += TEXT_RECORD_HEADER + rlen;
    }
    t->merge = 0;
    return 1;
}

/* text_modified: is the text other than when it was last read or saved? */
int text_modified(const text_t *t)
{
    return t->clean != t->undo_pos;
}

/* text_saved: the text as it is now is the file's. */
void text_saved(text_t *t)
{
    t->clean = t->undo_pos;
    text_mark(t);                       /* an edit after the save is a step of its own */
}
