/* user/bin/dd.c: /bin/dd, copy blocks between files and devices: UNIX's dd, its common operands only.
 *
 * Job: "dd [if=FILE] [of=FILE] [bs=N] [count=N] [skip=N] [seek=N]" copies blocks of BS bytes (512 when not given,
 * at most DD_BUFFER) from IF (standard input when not given), starting at its block SKIP, to OF (standard output),
 * starting at its block SEEK, COUNT blocks or to the input's end. It is how a disk's sectors are read and written
 * by hand: "dd if=/dev/hda count=1 | sum" (the MBR's checksum), "dd if=FILE of=/dev/hda2 seek=8" (step 11d writes
 * its loaders so). A read may give less than a block (a pipe, a file's end): what came is written as it is, a
 * PARTIAL record. At the end dd says on standard error what it moved, as dd does: "F+P records in", "F+P records
 * out" (F whole blocks, P partial ones). OF is opened for writing and made in /tmp if it is not there, but never
 * cut short (as GNU dd's conv=notrunc): a device keeps its other sectors. SKIP and SEEK move by lseek, so the input
 * must be a file or a device, not a pipe. Exit status 1 when an operand is wrong or a file cannot be opened, moved
 * in, read or written; the error is the kernel's, by strerror ("dd: /dev/hda2: No space left on device").
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys.h>

#define DD_BUFFER 4096                  /* the largest block size */
#define DD_DEFAULT_BS 512

static unsigned char buffer[DD_BUFFER];

/* parse_number: TEXT as a decimal number into *VALUE; 0, or -1 when it is not one. */
static int parse_number(const char *text, unsigned long *value)
{
    unsigned long n = 0;

    if (*text == '\0')
        return -1;
    for (; *text; text++) {
        if (*text < '0' || *text > '9')
            return -1;
        n = n * 10 + (unsigned)(*text - '0');
    }
    *value = n;
    return 0;
}

/* value_of: the text after the "=" of an operand ARG ("count=3": "3"). */
static const char *value_of(const char *arg)
{
    while (*arg && *arg != '=')
        arg++;
    return *arg ? arg + 1 : arg;
}

/* fail: say what went wrong with NAME (the kernel's error RESULT, negative) on standard error; gives 1. */
static int fail(const char *name, int result)
{
    dprintf(STDERR_FILENO, "dd: %s: %s\n", name, strerror(-result));
    return 1;
}

/* report: the records moved, on standard error, as dd prints them. */
static void report(unsigned long full_in, unsigned long part_in, unsigned long full_out, unsigned long part_out)
{
    dprintf(STDERR_FILENO, "%lu+%lu records in\n%lu+%lu records out\n", full_in, part_in, full_out, part_out);
}

int main(int argc, char **argv)
{
    const char *in_name = "standard input", *out_name = "standard output";
    unsigned long bs = DD_DEFAULT_BS, count = 0, skip = 0, seek = 0, done = 0;
    unsigned long full_in = 0, part_in = 0, full_out = 0, part_out = 0;
    int in = STDIN_FILENO, out = STDOUT_FILENO, has_count = 0, i, got, put, status = 0;
    long moved;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        unsigned long *number = 0;

        if (strncmp(arg, "if=", 3) == 0)
            in_name = arg + 3;
        else if (strncmp(arg, "of=", 3) == 0)
            out_name = arg + 3;
        else if (strncmp(arg, "bs=", 3) == 0)
            number = &bs;
        else if (strncmp(arg, "count=", 6) == 0) {
            number = &count;
            has_count = 1;
        } else if (strncmp(arg, "skip=", 5) == 0)
            number = &skip;
        else if (strncmp(arg, "seek=", 5) == 0)
            number = &seek;
        else {
            dprintf(STDERR_FILENO, "dd: usage: dd [if=file] [of=file] [bs=n] [count=n] [skip=n] [seek=n]\n");
            return 1;
        }
        if (number && parse_number(value_of(arg), number) < 0) {
            dprintf(STDERR_FILENO, "dd: %s: not a number\n", arg);
            return 1;
        }
    }
    if (bs == 0 || bs > DD_BUFFER) {
        dprintf(STDERR_FILENO, "dd: bs: from 1 to %u bytes\n", DD_BUFFER);
        return 1;
    }
    if (strcmp(in_name, "standard input") != 0 && (in = open(in_name, O_RDONLY, 0)) < 0)
        return fail(in_name, in);
    if (strcmp(out_name, "standard output") != 0 && (out = open(out_name, O_WRONLY | O_CREAT, 0644)) < 0)
        return fail(out_name, out);
    if (skip && (moved = lseek(in, (long)(skip * bs), SEEK_SET)) < 0)
        return fail(in_name, (int)moved);
    if (seek && (moved = lseek(out, (long)(seek * bs), SEEK_SET)) < 0)
        return fail(out_name, (int)moved);
    while (!has_count || done < count) {
        got = read(in, buffer, (unsigned)bs);
        if (got < 0) {
            status = fail(in_name, got);
            break;
        }
        if (got == 0)
            break;
        if ((unsigned)got == bs)
            full_in++;
        else
            part_in++;
        put = write(out, buffer, (unsigned)got);
        if (put < 0) {
            status = fail(out_name, put);
            break;
        }
        if ((unsigned)put == bs)
            full_out++;
        else
            part_out++;
        if (put < got) {
            dprintf(STDERR_FILENO, "dd: %s: %d of %d bytes written\n", out_name, put, got);
            status = 1;
            break;
        }
        done++;
    }
    report(full_in, part_in, full_out, part_out);
    return status;
}
