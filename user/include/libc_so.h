/* user/include/libc_so.h: routines of the shared C library, /lib/libc.so, called from C.
 *
 * /lib/libc.so is written in assembly (user/lib/libc.asm, docs/LIBRARIES.md): its routines take their arguments in
 * registers, keep every other register, and set CF on an error. A program reaches one with a far call through a
 * far pointer in its import table, which execve fills in. In C, each routine is a "#pragma aux" whose instructions
 * are that far call, "call dword ptr import_<routine>", with the routine's registers as its "parm" and "value":
 *   - the pointer, import_<routine>, is declared here and defined by the program's first object, which
 *     tools/mkpex.py writes from the objects' wants: every import_<routine> a program's objects use becomes an
 *     entry of its import table, with the ordinal of user/libc/exports.inc. Nothing else is to be listed.
 *   - CF cannot be seen from C, so a routine whose error is in CF is followed by "sbb ax, ax" (AX = -1 when CF
 *     was set, 0 when not) and returns that.
 * A routine of another library is declared the same way, its exports.inc given to mkpex too (cmake/c.cmake).
 * The C names carry libc_ in front, to keep them apart from the C helpers (strlen, printf) of the same job.
 */
#ifndef LIBC_SO_H
#define LIBC_SO_H

typedef void (__far *libc_entry_t)(void);

/* puts: write a string to standard output (no new line). Gives 0, or -1 when the write failed. */
extern libc_entry_t import_puts;
int libc_puts(const char *s);
#pragma aux libc_puts = "call dword ptr import_puts" "sbb ax, ax" parm [si] value [ax] modify exact [ax];

/* put_newline: write a new line (CR LF) to standard output. */
extern libc_entry_t import_put_newline;
void libc_put_newline(void);
#pragma aux libc_put_newline = "call dword ptr import_put_newline" modify exact [];

/* put_udec32: write an unsigned 32-bit number in decimal, right-aligned in WIDTH characters (0: no padding). */
extern libc_entry_t import_put_udec32;
void libc_put_udec32(unsigned long n, unsigned width);
#pragma aux libc_put_udec32 = "call dword ptr import_put_udec32" parm [dx ax] [cx] modify exact [];

/* str_len: the length of a string, counted by the library (in CX). */
extern libc_entry_t import_str_len;
unsigned libc_str_len(const char *s);
#pragma aux libc_str_len = "call dword ptr import_str_len" parm [si] value [cx] modify exact [cx];

#endif
