/* user/bin/install.c: /bin/install, perdiaOS put on the hard disk, to start from it.
 *
 * Job: the installer (PLAN.md, step 11's plan; docs/INSTALL.md). "install [-y]" shows the hard disk it found
 * (/dev/hda, its geometry and size), says that everything on it will be erased and asks y/N (-y asks nothing: the
 * tests), then, in order:
 *   1. the MBR: one partition over the whole disk (libpfs, pfs_mbr_partition, as "fdisk -i" writes it: active, type
 *      7Fh, from the second track) and /boot/mbr.bin's code before the table (boot/mbr.asm: it loads the active
 *      partition's boot block), in one write of sector 0;
 *   2. an empty pfs on /dev/hda1 (libpfs, pfs_mkfs, as "mkfs" makes it);
 *   3. the partition's loader, /boot/pfsboot.bin (docs/BOOT.md): its first 1024 bytes, the boot block, to block 0, the
 *      rest, the second stage, to the boot area (blocks 2 on, at most 30 KB), as tools/pfs.py's write_boot_code;
 *   4. /dev/hda1 mounted on /mnt, and the running system's tree copied onto it through ordinary file calls:
 *      directories, files, their permissions and times; the kernel, /kernel.bin of the floppy, to /boot/kernel,
 *      where the loader looks for it. /dev, /tmp and /mnt are made empty (the kernel's own and the mount point);
 *      /apps is copied as any directory, so when the applications disk is mounted there (drive B:, apps(7)) its
 *      programs go onto the hard disk too, and an installed system has them without a floppy (/etc/rc then leaves
 *      drive B: alone: "ifmissing /apps/bin"); lost+found directories are not copied;
 *   5. sync, umount, and "remove the floppy and restart".
 * Everything it needs is checked before the disk is touched: the hard disk, the two loaders, the kernel, and that no
 * partition of the disk is mounted (an installed system cannot install over itself). A failure after that stops
 * with its reason; the disk is then not bootable until install runs again. Exit status: 0 installed, 1 not.
 */
#include <errno.h>
#include <libpfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISK "/dev/hda"
#define PART "/dev/hda1"
#define TARGET "/mnt"
#define MBR_CODE "/boot/mbr.bin"
#define LOADER "/boot/pfsboot.bin"
#define KERNEL "/kernel.bin"
#define KERNEL_TO "/mnt/boot/kernel"
#define COPY_SIZE 4096
#define DIRENTS_SIZE 512
#define DEPTH_MAX 12
#define DIRENT_NAME_OFFSET 10           /* a getdents record's name: after its inode, offset and length */

static unsigned char sector[PFS_SECTOR];
static char copy[COPY_SIZE];
static char from[PATH_MAX], to[PATH_MAX];
static unsigned long files, directories, bytes;

/* fail: "install: WHAT: the error's sentence", and 1 (the exit status). */
static int fail(const char *what, int error)
{
    fprintf(stderr, "install: %s: %s\n", what, strerror(-error));
    return 1;
}

/* copy_file: the file FROM to TO, its mode and times as ST says; 0 or -errno (said). */
static int copy_file(const char *src, const char *dst, const stat_t *st)
{
    int in, out, got, put;
    struct utimbuf times;

    in = open(src, O_RDONLY, 0);
    if (in < 0)
        return fail(src, in), in;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        close(in);
        return fail(dst, out), out;
    }
    for (;;) {
        got = read(in, copy, COPY_SIZE);
        if (got <= 0) {
            if (got < 0)
                fail(src, got);
            break;
        }
        put = write(out, copy, got);
        if (put != got) {
            got = put < 0 ? put : -ENOSPC;
            fail(dst, got);
            break;
        }
        bytes += got;
    }
    close(in);
    close(out);
    if (got < 0)
        return got;
    chmod(dst, st->mode & 07777);
    times.actime = st->atime;
    times.modtime = st->mtime;
    utime(dst, &times);
    files++;
    return 0;
}

/* skipped: a name not copied: "." and "..", lost+found, and in the root the kernel's directories, the mount point and
 * the kernel itself (copied to /boot/kernel). Directories of the root that are made empty give 2. */
