/* user/include/textbuf.h: libtext, a text being edited: its bytes, its lines, undo and redo, search.
 *
 * libtext (user/libtext/, a static library) holds the text of a file being edited, for the terminal's editor
 * (/bin/edit) and for a windowed one: what it knows is text, not screens or keys. The text is a GAP BUFFER: one block
 * of memory the program gives (text_init), holding the text with a gap of free bytes at the place of the last edit;
 * typing fills the gap, and an edit elsewhere first moves the gap there (memmove of the bytes between). So typing costs
 * nothing per byte and the text needs no memory beyond its own bytes and the gap: a line is the bytes up to a newline
 * (LF), not a record of its own. A POSITION is a byte's offset in the text (0 to text_length), a LINE number counts
 * from 0. Finding a line's start scans for newlines from the last line found (kept in the text_t), so moving a few
 * lines, or drawing a screen of them, scans only those.
 *
 * UNDO AND REDO: every edit is written into a second block the program gives, as a RECORD: inserted or deleted, the
 * position, the bytes. Undo plays the records back the other way, redo again. Edits made between two text_mark calls
 * are one GROUP, undone together (a word typed, a line cut, a "replace all"); typing at the end of the last insert, or
 * deleting next to the last delete, adds to that record instead of making a new one. When the block is full the oldest
 * groups are forgotten; an edit too large for the block forgets everything before it (text_t.lost says so). The text
 * is MODIFIED when it is not at the point of the history where it was last read or saved.
 */
#ifndef TEXTBUF_H
#define TEXTBUF_H

#define TEXT_NONE 0xFFFFu               /* no position: not found */
#define TEXT_IGNORE_CASE 1              /* text_find: A and a are the same */
#define TEXT_RECORD_HEADER 9            /* an undo record's bytes besides its text */

typedef struct text_t {
    char *data;                         /* the text and its gap */
    unsigned size;                      /* the block's bytes: the text's most */
    unsigned gap, gap_end;              /* the gap: data[gap] to data[gap_end - 1] */
    unsigned lines;                     /* the newlines, plus one */
    unsigned cache_line, cache_pos;     /* a line known and its start */
    unsigned char *undo;                /* the history's block, */
    unsigned undo_size;                 /*   its bytes, */
    unsigned undo_len;                  /*   those holding records (done, then undone), */
    unsigned undo_pos;                  /*   those holding records done: undo goes back from here, redo on */
    unsigned group;                     /* the group the next edit belongs to */
    unsigned clean;                     /* undo_pos when the text was read or saved; TEXT_NONE when it cannot be */
    unsigned char merge;                /* the next edit may add to the last record */
    unsigned char lost;                 /* history was forgotten to make room for an edit too large for it */
    unsigned char skip;                 /* the group being made is not written (it did not fit whole) */
} text_t;

/* The text (user/libtext/text.c). */
void text_init(text_t *t, char *data, unsigned size, unsigned char *undo, unsigned undo_size);
void text_clear(text_t *t);             /* no text, no history, not modified */
unsigned text_length(const text_t *t);
unsigned text_room(const text_t *t);    /* the bytes that can still be added */
int text_at(const text_t *t, unsigned pos);          /* the byte at POS (0 to length - 1), as unsigned */
unsigned text_get(const text_t *t, unsigned pos, unsigned n, char *out);   /* N bytes from POS (fewer at the end) */
unsigned text_lines(const text_t *t);
unsigned text_line_start(text_t *t, unsigned line);  /* LINE past the last: the last line's start */
unsigned text_line_end(const text_t *t, unsigned pos);   /* the newline ending POS's line, or the text's end */
unsigned text_line_of(text_t *t, unsigned pos);
int text_insert(text_t *t, unsigned pos, const char *s, unsigned n);   /* 0, or -1 when there is no room */
void text_delete(text_t *t, unsigned pos, unsigned n);
unsigned text_find(const text_t *t, unsigned from, const char *s, unsigned n, int flags);  /* TEXT_NONE: none */

/* The history (user/libtext/undo.c). */
void text_mark(text_t *t);              /* the next edit starts a new group */
int text_undo(text_t *t, unsigned *pos); /* 1 when a group was undone (POS: where), 0 when there is none */
int text_redo(text_t *t, unsigned *pos);
int text_modified(const text_t *t);
void text_saved(text_t *t);             /* the text as it is now is the file's */
void text_record(text_t *t, int kind, unsigned pos, const char *s, unsigned n);  /* (text.c's edits call it) */
#define TEXT_INSERTED 1
#define TEXT_DELETED 2

/* Files (user/libtext/textio.c): 0, or -errno (-EFBIG: the file does not fit). */
int text_read(text_t *t, int fd);
int text_write(text_t *t, int fd);

#endif
