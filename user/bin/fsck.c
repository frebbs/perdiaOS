/* user/bin/fsck.c: /bin/fsck, check a pfs volume, and repair what can be repaired safely.
 *
 * Job: what tools/fsck_pfs.py does on the host (the reference: the same passes, problems, repairs and exit status),
 * on the machine, through the volume's block device: "fsck [-y] [-b] DEVICE" (docs/PFS.md, "Checking: fsck").
 * Nothing it reads is trusted: a block pointer is checked before it is followed. The passes:
 *   0. the superblock (magic, version, sizes, the areas' places) and its copy in the last block; a superblock that
 *      cannot be used stops the check (exit 8); -b reads the volume through the copy when block 1 is damaged;
 *   1. every inode: its type; its block pointers (in the data area; past the file's size; held twice); the count of
 *      blocks it holds; a directory's size a whole number of blocks; then each block held a second time is copied
 *      for the later holder (in inode order), a table block too (its pointers then fixed in the copy);
 *   2. the tree from the root, breadth first: each directory block's entries fit it; "." and ".." first, naming the
 *      directory and its parent; each entry names an inode in use, of its type; no directory is reached twice;
 *   3. inodes in use that no entry names: those with no links are freed, the others put in /lost+found as "#N";
 *   4. each inode's link count against the entries naming it;
 *   5. the bitmaps against what the inodes hold, and the superblock's free counts.
 * Passes 0, 1 and 5 are here; 2, 3 and 4, which read directories, are in user/fsck/tree.c (user/fsck/fsck.h: what
 * the two share).
 * Without -y nothing is written. With -y each problem that has a fix is fixed: a hole in a directory becomes a block
 * of no entries ("." and ".." in the first), a directory that does not start with "." and ".." gets them over its
 * first 16 bytes, a block held twice is copied; at the end the bitmaps, the free counts and the superblock (and its
 * copy) are written, the volume marked clean with the time of the check. Exit status, as e2fsck's: 0 clean, 1 problems
 * found and all fixed, 4 problems left, 8 the volume could not be checked.
 *
 * Memory (decided 2026-12-10, step 11e): the host tool keeps maps of every inode; here three arrays fit a 64 KB segment:
 * a nibble an inode (its type, and whether the walk has reached it: a directory once), a byte an inode (the entries
 * naming it, counted to 255: a count above 254 is not checked, TECH_DEBT.md TD-492) and the block bitmap the inodes call
 * for (which also hands out the blocks a repair needs). For the PS/2's 112 MB disk (114 741 blocks, 14 352 inodes) they
 * take 36 KB, which leaves about 3 KB of the segment: a larger volume is refused (exit 8), and a change that makes the
 * program larger is checked by install.fsck, which runs it on that disk. Directories are walked from a table of
 * DIRS_MAX; messages name inodes, not paths (TD-492).
 */
#include <errno.h>
#include <libpfs.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../fsck/fsck.h"

#define EXIT_CLEAN 0
#define EXIT_FIXED 1
#define EXIT_LEFT 4
#define EXIT_UNUSABLE 8
#define DUPS_MAX 64                     /* blocks held twice that one run repairs */
#define LISTED 10                       /* bitmap differences listed one by one */

pfs_super sb;
int repair, found, fixed;
unsigned ninodes;
unsigned char *kinds;            /* a nibble an inode: its directory-entry type (0 free), REACHED */
unsigned char *named;            /* the entries naming each inode, up to 255 */
unsigned char *claimed;          /* the block bitmap the inodes call for */
static unsigned long next_free;         /* where the search for a free block goes on */
struct fsck_dir dirs[DIRS_MAX];
unsigned ndirs, walked;
static struct { unsigned ino; unsigned long n; } dups[DUPS_MAX];
static unsigned ndups, more_dups;
unsigned lost, lost_extra;       /* /lost+found's inode; links it gets that are not written (no -y) */
pfs_inode cur;                   /* the inode a walk is in */
unsigned cur_ino;
static unsigned long held, walk_n;      /* the blocks it holds; the pointers walked */
static unsigned long in_file;           /* its blocks of data, by its size */
char table[PFS_BLOCK], level1[PFS_BLOCK], level2[PFS_BLOCK], spare[PFS_BLOCK];
unsigned offs[ENTRIES_MAX];      /* the entries of the directory block being read */
char name[256];
const char *kind_names[8] = { "", "regular file", "directory", "character device", "block device", "FIFO",
                                     "socket", "symbolic link" };