static int skipped(const char *name, int root)
{
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || strcmp(name, "lost+found") == 0)
        return 1;
    if (!root)
        return 0;
    if (strcmp(name, "dev") == 0 || strcmp(name, "tmp") == 0 || strcmp(name, "mnt") == 0)
        return 2;
    return strcmp(name, "kernel.bin") == 0;
}

/* copy_dir: the directory at FROM (its path FLEN long) into TO (TLEN long), and everything under it. */
static int copy_dir(unsigned flen, unsigned tlen, int depth)
{
    int fd, got, off, r = 0, skip;
    char *entries, *name;
    unsigned n;
    stat_t st;
    struct utimbuf times;

    fd = open(flen ? from : "/", O_RDONLY, 0);
    if (fd < 0)
        return fail(flen ? from : "/", fd), fd;
    entries = malloc(DIRENTS_SIZE);
    if (!entries) {
        close(fd);
        return fail(from, -ENOMEM), -ENOMEM;
    }
    while (r == 0 && (got = getdents(fd, entries, DIRENTS_SIZE)) > 0) {
        for (off = 0; r == 0 && off < got; off += ((dirent_t *)(entries + off))->reclen) {
            name = entries + off + DIRENT_NAME_OFFSET;
            skip = skipped(name, depth == 0);
            if (skip == 1)
                continue;
            n = strlen(name);
            if (flen + n + 2 > PATH_MAX || tlen + n + 2 > PATH_MAX) {
                fail(name, -ENAMETOOLONG);
                r = -ENAMETOOLONG;
                break;
            }
            from[flen] = to[tlen] = '/';
            strcpy(from + flen + 1, name);
            strcpy(to + tlen + 1, name);
            r = stat(from, &st);
            if (r < 0) {
                fail(from, r);
            } else if (S_ISDIR(st.mode)) {
                r = mkdir(to, st.mode & 07777);
                if (r < 0 && r != -EEXIST)
                    fail(to, r);
                else if (skip == 2 || depth >= DEPTH_MAX)
                    r = 0;
                else {
                    if (depth == 0)
                        printf("install: copying %s\n", from);
                    r = copy_dir(flen + n + 1, tlen + n + 1, depth + 1);
                }
                if (r == 0) {
                    times.actime = st.atime;
                    times.modtime = st.mtime;
                    utime(to, &times);
                    directories++;
                }
            } else if (S_ISREG(st.mode))
                r = copy_file(from, to, &st);
            from[flen] = to[tlen] = 0;
        }
    }
    free(entries);
    close(fd);
    return r < 0 ? r : got < 0 ? fail(from, got), got : 0;
}

/* write_mbr: the new partition table and the MBR's code (MBR_CODE) in sector 0 of the disk FD. */
static int write_mbr(int fd, unsigned long total, const hd_geometry_t *geo)
{
    int code, got;
    unsigned long sectors;

    if (lseek(fd, 0L, SEEK_SET) < 0 || read(fd, sector, PFS_SECTOR) != PFS_SECTOR)
        return fail(DISK, -EIO);
    sectors = pfs_mbr_partition(sector, total, geo);
    if (!sectors) {
        fprintf(stderr, "install: %s: too small a disk\n", DISK);
        return 1;
    }
    code = open(MBR_CODE, O_RDONLY, 0);
    if (code < 0)
        return fail(MBR_CODE, code);
    got = read(code, copy, PFS_MBR_CODE + 1);
    close(code);
    if (got <= 0 || got > PFS_MBR_CODE)
        return fail(MBR_CODE, -EINVAL);
    memcpy(sector, copy, got);
    if (lseek(fd, 0L, SEEK_SET) < 0 || write(fd, sector, PFS_SECTOR) != PFS_SECTOR)
        return fail(DISK, -EIO);
    printf("install: %s: %lu sectors from sector %u (%lu MB), type 7Fh, active\n", PART, sectors, geo->sectors,
           sectors >> 11);
    return 0;
}

