/* user/bin/blockdev.c: /bin/blockdev, a block device's size, as Linux's "blockdev --getsz" and "--getsize64" give it.
 *
 * Job: "blockdev --getsz DEVICE" prints the device's size in sectors of 512 bytes, "blockdev --getsize64 DEVICE" in
 * bytes: the whole hard disk (/dev/hda) or a partition of its MBR (/dev/hda1-/dev/hda4). The size is where lseek's
 * SEEK_END puts the position (kernel/fs/blk.inc); the floppies have none yet (EINVAL). It is how a program finds how
 * much room a disk or a partition has before it writes there (step 11e's fdisk and mkfs). Exit status 1 when the
 * arguments are wrong or the device has no size.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

#define SECTOR_SHIFT 9

int main(int argc, char **argv)
{
    int fd, sectors;
    long size;

    if (argc != 3 || (strcmp(argv[1], "--getsz") != 0 && strcmp(argv[1], "--getsize64") != 0)) {
        dprintf(STDERR_FILENO, "blockdev: usage: blockdev --getsz|--getsize64 device\n");
        return 1;
    }
    sectors = strcmp(argv[1], "--getsz") == 0;
    fd = open(argv[2], O_RDONLY, 0);
    if (fd < 0) {
        dprintf(STDERR_FILENO, "blockdev: %s: %s\n", argv[2], strerror(-fd));
        return 1;
    }
    size = lseek(fd, 0L, SEEK_END);
    close(fd);
    if (size < 0) {
        dprintf(STDERR_FILENO, "blockdev: %s: %s\n", argv[2], strerror((int)-size));
        return 1;
    }
    printf("%lu\n", sectors ? (unsigned long)size >> SECTOR_SHIFT : (unsigned long)size);
    return 0;
}
