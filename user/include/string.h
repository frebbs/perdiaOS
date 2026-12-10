/* user/include/string.h: strings and memory, from the C helpers (user/crt/string.c).
 *
 * The C names and meanings; each is written in C in the static helper library that every C program is linked
 * with (docs/C.md, "The helpers"), so a program carries the routines it calls and no others' code of this file
 * beyond them.
 */
#ifndef STRING_H
#define STRING_H

#include <stddef.h>

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *to, const char *from);
void *memcpy(void *to, const void *from, size_t n);
void *memmove(void *to, const void *from, size_t n);   /* user/crt/memmove.asm: the places may overlap */
void *memset(void *to, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#endif
