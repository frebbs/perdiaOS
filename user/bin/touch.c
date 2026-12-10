/* user/bin/touch.c: /bin/touch, make files or set their times to now.
 *
 * Job: "touch file ..." sets each file's access and modification times to now (utime, 30, with no times), or makes it
 * empty when it is not there (open with O_CREAT), as UNIX's touch does without options. On a pfs volume mounted
 * read-write (docs/PFS.md), or in /tmp for a new file. Exit status 1 on an error.
 */
#include <errno.h>
#include <stdio.h>
#include <sys.h>

#define FILE_MODE 0644

int main(int argc, char **argv)
{
    int i, r, status = 0;

    if (argc < 2) {
        dprintf(STDERR_FILENO, "touch: usage: touch <file> ...\n");
        return 1;
    }
    for (i = 1; i < argc; i++) {
        r = utime(argv[i], 0);
        if (r == -ENOENT) {
            r = open(argv[i], O_WRONLY | O_CREAT, FILE_MODE);
            if (r >= 0)
                r = close(r);
        }
        if (r < 0) {
            dprintf(STDERR_FILENO, "touch: %s: %s\n", argv[i], strerror(-r));
            status = 1;
        }
    }
    return status;
}
