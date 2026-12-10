/* user/bin/chello.c: /bin/chello, the first program written in C: it greets, shows its arguments, and does sums.
 *
 * Job: show that a C program is built, loaded and run as an assembly one is (docs/C.md): execve hands main its
 * arguments, the program makes system calls (write, through printf), calls into the shared C library written in
 * assembly (/lib/libc.so: puts and put_udec32, imported through the program's import table), and does 32-bit
 * arithmetic, whose division and multiplication are the compiler's helpers (user/crt/i4.asm). Run as
 * "chello one two" it prints
 *   Hello from /bin/chello, written in C
 *   argv[0] = chello
 *   argv[1] = one
 *   argv[2] = two
 *   libc.so: 4000000000 has 10 digits
 *   u32: 4000000003 / 1000 = 4000000 r 3; x 3 = 12000000009 mod 2^32 = 3410065417
 *   i32: -2000000003 / 7 = -285714286 r -1
 *   wide: 4000000003 / 100000 = 40000 r 3; -2000000003 / -70000 = 28571 r -30003
 * and exits with status 40 + argc (43 here), which the test reads with "echo $?". The numbers are worked out from
 * argc at run time, so the compiler cannot fold them into constants.
 */
#include <libc_so.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    unsigned long big = 3999999997UL + (unsigned)argc;      /* 4000000000 with two arguments: argc is 3 */
    long negative = -2000000006L + argc;
    long wide;
    int i;

    printf("Hello from /bin/chello, written in C\n");
    for (i = 0; i < argc; i++)
        printf("argv[%d] = %s\n", i, argv[i]);

    libc_puts("libc.so: ");
    libc_put_udec32(big, 0);
    printf(" has %u digits\n", libc_str_len("4000000000"));

    big += 3;
    printf("u32: %lu / 1000 = %lu r %lu; x 3 = 12000000009 mod 2^32 = %lu\n", big, big / 1000, big % 1000, big * 3);
    printf("i32: %ld / 7 = %ld r %ld\n", negative, negative / 7, negative % 7);
    wide = 100000L + argc - 3;          /* divisors of 17 bits: the helpers' bit-by-bit path */
    printf("wide: %lu / %ld = %lu r %lu; %ld / %ld = %ld r %ld\n", big, wide, big / wide, big % wide,
           negative, -wide + 30000, negative / (-wide + 30000), negative % (-wide + 30000));
    return 40 + argc;
}
