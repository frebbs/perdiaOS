/* user/bin/sum.c: /bin/sum, the BSD checksum of files: a quick way to see that two copies of bytes are the same.
 *
 * Job: print, for each file named (or standard input), the 16-bit checksum of its bytes as BSD's sum makes it and
 * its size in blocks of 1 KB, rounded up: "42135   720 /dev/fd0". The checksum, for each byte: rotate the sum right
 * by one bit, add the byte, keep 16 bits. GNU's "sum" (sum -r) gives the same numbers on the host, which is how the
 * tests compare a disk read through the kernel's block cache, a whole track at a time, with the image file
 * (tests/storage_test.py). Exit status 1 when a file cannot be read.
 */
#include <stdio.h>
#include <sys.h>

static unsigned char buffer[1024];

/* sum_fd: the checksum of everything read from FD into *SUM, its length into *SIZE; 0, or -1 on a read error. */
static int sum_fd(int fd, unsigned *sum, unsigned long *size)
{
    unsigned s = 0;
    unsigned long n = 0;
    int got, i;

    while ((got = read(fd, buffer, sizeof buffer)) > 0) {
        for (i = 0; i < got; i++) {
            s = (s >> 1) | (s << 15);
            s += buffer[i];
        }
        n += (unsigned)got;
    }
    *sum = s;
    *size = n;
    return got < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    unsigned sum;
    unsigned long size;
    int i, fd, status = 0;

    if (argc < 2) {
        if (sum_fd(STDIN_FILENO, &sum, &size) < 0)
            return 1;
        printf("%05u %5lu\n", sum, (size + 1023) / 1024);
        return 0;
    }
    for (i = 1; i < argc; i++) {
        fd = open(argv[i], O_RDONLY, 0);
        if (fd < 0 || sum_fd(fd, &sum, &size) < 0) {
            dprintf(STDERR_FILENO, "sum: %s: cannot be read\n", argv[i]);
            status = 1;
            if (fd >= 0)
                close(fd);
            continue;
        }
        close(fd);
        printf("%05u %5lu %s\n", sum, (size + 1023) / 1024, argv[i]);
    }
    return status;
}