/* say: a problem's text (counted); done ends its line: fixed, not fixed (with -y), or nothing to add. */
void say(const char *format, ...)
{
    va_list args;

    found++;
    va_start(args, format);
    vdprintf(STDOUT_FILENO, format, args);
    va_end(args);
}

void done(int ok)
{
    if (repair && ok)
        fixed++;
    printf(repair ? (ok ? ": fixed\n" : ": not fixed\n") : "\n");
}

int bit(const unsigned char *map, unsigned long n)
{
    return map[(unsigned)(n >> 3)] >> (unsigned)(n & 7) & 1;
}

void set_bit(unsigned char *map, unsigned long n, int value)
{
    unsigned char mask = (unsigned char)(1 << (unsigned)(n & 7));

    if (value)
        map[(unsigned)(n >> 3)] |= mask;
    else
        map[(unsigned)(n >> 3)] &= ~mask;
}

unsigned kind(unsigned ino)
{
    return kinds[ino >> 1] >> ((ino & 1) << 2) & 7;
}

void set_kind(unsigned ino, unsigned value)
{
    unsigned shift = (ino & 1) << 2;

    kinds[ino >> 1] = (unsigned char)((kinds[ino >> 1] & ~(15 << shift)) | value << shift);
}

int reached(unsigned ino)
{
    return kinds[ino >> 1] >> ((ino & 1) << 2) & REACHED;
}

void count(unsigned ino)
{
    if (ino && named[ino] < 255)
        named[ino]++;
}

/* type_of: a mode's directory-entry type (1 file, 2 directory ... 7 symbolic link), 0 for none. */
static unsigned type_of(unsigned mode)
{
    switch (mode & S_IFMT) {
    case S_IFREG: return 1;
    case S_IFDIR: return 2;
    case S_IFCHR: return 3;
    case S_IFBLK: return 4;
    case S_IFIFO: return 5;
    case S_IFSOCK: return 6;
    case S_IFLNK: return 7;
    }
    return 0;
}

int valid(unsigned long b)
{
    return b >= sb.first_data_block && b < sb.blocks && b != sb.backup_block;
}

/* has_blocks: the pointers of INODE are blocks: a file, a directory, a long symbolic link. */
static int has_blocks(const pfs_inode *inode)
{
    unsigned type = type_of(inode->mode);

    return type == 1 || type == 2 || (type == 7 && inode->size > PFS_FAST_SYMLINK_MAX);
}

/* spare_block: a free block of the bitmap the inodes call for, taken (next-fit); 0 when there is none. */
static unsigned long spare_block(void)
{
    unsigned long n = next_free;
    int wrapped = 0;

    for (;;) {
        if (n >= sb.blocks) {
            if (wrapped++)
                return 0;
            n = sb.first_data_block;
        }
        if (!bit(claimed, n)) {
            set_bit(claimed, n, 1);
            next_free = n + 1;
            return n;
        }
        n++;
    }
}

/* walk_table: the pointers of table block B: data pointers of the file's blocks from FIRST (DEPTH 1), or the
 * indirect tables of the double indirect block (DEPTH 2). Written back when a visitor changed a pointer. */
static void walk_table(unsigned long b, int depth, unsigned long first, visitor v)
{
    unsigned long *t = (unsigned long *)(depth == 2 ? level2 : level1);
    int k, changed = 0;

    if (!valid(b) || pfs_read(b, t) < 0)
        return;
    for (k = 0; k < PFS_PTRS_PER_BLOCK; k++) {
        if (!t[k])
            continue;
        if (depth == 2) {
            changed |= v(&t[k], 1, 0);
            if (t[k])
                walk_table(t[k], 1, first + ((unsigned long)k << 8), v);
        } else
            changed |= v(&t[k], 0, first + k);
    }
    if (changed)
        pfs_write(b, t);
}

