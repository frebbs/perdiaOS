/* user/crt/lseek.c: lseek for C programs: a 32-bit offset and position over the kernel's register pairs.
 *
 * The kernel (kernel/fs/files.inc, sys_lseek) takes the offset in DX:CX, DX the high word, and returns the position
 * in DX:AX. A "#pragma aux" can name a pair of registers for a long, but Open Watcom puts the low word in the pair's
 * first register, which here is the wrong one; so the raw call (user/include/sys.h, lseek_words) takes the words
 * apart, as two ints in DX and CX, and this routine cuts the long into them.
 */
#include <sys.h>

/* lseek: move descriptor FD's position by OFFSET from WHENCE (SEEK_SET, SEEK_CUR or SEEK_END). Gives the new
 * position, or a negative number, -errno, when the call failed. */
long lseek(int fd, long offset, int whence)
{
    return lseek_words(fd, (unsigned)(offset >> 16), (unsigned)offset, whence);
}
