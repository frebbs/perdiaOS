/* user/bin/mkdir.c: /bin/mkdir, make directories.
 *
 * Job: "mkdir dir ..." makes each directory with the system call mkdir (39), rwxr-xr-x. Directories can be made on a
 * pfs volume mounted read-write (docs/PFS.md); elsewhere the disk is read-only (EROFS), and /tmp has none. Each one
 * that cannot be made is reported ("mkdir: /mnt/a: File exists"), and the exit status is then 1.
 */
#include <errno.h>
#include <stdio.h>
#include <sys.h>

#define DIR_MODE 0755

int main(int argc, char **argv)
{
    int i, r, status = 0;

    if (argc < 2) {
        dprintf(STDERR_FILENO, "mkdir: usage: mkdir <directory> ...\n");
        return 1;
    }
    for (i = 1; i < argc; i++) {
        r = mkdir(argv[i], DIR_MODE);
        if (r < 0) {
            dprintf(STDERR_FILENO, "mkdir: %s: %s\n", argv[i], strerror(-r));
            status = 1;
        }
    }
    return status;
}