/* walk: every pointer of the inode CUR, a table's before what it points to; 1 when the inode's own changed. */
int walk(visitor v)
{
    int s, changed = 0;

    if (!has_blocks(&cur))
        return 0;
    for (s = 0; s < PFS_DIRECT; s++)
        if (cur.ptr[s])
            changed |= v(&cur.ptr[s], 0, s);
    if (cur.ptr[PFS_IND]) {
        changed |= v(&cur.ptr[PFS_IND], 1, 0);
        if (cur.ptr[PFS_IND])
            walk_table(cur.ptr[PFS_IND], 1, PFS_DIRECT, v);
    }
    if (cur.ptr[PFS_DIND]) {
        changed |= v(&cur.ptr[PFS_DIND], 1, 0);
        if (cur.ptr[PFS_DIND])
            walk_table(cur.ptr[PFS_DIND], 2, PFS_DIRECT + PFS_PTRS_PER_BLOCK, v);
    }
    return changed;
}

/* check_pointer: pass 1's visitor: a pointer in the data area, inside the file's size, held once. */
static int check_pointer(unsigned long *p, int is_table, unsigned long index)
{
    if (!valid(*p) || (!is_table && index >= in_file)) {
        if (!valid(*p))
            say("inode %u: block pointer %lu outside the data area", cur_ino, *p);
        else
            say("inode %u: block %lu at file block %lu, past its size %lu", cur_ino, *p, index, cur.size);
        done(repair);
        if (!repair)
            return 0;
        *p = 0;
        return 1;
    }
    walk_n++;
    held++;
    if (bit(claimed, *p)) {
        if (ndups < DUPS_MAX) {
            dups[ndups].ino = cur_ino;
            dups[ndups++].n = walk_n;
        } else
            more_dups++;
    }
    set_bit(claimed, *p, 1);
    return 0;
}

/* pass_inodes: pass 1, a block of the inode table at a time. */
static void pass_inodes(void)
{
    unsigned long t;
    unsigned k, type;
    int changed;
    pfs_inode *inode;

    for (t = 0; t < sb.inode_table_blocks; t++) {
        if (pfs_read(sb.inode_table + t, table) < 0)
            continue;
        for (k = 0; k < PFS_INODES_PER_BLOCK; k++) {
            inode = (pfs_inode *)(table + k * PFS_INODE_SIZE);
            cur_ino = (unsigned)(t << 4) + k + 1;
            if (inode->mode == 0)
                continue;
            type = type_of(inode->mode);
            if (!type) {
                say("inode %u: unknown type in mode %o", cur_ino, inode->mode);
                memset(&cur, 0, sizeof cur);
                done(repair && pfs_write_inode(&sb, cur_ino, &cur) == 0);
                continue;
            }
            set_kind(cur_ino, type);
            memcpy(&cur, inode, sizeof cur);
            in_file = (cur.size + PFS_BLOCK - 1) >> PFS_BLOCK_SHIFT;
            held = walk_n = 0;
            if (type == 7 && (cur.size == 0 || cur.size > PFS_SYMLINK_MAX)) {
                say("inode %u: symbolic link of %lu bytes", cur_ino, cur.size);
                done(0);
            }
            changed = walk(check_pointer);
            if (cur.blocks != held) {
                say("inode %u: holds %lu blocks, its count says %lu", cur_ino, held, cur.blocks);
                done(repair);
                cur.blocks = held;
                changed = 1;
            }
            if (type == 2 && (cur.size & (PFS_BLOCK - 1))) {
                say("inode %u: directory size %lu is not a whole number of blocks", cur_ino, cur.size);
                done(repair);
                cur.size &= ~(unsigned long)(PFS_BLOCK - 1);
                changed = 1;
            }
            if (changed && repair)
                pfs_write_inode(&sb, cur_ino, &cur);
        }
    }
}

