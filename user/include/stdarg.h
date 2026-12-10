/* user/include/stdarg.h: a function's variable arguments (printf's): va_list, va_start, va_arg, va_end.
 *
 * Open Watcom passes a function with "..." every argument on the stack, the first nearest, each at least a word (a
 * char is widened to an int, a long takes two words), so the arguments after the last named one follow it in
 * memory: va_list is a pointer that walks up the stack from there.
 */
#ifndef STDARG_H
#define STDARG_H

typedef char *va_list;

#define VA_SIZE_(type) ((sizeof(type) + 1) & ~1)    /* its size on the stack: whole words */
#define va_start(ap, last) ((ap) = (char *)&(last) + VA_SIZE_(last))
#define va_arg(ap, type) (*(type *)(((ap) += VA_SIZE_(type)) - VA_SIZE_(type)))
#define va_end(ap) ((void)0)

#endif
