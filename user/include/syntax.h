/* user/include/syntax.h: libtext's colouring of source text: a line's bytes sorted into classes by the language.
 *
 * user/libtext/syntax.c (its header says what each language colours) is shared by the terminal's editor (/bin/edit)
 * and the windowed one (/apps/bin/notes): each gives every byte of a line a CLASS, and each editor has its own table
 * from a class to its colours. Only a C block comment crosses lines: a line's STATE (1: it starts inside one) is
 * handed from one line to the next by syntax_line, and found for the first line drawn by syntax_state.
 */
#ifndef SYNTAX_H
#define SYNTAX_H

#include <textbuf.h>

/* The languages, chosen by a file's name (syntax_of). */
#define SYN_NONE 0
#define SYN_ASM 1
#define SYN_C 2
#define SYN_SH 3
#define SYN_CONF 4

/* The classes of a byte. */
#define SYN_TEXT 0                      /* plain text, punctuation */
#define SYN_KEYWORD 1                   /* keywords, instructions, a setting's name */
#define SYN_TYPE 2                      /* C's types, registers, sections */
#define SYN_PREPROC 3                   /* #include, %define, db, $variables */
#define SYN_STRING 4
#define SYN_NUMBER 5
#define SYN_COMMENT 6
#define SYN_LABEL 7                     /* an assembly label ("name:") */
#define SYN_CLASSES 8

int syntax_of(const char *path);        /* SYN_NONE when the name says nothing */
int syntax_line(int lang, const char *s, int n, unsigned char *cls, int state);  /* gives the state at its end */
int syntax_state(const text_t *t, unsigned pos);    /* the state at POS (a line's start): inside a C comment or not */

#endif
