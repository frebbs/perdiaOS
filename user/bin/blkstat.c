/* user/bin/blkstat.c: /bin/blkstat, the block cache's counts: how often the disks were read, and how much it saved.
 *
 * Job: read /dev/blkstat, the one record the kernel's block cache fills (struct blkstat, user/include/sys.h;
 * docs/STORAGE.md, "The counts"), and print it in three lines:
 *   cache:   320 buffers of 1024 bytes, 41 in use, 0 dirty
 *   lookups: 230 hits, 41 misses
 *   disk:    6 reads, 82 sectors, 0 writes
 * A HIT is a block found in memory; a MISS is a block read from its drive, with the rest of its run (on a floppy,
 * the rest of the cylinder), so the reads are fewer than the misses and the sectors many more than two a read. The
 * counts run from the start; "blkstat" before and after a command shows what the command cost the disks (the tests
 * and tools/ps2_check.py read them so). Exit status 1 when /dev/blkstat cannot be read.
 */
#include <stdio.h>
#include <sys.h>

int main(void)
{
    struct blkstat s;
    int fd = open("/dev/blkstat", O_RDONLY, 0);

    if (fd < 0 || read(fd, &s, sizeof s) != (int)sizeof s) {
        dprintf(STDERR_FILENO, "blkstat: /dev/blkstat cannot be read\n");
        return 1;
    }
    close(fd);
    printf("cache:   %u buffers of %u bytes, %u in use, %u dirty\n", s.buffers, s.block_size, s.used, s.dirty);
    printf("lookups: %lu hits, %lu misses\n", s.hits, s.misses);
    printf("disk:    %lu reads, %lu sectors, %lu writes\n", s.reads, s.sectors, s.writes);
    return 0;
}
