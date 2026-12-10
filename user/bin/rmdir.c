/* user/bin/rmdir.c: /bin/rmdir, remove empty directories.
 *
 * Job: "rmdir dir ..." removes each directory with the system call rmdir (40): it must be empty (ENOTEMPTY), on a pfs
 * volume mounted read-write (docs/PFS.md), and not a volume's root (EBUSY). Each one that cannot be removed is
 * reported ("rmdir: /mnt/a: Directory not empty"), and the exit status is then 1.
 */
#include <errno.h>
#include <stdio.h>
#include <sys.h>

int main(int argc, char **argv)
{
    int i, r, status = 0;

    if (argc < 2) {
        dprintf(STDERR_FILENO, "rmdir: usage: rmdir <directory> ...\n");
        return 1;
    }
    for (i = 1; i < argc; i++) {
        r = rmdir(argv[i]);
        if (r < 0) {
            dprintf(STDERR_FILENO, "rmdir: %s: %s\n", argv[i], strerror(-r));
            status = 1;
        }
    }
    return status;
}