/* copy_pointer: the visitor of the copies: the pointers held a second time (dups, in walk order) get a copy. */
static int copy_pointer(unsigned long *p, int is_table, unsigned long index)
{
    unsigned i;
    unsigned long b;

    (void)is_table;
    (void)index;
    walk_n++;
    for (i = 0; i < ndups; i++)
        if (dups[i].ino == cur_ino && dups[i].n == walk_n)
            break;
    if (i == ndups)
        return 0;
    say("block %lu of inode %u is held by an earlier inode too", *p, cur_ino);
    b = spare_block();
    if (!b) {
        printf(": no free block left");
        done(0);
        return 0;
    }
    if (pfs_read(*p, spare) < 0 || pfs_write(b, spare) < 0) {
        done(0);
        return 0;
    }
    *p = b;
    done(1);
    return 1;
}

/* pass_duplicates: each block held a second time is copied for its later holder (with -y); else listed. */
static void pass_duplicates(void)
{
    unsigned i, last = 0;

    for (i = 0; i < ndups; i++) {
        if (!repair) {
            say("a block of inode %u is held by an earlier inode too", dups[i].ino);
            done(0);
            continue;
        }
        if (dups[i].ino == last)
            continue;
        last = cur_ino = dups[i].ino;
        if (pfs_read_inode(&sb, cur_ino, &cur) < 0)
            continue;
        walk_n = 0;
        if (walk(copy_pointer))
            pfs_write_inode(&sb, cur_ino, &cur);
    }
    if (more_dups) {
        say("%u more blocks held twice", more_dups);
        done(0);
    }
}

/* new_block: a free block for INODE, zeroed on the disk and counted in its blocks; 0 when there is none. */
static unsigned long new_block(pfs_inode *inode)
{
    unsigned long b = spare_block();

    if (b) {
        memset(spare, 0, PFS_BLOCK);
        if (pfs_write(b, spare) < 0)
            return 0;
        inode->blocks++;
    }
    return b;
}

/* bmap: the block holding block INDEX of INODE's file (0: a hole, or a pointer outside the data area); with ALLOC
 * a hole is filled and the tables on the way made (the caller writes the inode). */
unsigned long bmap(pfs_inode *inode, unsigned long index, int alloc)
{
    unsigned long *p, b, *t = (unsigned long *)level1;
    unsigned chain[2], n, k;

    if (index < PFS_DIRECT) {
        p = &inode->ptr[(unsigned)index];
        if (!*p && alloc)
            *p = new_block(inode);
        return valid(*p) ? *p : 0;
    }
    index -= PFS_DIRECT;
    if (index < PFS_PTRS_PER_BLOCK) {
        p = &inode->ptr[PFS_IND];
        chain[0] = (unsigned)index;
        n = 1;
    } else {
        index -= PFS_PTRS_PER_BLOCK;
        p = &inode->ptr[PFS_DIND];
        chain[0] = (unsigned)(index >> 8);
        chain[1] = (unsigned)(index & 255);
        n = 2;
    }
    if (!*p && alloc)
        *p = new_block(inode);
    b = *p;
    for (k = 0; k < n; k++) {
        if (!valid(b) || pfs_read(b, t) < 0)
            return 0;
        if (!t[chain[k]] && alloc) {
            t[chain[k]] = new_block(inode);         /* (new_block writes from SPARE: T is still the table) */
            pfs_write(b, t);
        }
        b = t[chain[k]];
    }
    return valid(b) ? b : 0;
}

/* compare: a bitmap block on the disk (in TABLE) against the one wanted (WANT), bits FIRST on, up to LIMIT; the
 * differences listed (the first LISTED of WHAT) and counted in *WRONG. */
static void compare(const unsigned char *want, unsigned long first, unsigned long limit, const char *what,
                    unsigned long *wrong, unsigned long shown)
{
    unsigned i, j;
    unsigned long n;

    for (i = 0; i < PFS_BLOCK; i++) {
        if (((unsigned char *)table)[i] == want[i])
            continue;
        for (j = 0; j < 8; j++) {
            n = first + i * 8 + j;
            if (n >= limit || bit((unsigned char *)table, i * 8 + j) == bit(want, i * 8 + j))
                continue;
            if ((*wrong)++ < LISTED) {
                say("%s %lu: %s in the %s bitmap", what, n + shown, bit(want, i * 8 + j) ? "in use but free"
                    : "free but marked in use", what);
                done(repair);
            }
        }
    }
}