/* write_loader: LOADER's boot block to block 0 of the partition, its second stage to the boot area from block 2. */
static int write_loader(const pfs_super *sb)
{
    int fd = open(LOADER, O_RDONLY, 0), got, r = 0;
    unsigned long block = 0;

    if (fd < 0)
        return fail(LOADER, fd);
    while ((got = read(fd, copy, PFS_BLOCK)) > 0) {
        if (block == 0 && (got < PFS_BLOCK || (unsigned char)copy[510] != 0x55 || (unsigned char)copy[511] != 0xAA)) {
            r = fail(LOADER, -ENOEXEC);
            break;
        }
        if (block > sb->boot_blocks + 1 || block > 30) {
            fprintf(stderr, "install: %s: the second stage does not fit the boot area\n", LOADER);
            r = 1;
            break;
        }
        memset(copy + got, 0, PFS_BLOCK - got);
        if (pfs_write(block, copy) < 0) {
            r = fail(PART, -EIO);
            break;
        }
        block = block ? block + 1 : PFS_BOOT_AREA;
    }
    close(fd);
    return r ? r : got < 0 ? fail(LOADER, got) : 0;
}

/* ready: every file install needs is there, and the disk is free; 0, or 1 (said why). */
static int ready(void)
{
    static const char *const needed[] = { MBR_CODE, LOADER, KERNEL };
    stat_t st;
    int i, r;

    for (i = 0; i < 3; i++) {
        r = stat(needed[i], &st);
        if (r < 0)
            return fail(needed[i], r);
    }
    if (pfs_mounted(DISK)) {
        fprintf(stderr, "install: a partition of %s is mounted (the system may be running from it): not installed\n",
                DISK);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    int yes = argc > 1 && strcmp(argv[1], "-y") == 0, fd, r;
    hd_geometry_t geo;
    unsigned long total;
    pfs_super sb;
    stat_t st;

    if (argc > 2 || (argc == 2 && !yes)) {
        fprintf(stderr, "install: usage: install [-y]\n");
        return 1;
    }
    if (ready())
        return 1;
    fd = open(DISK, O_RDWR, 0);
    if (fd < 0)
        return fail(DISK, fd);
    r = ioctl(fd, HDIO_GETGEO, &geo);
    total = pfs_sectors(fd);
    if (r < 0 || total == 0)
        return fail(DISK, r < 0 ? r : -EIO);
    printf("The hard disk: %s, %u cylinders x %u heads x %u sectors, %lu MB.\n", DISK, geo.cylinders, geo.heads,
           geo.sectors, total >> 11);
    if (!yes && !pfs_ask("Install perdiaOS on it? Everything on the hard disk will be erased.")) {
        printf("install: nothing was changed\n");
        return 1;
    }
    r = write_mbr(fd, total, &geo);
    close(fd);
    if (r)
        return r;
    fd = open(PART, O_RDWR, 0);
    if (fd < 0)
        return fail(PART, fd);
    printf("install: making the file system on %s\n", PART);
    r = pfs_mkfs(fd, pfs_sectors(fd), PFS_BOOT_BLOCKS, "perdiaOS", time(0), &sb);
    if (r < 0)
        return fail(PART, r);
    r = write_loader(&sb);
    close(fd);
    if (r)
        return r;
    r = mount(PART, TARGET, "pfs", 0);
    if (r < 0)
        return fail(PART, r);
    strcpy(to, TARGET);
    r = copy_dir(0, strlen(TARGET), 0);
    if (r == 0) {
        mkdir("/mnt/boot", 0755);       /* (there already: the floppy's /boot was copied) */
        r = stat(KERNEL, &st);
        if (r == 0)
            r = copy_file(KERNEL, KERNEL_TO, &st);
    }
    sync();
    umount(TARGET);
    if (r) {
        fprintf(stderr, "install: not finished: the hard disk does not start; run install again\n");
        return 1;
    }
    printf("install: %lu files, %lu directories, %lu KB copied\n", files, directories, bytes >> 10);
    printf("perdiaOS is installed. Remove the floppy from drive A: and restart (reboot):\n"
           "the machine then starts from the hard disk.\n");
    return 0;
}
