/* user/libpfs/mounts.c: is a disk mounted? Read from /dev/mounts, for the programs that write a disk raw.
 *
 * Job: pfs_mounted (user/include/libpfs.h). fdisk, mkfs and install write a disk's sectors through its block device,
 * past the file system, and fsck repairs one so: done to a volume the kernel has mounted read-write, that would mix
 * two writers of one disk, so they look first. /dev/mounts (kernel/fs/dev.inc) has a line a file system, Linux's
 * /proc/mounts format: "/dev/hda1 / pfs rw 0 0". A line whose device starts with the name asked for is that
 * device's, or a partition's of it; its fourth word says ro or rw.
 */
#include <libpfs.h>
#include <string.h>

#define MOUNTS_SIZE 512

static char text[MOUNTS_SIZE];

int pfs_mounted(const char *device)
{
    int fd = open("/dev/mounts", O_RDONLY, 0), got, state = 0;
    unsigned n = strlen(device);
    char *line, *p;

    if (fd < 0)
        return 0;
    got = read(fd, text, MOUNTS_SIZE - 1);
    close(fd);
    if (got <= 0)
        return 0;
    text[got] = 0;
    for (line = text; *line; line = p) {
        for (p = line; *p && *p != '\n'; p++)
            ;
        if (*p)
            *p++ = 0;
        if (strncmp(line, device, n) != 0)
            continue;
        if (state < 1)
            state = 1;
        while (*line && strncmp(line, " rw ", 4) != 0)
            line++;
        if (*line)
            state = 2;
    }
    return state;
}
