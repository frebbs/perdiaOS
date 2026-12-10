/* user/fsck/fsck.h: what the two files of /bin/fsck share (user/bin/fsck.c and user/fsck/tree.c).
 *
 * Job: the state of one check (the superblock read, the maps of the inodes and the blocks, the walk's table of
 * directories, the buffers) and the routines each half calls of the other's. user/bin/fsck.c says what each is.
 */
#ifndef FSCK_H
#define FSCK_H

#include <libpfs.h>

#define DIRS_MAX 512                    /* directories the walk can hold (the system has about 40) */
#define REACHED 8                       /* a nibble's bit: the walk has reached this directory */
#define ENTRIES_MAX (PFS_BLOCK / 8)     /* entries a directory block can hold */

typedef int (*visitor)(unsigned long *p, int table, unsigned long index);

extern pfs_super sb;
extern int repair, found, fixed;
extern unsigned ninodes;
extern unsigned char *kinds, *named, *claimed;
extern struct fsck_dir { unsigned ino, parent; } dirs[DIRS_MAX];
extern unsigned ndirs, walked;
extern unsigned lost, lost_extra;
extern pfs_inode cur;
extern unsigned cur_ino;
extern char table[PFS_BLOCK], level1[PFS_BLOCK], level2[PFS_BLOCK], spare[PFS_BLOCK];
#define dir table                       /* a directory block (passes 2 and 3) and an inode table block (1, 4, 5) share it */
extern unsigned offs[ENTRIES_MAX];
extern char name[256];
extern const char *kind_names[8];

void say(const char *format, ...);
void done(int ok);
int bit(const unsigned char *map, unsigned long n);
void set_bit(unsigned char *map, unsigned long n, int value);
unsigned kind(unsigned ino);
void set_kind(unsigned ino, unsigned value);
int reached(unsigned ino);
void count(unsigned ino);
int valid(unsigned long b);
int walk(visitor v);
unsigned long bmap(pfs_inode *inode, unsigned long index, int alloc);

int pass_tree(void);
void pass_orphans(void);
void pass_links(void);

#endif
