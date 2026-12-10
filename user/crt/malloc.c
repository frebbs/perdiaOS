/* user/crt/malloc.c: malloc, calloc, realloc and free for C programs, over the program's break.
 *
 * A perdiaOS program is one segment; the kernel's brk call (kernel/syscall/sys_brk.inc) makes it longer, and the new
 * bytes above the stack are the heap. The allocator is the classic one of "The C Programming Language": the free
 * blocks are a ring in address order, each starting with a header (the next free block and its own size in 4-byte
 * units, header included), a request is served by the first block that is big enough (the rest of it stays free),
 * and a block given back is joined to its free neighbours. The heap grows by at least HEAP_STEP units (1 KB) at a
 * time; when the break cannot move (the segment is at its 64 KB limit, or no memory is free), malloc gives 0 and
 * errno is ENOMEM. Memory is never given back to the kernel. There is one heap and no locking: a program has one
 * thread of its own.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys.h>

#define HEAP_STEP 256                   /* the units (4 bytes each) the break is moved by, at least */
#define BREAK_MAX 0xfff0u               /* a segment's most bytes (docs/EXECUTABLE.md) */

typedef struct header {
    struct header *next;                /* the next free block in the ring (a free block's only use for it) */
    unsigned units;                     /* this block's size in units, this header included */
} header_t;

static header_t base;                   /* the ring's start: a block of no size */
static header_t *ring;                  /* where the last search ended; 0 before the first malloc */

/* morecore: move the break up by at least NU units and put the new bytes in the ring. Gives the ring's place, or 0
 * when the break would not move. */
static header_t *morecore(unsigned nu)
{
    unsigned top, room;
    header_t *block;

    if (nu < HEAP_STEP)
        nu = HEAP_STEP;
    top = (brk(0) + 3u) & ~3u;                  /* the heap starts on a 4-byte boundary */
    room = (BREAK_MAX - top) / 4;
    if (top > BREAK_MAX || room < nu) {
        nu = room;                              /* what the segment has left, if it is enough */
        if (top > BREAK_MAX || nu == 0)
            return 0;
    }
    if (brk(top + nu * 4) != top + nu * 4)
        return 0;
    block = (header_t *)top;
    block->units = nu;
    free(block + 1);
    return ring;
}

/* malloc: SIZE bytes of memory, 4-byte aligned, or 0 (errno ENOMEM) when there is none. */
void *malloc(size_t size)
{
    header_t *prev, *p;
    unsigned nunits;

    if (size > BREAK_MAX - 8) {
        errno = ENOMEM;
        return 0;
    }
    nunits = (size + 3) / 4 + 1;
    prev = ring;
    if (!prev) {
        base.next = ring = prev = &base;
        base.units = 0;
    }
    for (p = prev->next;; prev = p, p = p->next) {
        if (p->units >= nunits) {
            if (p->units == nunits) {
                prev->next = p->next;
            } else {
                p->units -= nunits;             /* the tail of the block is the one given out */
                p += p->units;
                p->units = nunits;
            }
            ring = prev;
            return p + 1;
        }
        if (p == ring && !(p = morecore(nunits))) {
            errno = ENOMEM;
            return 0;
        }
    }
}

/* free: give BLOCK (from malloc, or 0) back: it goes into the ring in its place, joined to the free blocks on
 * either side of it. */
void free(void *block)
{
    header_t *bp, *p;

    if (!block)
        return;
    bp = (header_t *)block - 1;
    for (p = ring; !(bp > p && bp < p->next); p = p->next)
        if (p >= p->next && (bp > p || bp < p->next))
            break;                              /* at the ring's start or end */
    if (bp + bp->units == p->next) {            /* joined to the one above */
        bp->units += p->next->units;
        bp->next = p->next->next;
    } else {
        bp->next = p->next;
    }
    if (p + p->units == bp) {                   /* and to the one below */
        p->units += bp->units;
        p->next = bp->next;
    } else {
        p->next = bp;
    }
    ring = p;
}

/* calloc: room for COUNT things of SIZE bytes, every byte 0; or 0 when there is none (or the product is too big). */
void *calloc(size_t count, size_t size)
{
    unsigned long bytes = (unsigned long)count * size;
    void *block;

    if (bytes > BREAK_MAX) {
        errno = ENOMEM;
        return 0;
    }
    block = malloc((size_t)bytes);
    if (block)
        memset(block, 0, (size_t)bytes);
    return block;
}

/* realloc: BLOCK made SIZE bytes long, its first bytes kept (the smaller of the two sizes); a new place when it
 * must move. 0 when there is no room (BLOCK is then still the caller's); BLOCK 0 is malloc, SIZE 0 is free. */
void *realloc(void *block, size_t size)
{
    header_t *old;
    unsigned have;
    void *fresh;

    if (!block)
        return malloc(size);
    if (!size) {
        free(block);
        return 0;
    }
    old = (header_t *)block - 1;
    have = (old->units - 1) * 4;
    if (size <= have)
        return block;
    fresh = malloc(size);
    if (!fresh)
        return 0;
    memcpy(fresh, block, have);
    free(block);
    return fresh;
}
