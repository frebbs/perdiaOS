/* user/include/stdlib.h: memory and process routines of C, from the helpers (user/crt/malloc.c).
 *
 * malloc and its family take their memory from the program's break (brk, kernel/syscall/sys_brk.inc): the heap is
 * the bytes above the program's stack, which grow in steps of 1 KB as it is used, up to the 64 KB the segment may
 * have in all (docs/C.md, "The heap"). A request that cannot be met gives 0 and sets errno to ENOMEM. Blocks
 * are 4-byte aligned. Memory is never given back to the kernel.
 */
#ifndef STDLIB_H
#define STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *block, size_t size);
void free(void *block);
void exit(int status);
int abs(int n);

#endif
