/* user/bin/ln.c: /bin/ln, make links.
 *
 * Job: "ln target name" makes NAME a hard link to TARGET (link, 9): one more name for the same inode, on the same
 * volume (EXDEV otherwise), not for a directory (EPERM). "ln -s target name" makes NAME a symbolic link (symlink, 83)
 * whose contents are TARGET, kept as given: a relative target is looked up from the link's directory when the link is
 * followed. Links are made on a pfs volume mounted read-write (docs/PFS.md). Exit status 1 on an error.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

int main(int argc, char **argv)
{
    int symbolic = 0, r;

    if (argc == 4 && strcmp(argv[1], "-s") == 0) {
        symbolic = 1;
        argv++;
        argc--;
    }
    if (argc != 3) {
        dprintf(STDERR_FILENO, "ln: usage: ln [-s] <target> <name>\n");
        return 1;
    }
    r = symbolic ? symlink(argv[1], argv[2]) : link(argv[1], argv[2]);
    if (r < 0) {
        dprintf(STDERR_FILENO, "ln: %s: %s\n", argv[2], strerror(-r));
        return 1;
    }
    return 0;
}
