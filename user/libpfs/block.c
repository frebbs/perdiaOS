/* user/libpfs/block.c: libpfs's blocks, superblock and inodes: a pfs volume read and written through its device.
 *
 * Job: the part of tools/pfs.py that every program of libpfs needs (user/include/libpfs.h): block n of the volume is
 * the 1024 bytes at byte n * 1024 of the open device (/dev/hda1 starts at the partition's first sector, so the
 * partition's offset is the kernel's to add: kernel/fs/blk.inc), read and written with lseek, read and write; the
 * superblock's areas worked out from its three sizes and its checks (Superblock.problems() of tools/pfs.py, the
 * first reason only); an inode read or written in its block of the inode table. Sums are kept to shifts where the
 * host tool divides (8192 bits a bitmap block, 16 inodes a table block), so no 32-bit division is linked.
 */
#include <libpfs.h>
#include <stdio.h>
#include <string.h>

int pfs_fd = -1;

static char inode_block[PFS_BLOCK];     /* the inode table's block that pfs_read_inode and pfs_write_inode change */
static char why[72];                    /* pfs_problem's sentence */

/* seek: put the device's position at block BLOCK; 0 or -errno. */
static int seek(unsigned long block)
{
    long at = lseek(pfs_fd, (long)(block << PFS_BLOCK_SHIFT), SEEK_SET);

    return at < 0 ? (int)at : 0;
}

int pfs_read(unsigned long block, void *buf)
{
    int r = seek(block);

    if (r < 0)
        return r;
    r = read(pfs_fd, buf, PFS_BLOCK);
    return r == PFS_BLOCK ? 0 : r < 0 ? r : -EIO;
}

int pfs_write(unsigned long block, const void *buf)
{
    int r = seek(block);

    if (r < 0)
        return r;
    r = write(pfs_fd, buf, PFS_BLOCK);
    return r == PFS_BLOCK ? 0 : r < 0 ? r : -EIO;
}

unsigned long pfs_sectors(int fd)
{
    long end = lseek(fd, 0L, SEEK_END);

    return end < 0 ? 0 : (unsigned long)end >> 9;
}

void pfs_layout(pfs_super *sb)
{
    sb->block_bitmap = PFS_SUPERBLOCK + 1 + sb->boot_blocks;
    sb->block_bitmap_blocks = (unsigned short)((sb->blocks + 8191) >> 13);
    sb->inode_bitmap = sb->block_bitmap + sb->block_bitmap_blocks;
    sb->inode_bitmap_blocks = (unsigned short)((sb->inodes + 8191) >> 13);
    sb->inode_table = sb->inode_bitmap + sb->inode_bitmap_blocks;
    sb->inode_table_blocks = (sb->inodes + PFS_INODES_PER_BLOCK - 1) >> 4;
    sb->first_data_block = sb->inode_table + sb->inode_table_blocks;
}

const char *pfs_problem(const pfs_super *sb)
{
    pfs_super want;

    if (memcmp(sb->magic, "PFS\x1a", 4) != 0)
        return "bad magic number (not a pfs file system)";
    if (sb->version != PFS_VERSION) {
        snprintf(why, sizeof why, "version %u, this program reads version %u", sb->version, PFS_VERSION);
        return why;
    }
    if (sb->block_size != PFS_BLOCK || sb->inode_size != PFS_INODE_SIZE)
        return "a block or inode size that is not 1024 / 64";
    if (sb->inodes == 0 || sb->inodes > PFS_INODE_LIMIT || (sb->inodes & (PFS_INODES_PER_BLOCK - 1)))
        return "an inode count that is not a multiple of 16 up to 65520";
    memcpy(&want, sb, sizeof want);
    pfs_layout(&want);
    if (memcmp(&want, sb, sizeof want) != 0)
        return "the areas' places are not what the sizes give";
    if (sb->root_inode != PFS_ROOT_INO)
        return "a root inode that is not 1";
    if (sb->backup_block != 0 && sb->backup_block != sb->blocks - 1)
        return "the superblock's copy is not in the last block";
    if (sb->first_data_block >= sb->blocks - (sb->backup_block ? 1 : 0))
        return "no room for data";
    return 0;
}

int pfs_same_layout(const pfs_super *a, const pfs_super *b)
{
    /* the fields mkfs sets and nothing changes: all but state, the free counts, the times and the mount count */
    return memcmp(a->magic, b->magic, 4) == 0 && a->version == b->version && a->block_size == b->block_size
        && a->inode_size == b->inode_size && a->blocks == b->blocks && a->inodes == b->inodes
        && a->boot_blocks == b->boot_blocks && a->root_inode == b->root_inode
        && memcmp(&a->block_bitmap, &b->block_bitmap, 24) == 0 && a->mkfs_time == b->mkfs_time
        && a->max_mount_count == b->max_mount_count && a->features == b->features
        && memcmp(a->label, b->label, 16) == 0 && a->backup_block == b->backup_block;
}

/* inode_place: the inode table's block holding inode INO, read into inode_block; its offset there, or -errno. */
static int inode_place(const pfs_super *sb, unsigned ino, unsigned long *block)
{
    int r;

    *block = sb->inode_table + ((ino - 1) >> 4);
    r = pfs_read(*block, inode_block);
    return r < 0 ? r : ((ino - 1) & (PFS_INODES_PER_BLOCK - 1)) * PFS_INODE_SIZE;
}

int pfs_read_inode(const pfs_super *sb, unsigned ino, pfs_inode *inode)
{
    unsigned long block;
    int at = inode_place(sb, ino, &block);

    if (at < 0)
        return at;
    memcpy(inode, inode_block + at, PFS_INODE_SIZE);
    return 0;
}

int pfs_write_inode(const pfs_super *sb, unsigned ino, const pfs_inode *inode)
{
    unsigned long block;
    int at = inode_place(sb, ino, &block);

    if (at < 0)
        return at;
    memcpy(inode_block + at, inode, PFS_INODE_SIZE);
    return pfs_write(block, inode_block);
}