/* clear_bits: the clear bits of a bitmap block. */
static unsigned clear_bits(const unsigned char *map)
{
    unsigned i, j, n = 0;

    for (i = 0; i < PFS_BLOCK; i++)
        if (map[i] != 0xFF)
            for (j = 0; j < 8; j++)
                n += !(map[i] >> j & 1);
    return n;
}

/* pass_bitmaps: pass 5: the bitmaps on the disk against what the inodes call for (written so with -y), and the free
 * counts. */
static void pass_bitmaps(void)
{
    unsigned i, j;
    unsigned long wrong = 0, free_blocks = 0, free_inodes = 0, n;
    unsigned char *want;

    for (i = 0; i < sb.block_bitmap_blocks; i++) {
        want = claimed + i * PFS_BLOCK;
        if (pfs_read(sb.block_bitmap + i, table) == 0)
            compare(want, (unsigned long)i << 13, sb.blocks, "block", &wrong, 0);
        if (repair)
            pfs_write(sb.block_bitmap + i, want);
        free_blocks += clear_bits(want);
    }
    if (wrong > LISTED) {
        say("... and %lu more block bitmap bits wrong", wrong - LISTED);
        done(repair);
    }
    wrong = 0;
    want = (unsigned char *)spare;
    for (i = 0; i < sb.inode_bitmap_blocks; i++) {
        memset(want, 0, PFS_BLOCK);
        for (j = 0; j < PFS_BLOCK * 8; j++) {
            n = ((unsigned long)i << 13) + j;
            if (n >= sb.inodes || kind((unsigned)n + 1))
                set_bit(want, j, 1);
        }
        if (pfs_read(sb.inode_bitmap + i, table) == 0)
            compare(want, (unsigned long)i << 13, sb.inodes, "inode", &wrong, 1);
        if (repair)
            pfs_write(sb.inode_bitmap + i, want);
        free_inodes += clear_bits(want);
    }
    if (wrong > LISTED) {
        say("... and %lu more inode bitmap bits wrong", wrong - LISTED);
        done(repair);
    }
    if (sb.free_blocks != free_blocks) {
        say("superblock: %lu free blocks, counted %lu", sb.free_blocks, free_blocks);
        done(repair);
    }
    if (sb.free_inodes != free_inodes) {
        say("superblock: %lu free inodes, counted %lu", sb.free_inodes, free_inodes);
        done(repair);
    }
    sb.free_blocks = free_blocks;
    sb.free_inodes = free_inodes;
}

/* check_copy: the superblock not used to read the volume (its copy, or block 1 with -b) must agree with it. */
static void check_copy(int use_copy)
{
    const char *why;

    if (!sb.backup_block || pfs_read(use_copy ? PFS_SUPERBLOCK : sb.backup_block, spare) < 0)
        return;
    why = pfs_problem((pfs_super *)spare);
    if (!why && !pfs_same_layout((pfs_super *)spare, &sb))
        why = "it differs from the other in a field mkfs sets";
    if (why) {
        say("%s is damaged (%s)", use_copy ? "the superblock in block 1" : "the superblock's copy", why);
        done(repair);                   /* (both are written at the end of a repair) */
    }
}

