/* user/bin/chmod.c: /bin/chmod, change files' permissions.
 *
 * Job: "chmod mode file ..." sets each file's permissions (chmod, 15) to MODE, an octal number of up to four digits
 * (755: rwxr-xr-x; 4755 with the set-uid bit), as UNIX's chmod takes it; symbolic modes (u+x) are not read. On a pfs
 * volume mounted read-write (docs/PFS.md); elsewhere EROFS. Exit status 1 on an error.
 */
#include <errno.h>
#include <stdio.h>
#include <sys.h>

#define MODE_BITS 07777

/* octal: the octal number TEXT, or -1 when it is not one (or has bits past MODE_BITS). */
static int octal(const char *text)
{
    int value = 0;

    if (*text == 0)
        return -1;
    for (; *text; text++) {
        if (*text < '0' || *text > '7')
            return -1;
        value = value * 8 + (*text - '0');
        if (value > MODE_BITS)
            return -1;
    }
    return value;
}

int main(int argc, char **argv)
{
    int i, r, mode, status = 0;

    if (argc < 3 || (mode = octal(argv[1])) < 0) {
        dprintf(STDERR_FILENO, "chmod: usage: chmod <octal mode> <file> ...\n");
        return 1;
    }
    for (i = 2; i < argc; i++) {
        r = chmod(argv[i], mode);
        if (r < 0) {
            dprintf(STDERR_FILENO, "chmod: %s: %s\n", argv[i], strerror(-r));
            status = 1;
        }
    }
    return status;
}
