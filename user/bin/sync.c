/* user/bin/sync.c: /bin/sync, write everything changed to the disks now.
 *
 * Job: UNIX's sync: the kernel keeps a pfs volume's changed blocks and inodes in memory and writes them back a few
 * seconds after the disk goes idle, at umount, and at reboot or halt (docs/PFS.md; docs/STORAGE.md, "Writing").
 * "sync" writes them at once, through the system call sync (36), before a disk is taken out or the power goes.
 * Exit status 1 when a write failed (the message names the error).
 */
#include <errno.h>
#include <stdio.h>
#include <sys.h>

int main(void)
{
    int r = sync();

    if (r < 0) {
        dprintf(STDERR_FILENO, "sync: %s\n", strerror(-r));
        return 1;
    }
    return 0;
}