/* start: the volume's superblock, and the maps; 0, or the exit status when it cannot be checked. */
static int start(const char *device, int use_copy)
{
    unsigned long sectors = pfs_sectors(pfs_fd), n;
    const char *why;

    if (use_copy && sectors < 4) {
        fprintf(stderr, "fsck: %s: its size is not known, so neither is its last block\n", device);
        return EXIT_UNUSABLE;
    }
    if (pfs_read(use_copy ? (sectors >> 1) - 1 : PFS_SUPERBLOCK, table) < 0) {
        fprintf(stderr, "fsck: %s: the superblock cannot be read\n", device);
        return EXIT_UNUSABLE;
    }
    memcpy(&sb, table, sizeof sb);
    why = pfs_problem(&sb);
    if (!why && sectors && (sb.blocks << 1) > sectors)
        why = "more blocks than the partition holds";
    if (why) {
        printf("superblock: %s\nfsck: %s: the superblock cannot be used; nothing else was checked\n", why, device);
        if (!use_copy)
            printf("fsck: the partition's last block may hold a copy of it: try fsck -b\n");
        return EXIT_UNUSABLE;
    }
    if (!(sb.state & PFS_STATE_CLEAN))
        printf("superblock: not cleanly unmounted (checking everything)\n");
    ninodes = (unsigned)sb.inodes;
    kinds = calloc(ninodes / 2 + 1, 1);
    named = calloc(ninodes + 1, 1);
    claimed = sb.block_bitmap_blocks <= 32 ? calloc(sb.block_bitmap_blocks, PFS_BLOCK) : 0;
    if (!kinds || !named || !claimed) {
        fprintf(stderr, "fsck: %s: %lu blocks and %lu inodes are more than this program can hold\n", device,
                sb.blocks, sb.inodes);
        return EXIT_UNUSABLE;
    }
    for (n = 0; n < sb.first_data_block; n++)
        set_bit(claimed, n, 1);
    for (n = sb.blocks; n < (unsigned long)sb.block_bitmap_blocks << 13; n++)
        set_bit(claimed, n, 1);
    if (sb.backup_block)
        set_bit(claimed, sb.backup_block, 1);
    next_free = sb.first_data_block;
    return 0;
}

int main(int argc, char **argv)
{
    const char *device = 0;
    int i, use_copy = 0, mounted, r, left;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-y") == 0)
            repair = 1;
        else if (strcmp(argv[i], "-b") == 0)
            use_copy = 1;
        else if (argv[i][0] != '-' && !device)
            device = argv[i];
        else
            device = 0, i = argc;
    }
    if (!device) {
        fprintf(stderr, "fsck: usage: fsck [-y] [-b] device (fsck /dev/hda1)\n");
        return EXIT_UNUSABLE;
    }
    mounted = pfs_mounted(device);
    if (repair && mounted == 2) {
        fprintf(stderr, "fsck: %s is mounted read-write: unmount it first\n", device);
        return EXIT_UNUSABLE;
    }
    pfs_fd = open(device, repair ? O_RDWR : O_RDONLY, 0);
    if (pfs_fd < 0) {
        fprintf(stderr, "fsck: %s: %s\n", device, strerror(-pfs_fd));
        return EXIT_UNUSABLE;
    }
    r = start(device, use_copy);
    if (r)
        return r;
    check_copy(use_copy);
    pass_inodes();
    pass_duplicates();
    if (pass_tree()) {
        pass_orphans();
        pass_links();
    }
    pass_bitmaps();
    left = found - fixed;
    if (repair) {
        sb.state = PFS_STATE_CLEAN | (left ? PFS_STATE_ERRORS : 0);
        sb.check_time = time(0);
        sb.mount_count = 0;
        memset(table, 0, PFS_BLOCK);
        memcpy(table, &sb, sizeof sb);
        pfs_write(PFS_SUPERBLOCK, table);
        if (sb.backup_block)
            pfs_write(sb.backup_block, table);
    }
    printf("fsck: %s: ", device);
    if (found)
        printf("%d problems, %d fixed, %d left; ", found, fixed, left);
    else
        printf("clean, ");
    printf("%lu/%lu inodes, %lu/%lu blocks\n", sb.inodes - sb.free_inodes, sb.inodes, sb.blocks - sb.free_blocks,
           sb.blocks);
    if (repair && mounted && fixed)
        printf("fsck: %s is mounted: restart the machine (reboot) to use the repaired volume\n", device);
    return !found ? EXIT_CLEAN : left ? EXIT_LEFT : EXIT_FIXED;
}
