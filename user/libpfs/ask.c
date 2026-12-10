/* user/libpfs/ask.c: the question fdisk, mkfs and install ask before they erase a disk.
 *
 * Job: pfs_is_terminal and pfs_ask (user/include/libpfs.h). A program that erases a disk asks "... [y/N]" and goes on
 * only on an answer starting with y; when its standard input is not a terminal (a script, a pipe) it does not wait for
 * an answer that nobody will type: it says so and takes it as no, and the script must give -y. A terminal is what
 * answers TCGETS (kernel/syscall/sys_tty.inc).
 */
#include <libpfs.h>
#include <stdio.h>

int pfs_is_terminal(int fd)
{
    termios_t mode;

    return ioctl(fd, TCGETS, &mode) >= 0;
}

int pfs_ask(const char *question)
{
    char answer[16];
    int got;

    printf("%s [y/N] ", question);
    if (!pfs_is_terminal(STDIN_FILENO)) {
        printf("no: standard input is not a terminal (give -y)\n");
        return 0;
    }
    got = read(STDIN_FILENO, answer, sizeof answer);
    return got > 0 && (answer[0] == 'y' || answer[0] == 'Y');
}
