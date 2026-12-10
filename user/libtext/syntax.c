/* user/libtext/syntax.c: the colours of a line of text by its file's language, for the editors (part of libtext).
 *
 * Job: give each byte of a line its CLASS (user/include/syntax.h: SYN_KEYWORD, SYN_STRING, SYN_COMMENT ...) as the
 * language of the file has it, a line at a time, as a person reads code: comments, strings, numbers, keywords. Each
 * editor turns a class into its own colours: /bin/edit into a terminal's attributes, /apps/bin/notes into the
 * window's palette (the same sixteen indices, so the two look alike). Decided 2026-12-10 (step notes): the code was
 * /bin/edit's own and moved here, to libtext, so that both editors colour text the same way; it is a static library's
 * object, linked only into the programs that call it. The language is chosen by the file's name:
 *   .asm, .inc, .s         NASM assembly: ";" comments, instructions (the first word of a line), registers, labels
 *                          ("name:"), directives (db, equ, section, %define ...), strings in ' " `
 *   .c, .h                 C: comments (block and //), #directives, strings, keywords and types
 *   .sh, rc, .profile, a file starting "#!"   shell: # comments, strings, $variables, if/then/fi and the like
 *   .conf, .cfg, .ini      configuration: # and ; comments, [sections] and "section {", "key = value"
 * Only a C block comment crosses lines: its STATE (1 inside it) goes from a line's end to the next line's start, and
 * the state at the first line drawn is found by syntax_state, which looks back from there for the nearest comment's
 * opening (slash, star) or closing (star, slash), at most SYNTAX_LOOK_BACK bytes, so drawing a screen does not read the
 * file from its start. An opening inside a string before it can mislead it; a screen that starts lower sets it right.
 */
#include <string.h>
#include <syntax.h>

#define SYNTAX_LOOK_BACK 4096

static const char *const asm_directives[] = { "db", "dw", "dd", "dq", "resb", "resw", "resd", "resq", "equ",
    "times", "section", "segment", "bits", "cpu", "org", "global", "extern", "struc", "endstruc", "istruc", "iend",
    "at", "align", "alignb", "incbin", "group", "use16", 0 };
static const char *const asm_registers[] = { "ax", "bx", "cx", "dx", "si", "di", "bp", "sp", "al", "ah", "bl", "bh",
    "cl", "ch", "dl", "dh", "cs", "ds", "es", "ss", "fs", "gs", "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp",
    "esp", "byte", "word", "dword", "far", "near", "short", 0 };
static const char *const c_keywords[] = { "if", "else", "for", "while", "do", "switch", "case", "default", "break",
    "continue", "return", "goto", "sizeof", "typedef", "struct", "union", "enum", "static", "extern", "const",
    "volatile", "register", "auto", 0 };
static const char *const c_types[] = { "int", "char", "short", "long", "unsigned", "signed", "void", "float",
    "double", "size_t", 0 };
static const char *const sh_keywords[] = { "if", "then", "else", "elif", "fi", "for", "while", "until", "do", "done",
    "case", "esac", "in", "function", "return", "exit", "break", "continue", "rc", "ifexists", 0 };

/* syntax_of: the language of the file at PATH, by its name (the file's header). */
int syntax_of(const char *path)
{
    const char *base = path, *dot = 0, *p;

    for (p = path; *p; p++)
        if (*p == '/')
            base = p + 1;
    for (p = base; *p; p++)
        if (*p == '.')
            dot = p;
    if (!strcmp(base, "rc") || !strcmp(base, ".profile"))
        return SYN_SH;
    if (!dot)
        return SYN_NONE;
    if (!strcmp(dot, ".asm") || !strcmp(dot, ".inc") || !strcmp(dot, ".s"))
        return SYN_ASM;
    if (!strcmp(dot, ".c") || !strcmp(dot, ".h"))
        return SYN_C;
    if (!strcmp(dot, ".sh"))
        return SYN_SH;
    if (!strcmp(dot, ".conf") || !strcmp(dot, ".cfg") || !strcmp(dot, ".ini"))
        return SYN_CONF;
    return SYN_NONE;
}

/* is_word: can C be part of a name? */
static int is_word(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.'
        || c == '$' || c == '?' || c == '@';
}

/* in_list: is the N bytes of S one of LIST's words (letters in either case when FOLD)? */
static int in_list(const char *const *list, const char *s, int n, int fold)
{
    int i, c;

    for (; *list; list++) {
        for (i = 0; i < n && (*list)[i]; i++) {
            c = (unsigned char)s[i];
            if (fold && c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != (*list)[i])
                break;
        }
        if (i == n && !(*list)[i])
            return 1;
    }
    return 0;
}

/* paint: CLASS for the bytes FROM to TO (not included) of the line's classes. */
static void paint(unsigned char *attr, int from, int to, unsigned char colour)
{
    for (; from < to; from++)
        attr[from] = colour;
}

