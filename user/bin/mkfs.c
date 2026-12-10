/* user/bin/mkfs.c: /bin/mkfs, make an empty pfs on a partition.
 *
 * Job: "mkfs [-y] [-L LABEL] DEVICE" makes an empty perdia file system on DEVICE (a partition of the hard disk,
 * /dev/hda1), as tools/mkpfs.py makes one on the host: the same layout and defaults (an inode for every 8 KB, a boot
 * area of 30 blocks for the loader, the superblock's copy in the last block), the root directory and /lost+found
 * (libpfs, pfs_mkfs; docs/PFS.md). Whatever the partition held is lost: mkfs asks first, y/N, unless -y, and when
 * standard input is not a terminal it does not ask and does nothing. A device that is mounted is not written. The
 * label is "perdiaOS" unless -L gives one (at most 16 characters). Exit status: 0 done, 1 not done (said why).
 */
#include <errno.h>
#include <libpfs.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *device = 0, *label = "perdiaOS";
    int i, yes = 0, fd, r;
    unsigned long sectors;
    pfs_super sb;
    char question[80];

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-y") == 0)
            yes = 1;
        else if (strcmp(argv[i], "-L") == 0 && i + 1 < argc)
            label = argv[++i];
        else if (argv[i][0] != '-' && !device)
            device = argv[i];
        else
            device = 0, i = argc;
    }
    if (!device || strlen(label) > 16) {
        fprintf(stderr, "mkfs: usage: mkfs [-y] [-L label] device (a label of at most 16 characters)\n");
        return 1;
    }
    fd = open(device, O_RDWR, 0);
    if (fd < 0) {
        fprintf(stderr, "mkfs: %s: %s\n", device, strerror(-fd));
        return 1;
    }
    sectors = pfs_sectors(fd);
    if (sectors == 0) {
        fprintf(stderr, "mkfs: %s: its size is not known\n", device);
        return 1;
    }
    if (pfs_mounted(device)) {
        fprintf(stderr, "mkfs: %s is mounted: unmount it first\n", device);
        return 1;
    }
    snprintf(question, sizeof question, "Make an empty pfs on %s (%lu MB)? Every file on it will be lost.", device,
             sectors >> 11);
    if (!yes && !pfs_ask(question))
        return 1;
    r = pfs_mkfs(fd, sectors, PFS_BOOT_BLOCKS, label, time(0), &sb);
    if (r < 0) {
        fprintf(stderr, "mkfs: %s: %s\n", device, r == -EINVAL ? "too small for a pfs" : strerror(-r));
        return 1;
    }
    printf("mkfs: %s: %lu blocks of 1024 bytes, %lu inodes, data from block %lu\n", device, sb.blocks, sb.inodes,
           sb.first_data_block);
    close(fd);
    return 0;
}
