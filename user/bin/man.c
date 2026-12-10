/* user/bin/man.c: /bin/man, the manual: show the page of a program, a file or a subject, or search the pages' names.
 *
 * Job: the pages are plain text files under /usr/share/man (PLAN.md, "Manual pages"): man1 for programs, man5 for
 * the files a person edits (/etc), man7 for overviews; a page is "NAME.SECTION" in its section's folder. The pages of
 * the programs on the applications disk are under /apps/share/man, looked in after /usr/share/man (docs/DISK.md).
 *   man NAME          the first page called NAME, looking in man1, man5 and man7 in that order
 *   man SECTION NAME  that section's page (1, 5 or 7): "man 5 rc" is the file /etc/rc's
 *   man -k WORD       every page whose NAME line (the line after the heading NAME: "ls - list the files")
 *                     has WORD in it, upper or lower case, shown as "ls(1) - list the files"
 * On a terminal a page is shown a screen at a time: the terminal's height comes from TIOCGWINSZ (24 when it does
 * not say), Space shows the next screen, Enter the next line, q ends. The keys are read with the terminal's
 * canonical mode (and so its echo) off; it is put back before man ends (the shell sets it before each prompt too).
 * When standard output or standard input is not a terminal (a pipe, a file), the page is written straight through,
 * whole. A page that is not there: "man: no page for NAME" and status 1, unless NAME is a command of the shell (ls,
 * cd ...: the names in /usr/share/man/builtins, which have no page of their own): "ls is a command of the shell: see
 * sh(1)", status 0.
 */
#include <stdio.h>
#include <string.h>
#include <sys.h>

#define PAGE_MAX 6144                   /* a page has at most 44 lines of 78 columns: 3.5 KB; room to spare */
#define HEAD_READ 512                   /* man -k reads this much of each page: its NAME line is at the start */
#define DEFAULT_ROWS 24
#define DEFAULT_COLS 80
#define PROMPT "-- more (Space, Enter, q) --"
#define PROMPT_ERASE "\r                            \r"        /* as wide as the prompt */
#define DIRENT_NAME_OFFSET 10           /* dirent_t: ino 4, off 4, reclen 2, then the name */

static const char sections[] = "157";   /* the order a name is looked for in */
static const char *const roots[] = { "/usr/share/man", "/apps/share/man", 0 };   /* and the folders it is looked for in */
static char text[PAGE_MAX];
static char path[96];
static char entries[512];

/* put: write LEN bytes of S to standard output, all of them; 0, or -1 when a write failed. */
static int put(const char *s, int len)
{
    int n;

    while (len > 0) {
        n = write(STDOUT_FILENO, s, (unsigned)len);
        if (n <= 0)
            return -1;
        s += n;
        len -= n;
    }
    return 0;
}

/* page_path: path becomes the file of page NAME in SECTION under ROOT; 0, or -1 when NAME cannot be a page's (a "/" in
 * it, or too long for the path). */
static int page_path(const char *root, char section, const char *name)
{
    const char *p;

    if (strlen(name) > 40)
        return -1;
    for (p = name; *p; p++)
        if (*p == '/')
            return -1;
    snprintf(path, sizeof path, "%s/man%c/%s.%c", root, section, name, section);
    return 0;
}

/* load: read the file at path into text, at most LIMIT bytes; the bytes read, or -1 when it cannot be opened. */
static int load(int limit)
{
    int fd = open(path, O_RDONLY, 0);
    int got, total = 0;

    if (fd < 0)
        return -1;
    while (total < limit && (got = read(fd, text + total, (unsigned)(limit - total))) > 0)
        total += got;
    close(fd);
    return total;
}

/* ask: wait for a key of the pager's: ' ' (a screen), '\n' (a line) or 'q' (quit; also when the keys cannot be read). */
static int ask(void)
{
    char c;

    for (;;) {
        if (read(STDIN_FILENO, &c, 1) <= 0)
            return 'q';
        if (c == ' ')
            return ' ';
        if (c == '\r' || c == '\n')
            return '\n';
        if (c == 'q' || c == 'Q')
            return 'q';
    }
}

/* terminal_size: the terminal's rows and columns into *ROWS and *COLS, the defaults when it does not say. */
static void terminal_size(int *rows, int *cols)
{
    winsize_t size;

    *rows = DEFAULT_ROWS;
    *cols = DEFAULT_COLS;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) >= 0) {
        if (size.row >= 4 && size.row < 200)
            *rows = size.row;
        if (size.col >= 20 && size.col < 400)
            *cols = size.col;
    }
}

/* pager: write LEN bytes of TEXT a screen at a time: a screen is ROWS - 1 lines (a line longer than COLS takes more),
 * and then the prompt waits for a key. The terminal is already reading keys one at a time. */
static void pager(const char *page, int len, int rows, int cols)
{
    int left = rows - 1, pos = 0, start, n, used, key;

    while (pos < len) {
        start = pos;
        while (pos < len && page[pos] != '\n')
            pos++;
        n = pos - start;
        if (pos < len)
            pos++;                      /* past the newline */
        used = n > cols ? (n + cols - 1) / cols : 1;
        if (left < used) {
            put(PROMPT, sizeof PROMPT - 1);
            key = ask();
            put(PROMPT_ERASE, sizeof PROMPT_ERASE - 1);
            if (key == 'q')
                return;
            left = key == ' ' ? rows - 1 : 1;
        }
        if (put(page + start, n) < 0 || put("\n", 1) < 0)
            return;
        left -= used;
    }
}