/* string_end: the end of a string starting at I with its quote (a backslash keeps the next byte in it). */
static int string_end(const char *s, int n, int i)
{
    int quote = s[i];

    for (i++; i < n; i++) {
        if (s[i] == '\\' && i + 1 < n)
            i++;
        else if (s[i] == quote)
            return i + 1;
    }
    return n;
}

/* word_colour: the class of the word of N bytes at S in LANG_NOW: WORDS words came before it on its line, NEXT is the
 * byte after it (":" after a label, "{" after a section's name). */
static unsigned char word_colour(int lang_now, const char *s, int n, int words, int next)
{
    if (s[0] >= '0' && s[0] <= '9')
        return SYN_NUMBER;
    switch (lang_now) {
    case SYN_ASM:
        if (next == ':')
            return SYN_LABEL;
        if (s[0] == '%' || in_list(asm_directives, s, n, 1))
            return SYN_PREPROC;
        if (in_list(asm_registers, s, n, 1))
            return SYN_TYPE;
        return words == 0 ? SYN_KEYWORD : SYN_TEXT;
    case SYN_C:
        if (in_list(c_keywords, s, n, 0))
            return SYN_KEYWORD;
        return in_list(c_types, s, n, 0) ? SYN_TYPE : SYN_TEXT;
    case SYN_SH:
        if (s[0] == '$')
            return SYN_PREPROC;
        return in_list(sh_keywords, s, n, 0) ? SYN_KEYWORD : SYN_TEXT;
    case SYN_CONF:
        if (next == '{')
            return SYN_TYPE;
        return words == 0 ? SYN_KEYWORD : SYN_TEXT;
    }
    return SYN_TEXT;
}

/* syntax_line: the classes of the N bytes of line S into ATTR, in language LANG (SYN_ASM ...); STATE is 1 when the line
 * starts inside a C block comment, and the state at its end is given. */
int syntax_line(int lang, const char *s, int n, unsigned char *attr, int state)
{
    int i = 0, start, words = 0, c, line_start = 1;

    paint(attr, 0, n, SYN_TEXT);
    while (i < n) {
        c = (unsigned char)s[i];
        if (state) {                    /* inside a C block comment: to its end */
            for (start = i; i < n && !(s[i] == '*' && i + 1 < n && s[i + 1] == '/'); i++)
                ;
            if (i < n) {
                i += 2;
                state = 0;
            }
            paint(attr, start, i, SYN_COMMENT);
            continue;
        }
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }
        if ((lang == SYN_ASM && c == ';') || (lang == SYN_C && c == '/' && i + 1 < n && s[i + 1] == '/')
            || ((lang == SYN_SH || lang == SYN_CONF) && c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t'))
            || (lang == SYN_CONF && c == ';' && line_start)) {
            paint(attr, i, n, SYN_COMMENT);
            break;
        }
        if (lang == SYN_C && c == '/' && i + 1 < n && s[i + 1] == '*') {
            state = 1;
            paint(attr, i, i + 2, SYN_COMMENT);
            i += 2;
            continue;
        }
        if (lang == SYN_C && c == '#' && line_start) {
            for (start = i++; i < n && is_word(s[i]); i++)
                ;
            paint(attr, start, i, SYN_PREPROC);
            words++;
            line_start = 0;
            continue;
        }
        if (c == '"' || c == '\'' || (lang == SYN_ASM && c == '`')) {
            start = i;
            i = string_end(s, n, i);
            paint(attr, start, i, SYN_STRING);
            line_start = 0;
            continue;
        }
        if (lang == SYN_CONF && c == '[' && line_start) {
            paint(attr, i, n, SYN_TYPE);
            break;
        }
        if (is_word(c) || (lang == SYN_ASM && c == '%')) {
            for (start = i++; i < n && is_word(s[i]); i++)
                ;
            paint(attr, start, i, word_colour(lang, s + start, i - start, words, i < n ? s[i] : 0));
            words++;
            line_start = 0;
            continue;
        }
        i++;                            /* punctuation */
        line_start = 0;
        if (lang == SYN_CONF && c == '=')
            words++;
    }
    return state;
}

/* syntax_state: is POS (a line's start) of text T inside a C block comment? The nearest opening or closing of one before it
 * says (the file's header). */
int syntax_state(const text_t *t, unsigned pos)
{
    unsigned stop = pos > SYNTAX_LOOK_BACK ? pos - SYNTAX_LOOK_BACK : 0;
    int c, before;

    while (pos > stop + 1) {
        pos--;
        c = text_at(t, pos);
        before = text_at(t, pos - 1);
        if (c == '/' && before == '*')
            return 0;
        if (c == '*' && before == '/')
            return 1;
    }
    return 0;
}
