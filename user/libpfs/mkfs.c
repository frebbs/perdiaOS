/* user/libpfs/mkfs.c: pfs_mkfs, an empty pfs made on a device, byte for byte as tools/mkpfs.py makes it.
 *
 * Job: what make_fs() of tools/pfs.py does with zero set (user/include/libpfs.h): the sizes chosen as the host tool
 * chooses them (a block a 1 KB, an inode for every 8 KB rounded up to a whole block of the table, at most 65520), the
 * blocks before the data area written with zeros (the boot block, the superblock's place, the boot area, the bitmaps
 * and the inode table: a free inode must read as zeros), then the two directories, in the first two data blocks as
 * the host's next-fit hands them out: the root (inode 1: ".", "..", "lost+found") and /lost+found (inode 2, mode 700),
 * the inode table's first block, the bitmaps (the blocks before the data area, the two directories' blocks, the copy's
 * block and the bits past the last block and inode set, so that no search hands them out) and the superblock with its
 * copy in the last block. The writes go in that order, so a volume cut short is not taken for a pfs: the superblock is
 * last. The bitmaps are made a block at a time, never held whole (a 112 MB disk has 15 blocks of them).
 */
#include <libpfs.h>
#include <string.h>

static char block[PFS_BLOCK];

/* entry: write a directory entry at AT of the block: INO, a record of REC bytes, NAME (a directory's). */
static void entry(unsigned at, unsigned ino, unsigned rec, const char *name)
{
    pfs_dirent *d = (pfs_dirent *)(block + at);

    d->ino = ino;
    d->rec_len = rec;
    d->name_len = (unsigned char)strlen(name);
    d->type = PFS_DIR_TYPE;
    memcpy(block + at + PFS_DIRENT_HEADER, name, d->name_len);
}

/* directory: inode N of the table's first block (in BLOCK): a directory of one block, B, made at NOW. */
static void directory(unsigned n, unsigned mode, unsigned links, unsigned long b, unsigned long now)
{
    pfs_inode *inode = (pfs_inode *)(block + (n - 1) * PFS_INODE_SIZE);

    inode->mode = S_IFDIR | mode;
    inode->links = links;
    inode->size = PFS_BLOCK;
    inode->atime = inode->mtime = inode->ctime = now;
    inode->blocks = 1;
    inode->ptr[0] = b;
}

/* bitmap: write the bitmap of FIRST, FIRST+1 ... blocks: bit n is set when n < USED, n >= LIMIT or n == EXTRA. */
static int bitmap(unsigned long first, unsigned count, unsigned long used, unsigned long limit, unsigned long extra)
{
    unsigned i, bit;
    unsigned long n = 0;
    int r;

    for (i = 0; i < count; i++) {
        memset(block, 0, PFS_BLOCK);
        for (bit = 0; bit < PFS_BLOCK * 8; bit++, n++)
            if (n < used || n >= limit || n == extra)
                block[bit >> 3] |= (char)(1 << (bit & 7));
        r = pfs_write(first + i, block);
        if (r < 0)
            return r;
    }
    return 0;
}

int pfs_mkfs(int fd, unsigned long sectors, unsigned boot_blocks, const char *label, unsigned long now, pfs_super *sb)
{
    unsigned long n, data;
    int r;

    pfs_fd = fd;
    memset(sb, 0, sizeof *sb);
    memcpy(sb->magic, "PFS\x1a", 4);
    sb->version = PFS_VERSION;
    sb->state = PFS_STATE_CLEAN;
    sb->block_size = PFS_BLOCK;
    sb->inode_size = PFS_INODE_SIZE;
    sb->blocks = sectors >> 1;
    n = (sb->blocks >> 3) + PFS_INODES_PER_BLOCK - 1;       /* an inode for every 8 KB, up to a block of the table */
    n &= ~(unsigned long)(PFS_INODES_PER_BLOCK - 1);
    if (n < PFS_INODES_PER_BLOCK)
        n = PFS_INODES_PER_BLOCK;
    if (n > PFS_INODE_LIMIT)
        n = PFS_INODE_LIMIT;
    sb->inodes = n;
    sb->boot_blocks = boot_blocks;
    sb->root_inode = PFS_ROOT_INO;
    sb->mkfs_time = sb->write_time = sb->check_time = now;
    sb->max_mount_count = PFS_MAX_MOUNTS;
    for (n = 0; n < sizeof sb->label && label[n]; n++)
        sb->label[n] = label[n];
    sb->backup_block = sb->blocks - 1;
    pfs_layout(sb);
    if (sb->blocks < 4 || pfs_problem(sb))
        return -EINVAL;
    data = sb->first_data_block;
    memset(block, 0, PFS_BLOCK);
    for (n = 0; n < data; n++) {
        r = pfs_write(n, block);
        if (r < 0)
            return r;
    }
    entry(0, PFS_ROOT_INO, 8, ".");                         /* the root: ".", "..", "lost+found" */
    entry(8, PFS_ROOT_INO, 8, "..");
    entry(16, PFS_LOST_INO, PFS_BLOCK - 16, "lost+found");
    r = pfs_write(data, block);
    if (r < 0)
        return r;
    memset(block, 0, PFS_BLOCK);
    entry(0, PFS_LOST_INO, 8, ".");                         /* /lost+found: ".", ".." */
    entry(8, PFS_ROOT_INO, PFS_BLOCK - 8, "..");
    r = pfs_write(data + 1, block);
    if (r < 0)
        return r;
    memset(block, 0, PFS_BLOCK);
    directory(PFS_ROOT_INO, 0755, 3, data, now);
    directory(PFS_LOST_INO, 0700, 2, data + 1, now);
    r = pfs_write(sb->inode_table, block);
    if (r < 0)
        return r;
    r = bitmap(sb->block_bitmap, sb->block_bitmap_blocks, data + 2, sb->blocks, sb->backup_block);
    if (r < 0)
        return r;
    r = bitmap(sb->inode_bitmap, sb->inode_bitmap_blocks, 2, sb->inodes, 0);
    if (r < 0)
        return r;
    sb->free_blocks = sb->blocks - data - 3;                /* the two directories' blocks and the copy's */
    sb->free_inodes = sb->inodes - 2;
    memset(block, 0, PFS_BLOCK);
    memcpy(block, sb, sizeof *sb);
    r = pfs_write(PFS_SUPERBLOCK, block);
    return r < 0 ? r : pfs_write(sb->backup_block, block);
}
