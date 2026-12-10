/* user/libtext/text_int.h: what libtext's files share: the edits that write no history (undo and redo use them).
 *
 * text.c makes the edits and keeps the lines; undo.c the history; textio.c reads and writes files. The program's side is
 * user/include/textbuf.h.
 */
#ifndef TEXT_INT_H
#define TEXT_INT_H

#include <textbuf.h>

/* The byte at position P, on whichever side of the gap it is. */
#define TEXT_AT(t, p) ((unsigned char)((p) < (t)->gap ? (t)->data[p] : (t)->data[(p) + (t)->gap_end - (t)->gap]))

int text_raw_insert(text_t *t, unsigned pos, const char *s, unsigned n);
void text_raw_delete(text_t *t, unsigned pos, unsigned n);

#endif
