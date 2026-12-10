/* user/include/stddef.h: the types and constants every C file may need: size_t, NULL, offsetof.
 *
 * perdiaOS's C programs are compiled for the 286 in one 64 KB segment (docs/C.md): a pointer is a 16-bit offset in
 * the program's segment, an int is 16 bits and a long 32, so a size fits an unsigned int.
 */
#ifndef STDDEF_H
#define STDDEF_H

typedef unsigned int size_t;
typedef int ptrdiff_t;

#define NULL ((void *)0)
#define offsetof(type, field) ((size_t)&((type *)0)->field)

#endif
