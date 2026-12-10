/* user/include/libpfs.h: libpfs, the perdia file system's format for C programs: fdisk, mkfs, fsck and install.
 *
 * libpfs (user/libpfs/, a static library: a program carries only the objects it calls) reads and writes a pfs
 * volume through its block device (/dev/hda1, /dev/fd1) with read, write and lseek, as tools/pfs.py does with an
 * image on the host: docs/PFS.md is the format, tools/pfs.py the reference (the same layout, the same defaults, the
 * superblock's copy in the partition's last block). It holds the records (the superblock, an inode, a directory
 * entry), the layout worked out from the sizes, the superblock's checks, an empty pfs made on a device (pfs_mkfs),
 * the MBR's partition entry (pfs_mbr_partition) and the y/N question the programs ask before they erase a disk.
 * Every number on the disk is little-endian, as the 286 keeps it: a structure here is the disk's bytes.
 */
#ifndef LIBPFS_H
#define LIBPFS_H

#include <sys.h>

#define PFS_SECTOR 512
#define PFS_BLOCK 1024                  /* bytes in a block: two sectors */
#define PFS_BLOCK_SHIFT 10
#define PFS_VERSION 1
#define PFS_STATE_CLEAN 0x0001          /* the superblock's state: unmounted cleanly */
#define PFS_STATE_ERRORS 0x0002         /* errors were found and not repaired */
#define PFS_SUPERBLOCK 1                /* block 0 is the partition's boot block */
#define PFS_ROOT_INO 1
#define PFS_LOST_INO 2                  /* /lost+found, as mkfs makes it */
#define PFS_INODE_SIZE 64
#define PFS_INODES_PER_BLOCK 16
#define PFS_INODE_LIMIT 0xFFF0u         /* inode numbers are 16 bits */
#define PFS_DIRECT 7                    /* an inode's pointers: 7 direct, the indirect, the double indirect */
#define PFS_IND 7
#define PFS_DIND 8
#define PFS_PTRS 9
#define PFS_PTRS_PER_BLOCK 256
#define PFS_FAST_SYMLINK_MAX 36         /* a symbolic link this short is kept in the pointers */
#define PFS_SYMLINK_MAX 1023
#define PFS_DIRENT_HEADER 6
#define PFS_BOOT_BLOCKS 30              /* the boot area's blocks on a hard disk (the loader's second stage) */
#define PFS_BOOT_AREA 2                 /* its first block */
#define PFS_BYTES_PER_INODE 8192
#define PFS_MAX_MOUNTS 20
#define PFS_DIR_TYPE 2                  /* a directory entry's type byte for a directory (ext2's numbers) */

#define PFS_MBR_CODE 446                /* the MBR: its code, four entries of 16 bytes, 55h AAh */
#define PFS_MBR_TABLE 446
#define PFS_MBR_ENTRY 16
#define PFS_MBR_SIGNATURE 510
#define PFS_PART_TYPE 0x7F              /* perdiaOS's partition type */
#define PFS_PART_ACTIVE 0x80

#pragma pack(push, 1)
/* The superblock (block 1, and its copy in the partition's last block): docs/PFS.md, "The superblock". */
typedef struct pfs_super {
    char magic[4];                      /* "PFS" 1Ah */
    unsigned short version;
    unsigned short state;
    unsigned short block_size;
    unsigned short inode_size;
    unsigned long blocks;
    unsigned long inodes;
    unsigned long free_blocks;
    unsigned long free_inodes;
    unsigned short boot_blocks;
    unsigned short root_inode;
    unsigned long block_bitmap;
    unsigned short block_bitmap_blocks;
    unsigned short inode_bitmap_blocks;
    unsigned long inode_bitmap;
    unsigned long inode_table;
    unsigned long inode_table_blocks;
    unsigned long first_data_block;
    unsigned long mkfs_time;
    unsigned long mount_time;
    unsigned long write_time;
    unsigned long check_time;
    unsigned short mount_count;
    unsigned short max_mount_count;
    unsigned long features;
    char label[16];
    unsigned long backup_block;         /* the block of the copy (the last), or 0: none */
} pfs_super;
typedef char pfs_super_is_100_bytes[sizeof(pfs_super) == 100 ? 1 : -1];