/* show: write the page in text. Through the pager when both standard input and output are terminals; else whole. */
static void show(int len)
{
    termios_t saved, raw;
    int rows, cols;

    if (ioctl(STDOUT_FILENO, TCGETS, &raw) < 0 || ioctl(STDIN_FILENO, TCGETS, &saved) < 0) {
        put(text, len);
        return;
    }
    terminal_size(&rows, &cols);
    raw = saved;
    raw.lflag &= ~(unsigned long)(ICANON | ECHO);
    if (ioctl(STDIN_FILENO, TCSETS, &raw) < 0) {
        put(text, len);
        return;
    }
    pager(text, len, rows, cols);
    ioctl(STDIN_FILENO, TCSETS, &saved);
}

/* lower: C's tolower for the letters. */
static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

/* contains: whether S has WORD in it, letters of either case. */
static int contains(const char *s, const char *word)
{
    int i;

    for (; *s; s++) {
        for (i = 0; word[i] && lower(s[i]) == lower(word[i]); i++)
            ;
        if (!word[i])
            return 1;
    }
    return 0;
}

/* name_line: the line after the heading NAME in the first LEN bytes of text, leading blanks dropped, into LINE (SIZE
 * bytes); 0, or -1 when there is none. */
static int name_line(int len, char *line, int size)
{
    int pos = 0, n = 0;

    if (len < 6 || memcmp(text, "NAME", 4) != 0)
        return -1;
    while (pos < len && text[pos] != '\n')
        pos++;
    pos++;
    while (pos < len && text[pos] == ' ')
        pos++;
    while (pos < len && text[pos] != '\n' && text[pos] != '\r' && n < size - 1)
        line[n++] = text[pos++];
    line[n] = 0;
    return n ? 0 : -1;
}

/* list_section: print the NAME line of each page of SECTION that has WORD in it, as "name(1) - what it does"; the
 * number of lines printed. */
static int list_section(const char *root, char section, const char *word)
{
    char line[100];
    int fd, bytes, off, shown = 0, len, got;
    const char *name;
    char *rest;

    snprintf(path, sizeof path, "%s/man%c", root, section);
    fd = open(path, O_RDONLY, 0);
    if (fd < 0)
        return 0;
    while ((bytes = getdents(fd, entries, sizeof entries)) > 0) {
        for (off = 0; off < bytes; off += ((dirent_t *)(entries + off))->reclen) {
            name = entries + off + DIRENT_NAME_OFFSET;
            len = (int)strlen(name);
            if (len < 3 || name[len - 2] != '.' || name[len - 1] != section)
                continue;
            snprintf(path, sizeof path, "%s/man%c/%s", root, section, name);
            got = load(HEAD_READ);
            if (got < 0 || name_line(got, line, sizeof line) < 0 || !contains(line, word))
                continue;
            for (rest = line; *rest && *rest != ' '; rest++)
                ;
            len = *rest ? 1 : 0;
            *rest = 0;
            printf("%s(%c)%s%s\n", line, section, len ? " " : "", len ? rest + 1 : "");
            shown++;
        }
    }
    close(fd);
    return shown;
}

/* search: man -k WORD. Status 0 when some page matched, 1 when none did. */
static int search(const char *word)
{
    const char *s;
    const char *const *root;
    int shown = 0;

    for (root = roots; *root; root++)
        for (s = sections; *s; s++)
            shown += list_section(*root, *s, word);
    if (!shown) {
        dprintf(STDERR_FILENO, "man: nothing appropriate for %s\n", word);
        return 1;
    }
    return 0;
}

/* is_builtin: whether NAME is a command of the shell: a line of /usr/share/man/builtins (one small file, in place of a
 * page for each of them). */
static int is_builtin(const char *name)
{
    int got, pos, start;
    size_t len = strlen(name);

    strcpy(path, "/usr/share/man/builtins");
    got = load(PAGE_MAX);
    for (pos = start = 0; pos <= got; pos++) {
        if (pos == got || text[pos] == '\n') {
            if ((size_t)(pos - start) == len && memcmp(text + start, name, len) == 0)
                return 1;
            start = pos + 1;
        }
    }
    return 0;
}

/* find_page: the page NAME, in SECTION, or in each section in turn when SECTION is 0, under each root in turn; it is
 * loaded into text, and its length given, or -1 when there is no such page. */
static int find_page(char section, const char *name)
{
    char one[2];
    const char *s;
    const char *const *root;
    int len;

    one[0] = section;
    one[1] = 0;
    for (root = roots; *root; root++)
        for (s = section ? one : sections; *s; s++) {
            if (page_path(*root, *s, name) < 0)
                return -1;
            len = load(PAGE_MAX);
            if (len >= 0)
                return len;
        }
    return -1;
}

int main(int argc, char **argv)
{
    char section = 0;
    const char *name;
    int len;

    if (argc == 3 && strcmp(argv[1], "-k") == 0)
        return search(argv[2]);
    if (argc == 3 && argv[1][0] >= '0' && argv[1][0] <= '9' && argv[1][1] == 0) {
        section = argv[1][0];
        name = argv[2];
    } else if (argc == 2 && argv[1][0] != '-') {
        name = argv[1];
    } else {
        dprintf(STDERR_FILENO, "usage: man [SECTION] NAME  or  man -k WORD\n");
        return 1;
    }
    len = find_page(section, name);
    if (len < 0 && !section && is_builtin(name)) {
        printf("%s is a command of the shell: see sh(1)\n", name);
        return 0;
    }
    if (len < 0) {
        dprintf(STDERR_FILENO, "man: no page for %s\n", name);
        return 1;
    }
    show(len);
    return 0;
}
