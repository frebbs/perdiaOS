/* user/bin/cp.c: /bin/cp, copy files.
 *
 * Job: "cp from to" copies the file FROM to TO, made or emptied first (open with O_CREAT and O_TRUNC); "cp from ...
 * dir" copies each into the directory DIR under its own last name. A file is read and written a block (1 KB) at a
 * time. A copy can be written on a pfs volume mounted read-write (docs/PFS.md) or in /tmp; the boot floppy is
 * read-only. Each file that cannot be copied is reported ("cp: /mnt/x: No space left on device"), and the exit status
 * is then 1. Directories are not copied (no -r).
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

#define FILE_MODE 0644
#define BUFFER_SIZE 1024
#define PATH_SIZE 256

static char buffer[BUFFER_SIZE];
static char target[PATH_SIZE];

/* complain: print "cp: PATH: the error's sentence" and give 1, the exit status. */
static int complain(const char *path, int error)
{
    dprintf(STDERR_FILENO, "cp: %s: %s\n", path, strerror(-error));
    return 1;
}

/* last_name: the part of PATH after its last "/". */
static const char *last_name(const char *path)
{
    const char *name = path;

    for (; *path; path++)
        if (*path == '/')
            name = path + 1;
    return name;
}

/* copy: copy the file FROM to TO; 0, or 1 when it failed (said so). */
static int copy(const char *from, const char *to)
{
    int in, out, got, put, r = 0;

    in = open(from, O_RDONLY, 0);
    if (in < 0)
        return complain(from, in);
    out = open(to, O_WRONLY | O_CREAT | O_TRUNC, FILE_MODE);
    if (out < 0) {
        close(in);
        return complain(to, out);
    }
    while ((got = read(in, buffer, BUFFER_SIZE)) > 0) {
        put = write(out, buffer, got);
        if (put != got) {
            r = complain(to, put < 0 ? put : -ENOSPC);
            break;
        }
    }
    if (got < 0)
        r = complain(from, got);
    close(in);
    close(out);
    return r;
}

int main(int argc, char **argv)
{
    stat_t st;
    const char *dir = argv[argc - 1];
    int i, status = 0;
    size_t length;

    if (argc < 3) {
        dprintf(STDERR_FILENO, "cp: usage: cp <file> <file>, or cp <file> ... <directory>\n");
        return 1;
    }
    if (stat(dir, &st) < 0 || !S_ISDIR(st.mode)) {
        if (argc != 3) {
            dprintf(STDERR_FILENO, "cp: %s: not a directory\n", dir);
            return 1;
        }
        return copy(argv[1], dir);
    }
    for (i = 1; i < argc - 1; i++) {
        length = strlen(dir);
        if (length + strlen(last_name(argv[i])) + 2 > PATH_SIZE) {
            status |= complain(argv[i], -ENAMETOOLONG);
            continue;
        }
        strcpy(target, dir);
        if (length == 0 || target[length - 1] != '/')
            target[length++] = '/';
        strcpy(target + length, last_name(argv[i]));
        status |= copy(argv[i], target);
    }
    return status;
}
