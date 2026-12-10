/* tests/c/pextest.c: a small C program whose PEX file repo.c_pex checks against the linker's map.
 *
 * Job: give tests/c_pex_test.py one thing of each kind a C program's image holds: code (main, and a function
 * reached through a pointer), a constant string, an initialised variable (in the data, with a known value), an
 * uninitialised array (in the bss), and one import from /lib/libc.so (put_newline), so the header's sizes, its
 * entry, its version and its import table can each be compared with where the linker put things. It is built as a
 * program is (cmake/c.cmake) but not put on the floppy.
 */
#include <libc_so.h>
#include <string.h>

unsigned initialised = 0x1234;          /* the test finds 34h 12h at this symbol's place in the file */
char zeroed[300];                       /* in the bss: not in the file */

/* twice: double N (called through a pointer, so its address is an offset in the one segment). */
static int twice(int n)
{
    return n * 2;
}

int (*volatile through)(int) = twice;

/* main: use each of them, so none is left out. */
int main(int argc, char **argv)
{
    (void)argv;
    strcpy(zeroed, "pextest");
    libc_put_newline();
    return through(argc) + (int)initialised + (int)strlen(zeroed);
}