/* An inode, 64 bytes: docs/PFS.md, "Inodes". */
typedef struct pfs_inode {
    unsigned short mode;                /* stat's st_mode; 0: free */
    unsigned short links;
    unsigned short uid;
    unsigned short gid;
    unsigned long size;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
    unsigned long blocks;               /* blocks held, the indirect ones too */
    unsigned long ptr[PFS_PTRS];
} pfs_inode;
typedef char pfs_inode_is_64_bytes[sizeof(pfs_inode) == PFS_INODE_SIZE ? 1 : -1];

/* A directory entry's header; the name follows, not NUL-terminated. */
typedef struct pfs_dirent {
    unsigned short ino;                 /* 0: an empty entry */
    unsigned short rec_len;             /* bytes to the next entry */
    unsigned char name_len;
    unsigned char type;
} pfs_dirent;
#pragma pack(pop)

/* The device's blocks: PFS_FD is the open device, block n is at byte n * 1024 of it. Each gives 0 or -errno (-EIO
 * when fewer bytes came). */
extern int pfs_fd;
int pfs_read(unsigned long block, void *buf);
int pfs_write(unsigned long block, const void *buf);

/* pfs_sectors: the sectors of the open device FD (lseek's SEEK_END), or 0 when it has no size. */
unsigned long pfs_sectors(int fd);

/* pfs_layout: the superblock's areas worked out from its blocks, inodes and boot_blocks (tools/pfs.py, layout()). */
void pfs_layout(pfs_super *sb);

/* pfs_problem: why a superblock cannot be used (the first reason, a sentence), or 0 when it can. */
const char *pfs_problem(const pfs_super *sb);

/* pfs_same_layout: 1 when two superblocks agree in every field mkfs sets (the counts, times and state aside). */
int pfs_same_layout(const pfs_super *a, const pfs_super *b);

/* pfs_read_inode, pfs_write_inode: inode INO of the volume SB describes; 0 or -errno. */
int pfs_read_inode(const pfs_super *sb, unsigned ino, pfs_inode *inode);
int pfs_write_inode(const pfs_super *sb, unsigned ino, const pfs_inode *inode);

/* pfs_mkfs: make an empty pfs on the open device FD of SECTORS sectors, as tools/mkpfs.py does (make_fs with zero):
 * the boot block, the boot area, the bitmaps and the inode table zeroed, the root directory and /lost+found, the
 * superblock and its copy in the last block. BOOT_BLOCKS: the boot area (30 on a hard disk, 0 on a floppy); LABEL at
 * most 16 bytes; NOW the time of the superblock and the two directories. Gives 0 and the superblock in SB, or -errno
 * (-EINVAL: too small a device). */
int pfs_mkfs(int fd, unsigned long sectors, unsigned boot_blocks, const char *label, unsigned long now, pfs_super *sb);

/* pfs_mbr_partition: make MBR (512 bytes, read from the disk) hold one partition over the whole disk of TOTAL
 * sectors with geometry GEO, as tools/pfs.py's make_mbr does: active, type 7Fh, from the second track (LBA = the
 * sectors per track) to the disk's end; the other three entries cleared, 55h AAh written. The code bytes are kept
 * when the sector had a signature, else made the 6-byte stub (int 18h: "no bootable disk"). Gives the partition's
 * sectors, or 0 when the disk is too small. */
unsigned long pfs_mbr_partition(unsigned char *mbr, unsigned long total, const hd_geometry_t *geo);

/* pfs_mounted: how the device DEVICE, or a partition of it ("/dev/hda" covers /dev/hda1), is mounted, as /dev/mounts
 * says: 0 not mounted, 1 read-only, 2 read-write. */
int pfs_mounted(const char *device);

/* pfs_is_terminal: 1 when FD is a terminal. pfs_ask: print QUESTION and " [y/N] " and read a line from standard input:
 * 1 for an answer starting with y or Y, else 0 (and 0 at once when standard input is not a terminal: a script must
 * give -y). */
int pfs_is_terminal(int fd);
int pfs_ask(const char *question);

#endif
