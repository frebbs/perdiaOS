/* user/crt/exit.c: exit and abs, the two small routines of C's <stdlib.h> that need no memory.
 *
 * exit ends the program at once: there are no atexit handlers and no streams to flush (stdio.h writes as it goes).
 */
#include <stdlib.h>
#include <sys.h>

/* exit: end the program with STATUS. Does not return. */
void exit(int status)
{
    _exit(status);
}

/* abs: the size of N without its sign. */
int abs(int n)
{
    return n < 0 ? -n : n;
}
