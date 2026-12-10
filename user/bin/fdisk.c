/* user/bin/fdisk.c: /bin/fdisk, show a hard disk's partitions, or give the whole disk to perdiaOS.
 *
 * Job: "fdisk [DEVICE]" shows the disk's geometry (HDIO_GETGEO: kernel/fs/blk.inc), its size and the MBR's four
 * entries: the active mark, the type, the first sector and the length (docs/PFS.md, "The partition table").
 * "fdisk -i [-y] [DEVICE]" writes a new table with one partition over the whole disk, as tools/mkpfs.py makes it
 * (libpfs, pfs_mbr_partition: active, type 7Fh, from the second track to the last sector), keeping the MBR's code
 * bytes; the old partitions, and so their files, are lost. It asks first, y/N, unless -y; when standard input is not a
 * terminal it does not ask and does nothing (a script must say -y). DEVICE is /dev/hda unless given. A disk with a
 * partition mounted is not written. Exit status: 0 done, 1 not done (said why).
 */
#include <errno.h>
#include <libpfs.h>
#include <stdio.h>
#include <string.h>

static unsigned char mbr[PFS_SECTOR];

/* fail: print "fdisk: WHAT: the error's sentence" and give 1. */
static int fail(const char *what, int error)
{
    fprintf(stderr, "fdisk: %s: %s\n", what, strerror(-error));
    return 1;
}

/* le32: the 4 little-endian bytes at P. */
static unsigned long le32(const unsigned char *p)
{
    unsigned long value;

    memcpy(&value, p, 4);
    return value;
}

/* show: the disk's line and its table. */
static void show(const char *device, const hd_geometry_t *geo, unsigned long total)
{
    unsigned char *e;
    int i;

    printf("%s: %u x %u x %u, %lu sectors, %lu MB\n", device, geo->cylinders, geo->heads, geo->sectors, total,
           total >> 11);
    if (mbr[PFS_MBR_SIGNATURE] != 0x55 || mbr[PFS_MBR_SIGNATURE + 1] != 0xAA) {
        printf("no partition table (sector 0 does not end in 55h AAh)\n");
        return;
    }
    printf("Device     Boot  Type      Start    Sectors     MB\n");
    for (i = 0; i < 4; i++) {
        e = mbr + PFS_MBR_TABLE + i * PFS_MBR_ENTRY;
        if (e[4] == 0)
            continue;
        printf("%s%d  %s   %02Xh  %9lu  %9lu  %5lu\n", device, i + 1, e[0] == PFS_PART_ACTIVE ? "  *" : "   ",
               e[4], le32(e + 8), le32(e + 12), le32(e + 12) >> 11);
    }
}

int main(int argc, char **argv)
{
    const char *device = "/dev/hda";
    int i, init = 0, yes = 0, fd, r;
    hd_geometry_t geo;
    unsigned long total, sectors;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-i") == 0)
            init = 1;
        else if (strcmp(argv[i], "-y") == 0)
            yes = 1;
        else if (argv[i][0] == '-') {
            fprintf(stderr, "fdisk: usage: fdisk [-i [-y]] [device]\n");
            return 1;
        } else
            device = argv[i];
    }
    fd = open(device, init ? O_RDWR : O_RDONLY, 0);
    if (fd < 0)
        return fail(device, fd);
    r = ioctl(fd, HDIO_GETGEO, &geo);
    if (r < 0)
        return fail(device, r);
    total = pfs_sectors(fd);                /* (lseek to the end: back to sector 0 next) */
    r = lseek(fd, 0L, SEEK_SET) < 0 ? -EIO : read(fd, mbr, PFS_SECTOR);
    if (r != PFS_SECTOR)
        return fail(device, r < 0 ? r : -EIO);
    show(device, &geo, total);
    if (!init)
        return 0;
    if (geo.start != 0) {
        fprintf(stderr, "fdisk: %s is a partition: give the whole disk (/dev/hda)\n", device);
        return 1;
    }
    if (pfs_mounted(device)) {
        fprintf(stderr, "fdisk: %s: a partition of it is mounted: unmount it first\n", device);
        return 1;
    }
    if (!yes && !pfs_ask("Write one partition over the whole disk? Every file on it will be lost."))
        return 1;
    sectors = pfs_mbr_partition(mbr, total, &geo);
    if (sectors == 0) {
        fprintf(stderr, "fdisk: %s: too small a disk\n", device);
        return 1;
    }
    if (lseek(fd, 0L, SEEK_SET) < 0 || (r = write(fd, mbr, PFS_SECTOR)) != PFS_SECTOR)
        return fail(device, -EIO);
    printf("%s1: %lu sectors from sector %u (%lu MB), type 7Fh, active\n", device, sectors, geo.sectors,
           sectors >> 11);
    close(fd);
    return 0;
}
