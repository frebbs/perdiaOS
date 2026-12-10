/* user/desk/apps.c: the applications /bin/desk offers: the manifests of /usr/share/apps and /apps/share/apps.
 *
 * Job: read the manifests once and keep them (decided 2026-12-10, step/desk: the desk lives as long as the session,
 * so reading them at each opening of the menu, as /bin/launch reads them at each start, would cost a PS/2 seconds
 * every time). A manifest is NAME.app in the syntax of /etc/wm.conf (docs/APPLICATIONS.md, "Manifests"; app(5));
 * this reads it as /bin/launch's libapp does (user/libapp/apps.inc): "name = value" lines, comments, and a manifest
 * with a mistake (a setting not known, a line that is not "name = value", a value too long, a boolean that is not
 * one, a workspace not from 1 to 9, a size that is not WxH, no name or no command) is passed by. The desk keeps
 * what it uses: the name, the command, the small icon's name, and the rule of its window (workspace, float, size),
 * at most APPS_MAX applications, sorted by name with case ignored.
 *
 * Starting one is the launcher's spawn request (docs/APPLICATIONS.md, "The launcher"): the manifest's rule in
 * brackets, then its command, "[workspace 3;float;size 400 440] mines", made as /bin/launch's spawn_build makes it.
 */
#include "desk.h"
#include <stdio.h>

#define FILE_MAX 1024                   /* the largest manifest (APPS_FILE_MAX) */
#define DIRENTS_SIZE 512
#define VALUE_MAX 64
#define SPAWN_MAX 96                    /* a spawn request's text, its zero included (the kernel's FB_PATH_MAX) */

app_t apps[APPS_MAX];
int app_count;
int apps_loaded;

static char file[FILE_MAX + 1];
static app_t one;                       /* the manifest being read */

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

int text_compare(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        a++;
        b++;
    }
    return lower(*a) - lower(*b);
}

int text_has(const char *text, const char *part)
{
    const char *t, *p;

    for (; *text; text++) {
        for (t = text, p = part; *p && lower(*t) == lower(*p); t++, p++)
            ;
        if (*p == 0)
            return 1;
    }
    return *part == 0;
}

/* copy: VALUE into TO, which has SIZE bytes; 0 when it is too long. */
static int copy(char *to, const char *value, int size)
{
    if ((int)strlen(value) >= size)
        return 0;
    strcpy(to, value);
    return 1;
}

/* boolean: VALUE as true/yes/on/1 (1) or false/no/off/0 (0); -1 when it is neither. */
static int boolean(const char *value)
{
    if (!text_compare(value, "true") || !text_compare(value, "yes") || !text_compare(value, "on")
        || !strcmp(value, "1"))
        return 1;
    if (!text_compare(value, "false") || !text_compare(value, "no") || !text_compare(value, "off")
        || !strcmp(value, "0"))
        return 0;
    return -1;
}

/* number: the decimal number at *P, which is moved past it; -1 when there is none. */
static int number(const char **p)
{
    int n = 0;

    if (**p < '0' || **p > '9')
        return -1;
    while (**p >= '0' && **p <= '9' && n < 10000)
        n = n * 10 + *(*p)++ - '0';
    return n;
}

/* setting: one "key = value" of the manifest into ONE; 0 when it is a mistake. */
static int setting(const char *key, const char *value)
{
    int b;
    const char *p = value;

    if (!text_compare(key, "name"))
        return copy(one.name, value, APP_NAME_SIZE);
    if (!text_compare(key, "exec"))
        return copy(one.exec, value, APP_EXEC_SIZE);
    if (!text_compare(key, "icon"))
        return strlen(value) + 2 < ICON_NAME_SIZE && copy(one.icon, value, ICON_NAME_SIZE);  /* (and its "16") */
    if (!text_compare(key, "comment") || !text_compare(key, "category"))
        return strlen(value) < 48;     /* (not kept: the menu shows names) */
    if (!text_compare(key, "terminal") || !text_compare(key, "float")) {
        b = boolean(value);
        if (b < 0)
            return 0;
        if (!text_compare(key, "float"))
            one.floating = (unsigned char)b;
        return 1;
    }
    if (!text_compare(key, "workspace")) {
        b = number(&p);
        one.workspace = (unsigned char)b;
        return b >= 1 && b <= 9 && *p == 0;
    }
    if (!text_compare(key, "size")) {
        one.w = number(&p);
        if (*p != 'x' && *p != 'X')
            return 0;
        p++;
        one.h = number(&p);
        return (int)one.w > 0 && (int)one.h > 0 && *p == 0;
    }
    return 0;
}

/* trim: the text from S to END (excluded) without the blanks round it, ended with a zero; gives its start. */
static char *trim(char *s, char *end)
{
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    *end = 0;
    return s;
}

/* manifest: read the manifest at PATH into ONE; 0 when it has a mistake. */
static int manifest(const char *path)
{
    int fd, n;
    char *line, *next, *equals;

    fd = open(path, O_RDONLY, 0);
    if (fd < 0)
        return 0;
    n = read(fd, file, FILE_MAX + 1);
    close(fd);
    if (n <= 0 || n > FILE_MAX)
        return 0;
    file[n] = 0;
    memset(&one, 0, sizeof one);
    for (line = file; *line; line = next) {
        for (next = line; *next && *next != '\n'; next++)
            ;
        if (*next)
            *next++ = 0;
        line = trim(line, line + strlen(line));
        if (*line == 0 || *line == '#')
            continue;
        for (equals = line; *equals && *equals != '='; equals++)
            ;
        if (*equals == 0)
            return 0;                   /* not "name = value" (a section, a bind...) */
        *equals = 0;
        if (!setting(trim(line, equals), trim(equals + 1, equals + 1 + strlen(equals + 1))))
            return 0;
    }
    return one.name[0] && one.exec[0];
}

/* keep: ONE into the list, in the order of names. */
static void keep(void)
{
    int i;

    if (app_count == APPS_MAX)
        return;
    for (i = app_count; i > 0 && text_compare(apps[i - 1].name, one.name) > 0; i--)
        apps[i] = apps[i - 1];
    apps[i] = one;
    app_count++;
}

/* directory: every manifest of DIR (a file whose name ends in ".app", in any case; hidden ones passed by). */
static void directory(const char *dir)
{
    static unsigned char entries[DIRENTS_SIZE];
    char path[80];
    int fd, bytes, off, n;
    char *name;

    fd = open(dir, O_RDONLY, 0);
    if (fd < 0)
        return;
    while ((bytes = getdents(fd, entries, sizeof entries)) > 0) {
        for (off = 0; off < bytes; off += ((dirent_t *)(entries + off))->reclen) {
            name = (char *)&((dirent_t *)(entries + off))->name;
            n = strlen(name);
            if (name[0] == '.' || n < 5 || text_compare(name + n - 4, ".app") != 0
                || strlen(dir) + 1 + n >= sizeof path)
                continue;
            strcpy(path, dir);
            strcpy(path + strlen(path), "/");
            strcpy(path + strlen(path), name);
            if (manifest(path))
                keep();
        }
    }
    close(fd);
}

void apps_load(void)
{
    if (apps_loaded)
        return;
    apps_loaded = 1;
    directory("/usr/share/apps");
    directory("/apps/share/apps");
}

/* skip_rule: the command after its rule in brackets, if it has one, and the blanks. */
static const char *skip_rule(const char *command)
{
    const char *p = command;

    while (*p == ' ')
        p++;
    if (*p == '[') {
        while (*p && *p != ']')
            p++;
        if (*p)
            p++;
    }
    while (*p == ' ')
        p++;
    return p;
}

int command_program(const char *command, char *program, int size)
{
    const char *p = skip_rule(command), *start = p;
    int n;

    for (; *p && *p != ' '; p++)
        if (*p == '/')
            start = p + 1;
    n = p - start;
    if (n == 0 || n >= size)
        return 0;
    memcpy(program, start, n);
    program[n] = 0;
    return 1;
}

/* has_slash: 1 when the N characters at P have a "/" (a path, not a name to look for in /bin). */
static int has_slash(const char *p, int n)
{
    while (n--)
        if (*p++ == '/')
            return 1;
    return 0;
}

int program_found(const char *command)
{
    char path[80];
    const char *p = skip_rule(command);
    int n;
    stat_t st;

    for (n = 0; p[n] && p[n] != ' '; n++)
        ;
    if (n == 0 || n > 60)
        return 0;
    if (has_slash(p, n)) {
        memcpy(path, p, n);
        path[n] = 0;
        return stat(path, &st) == 0;
    }
    strcpy(path, "/bin/");
    memcpy(path + 5, p, n);
    path[5 + n] = 0;
    if (stat(path, &st) == 0)
        return 1;
    strcpy(path, "/apps/bin/");
    memcpy(path + 10, p, n);
    path[10 + n] = 0;
    return stat(path, &st) == 0;
}

const app_t *app_for_program(const char *program)
{
    char name[16];
    int i;

    for (i = 0; i < app_count; i++)
        if (command_program(apps[i].exec, name, sizeof name) && strcmp(name, program) == 0)
            return &apps[i];
    return 0;
}

const char *app_small_icon(const app_t *app, char *name)
{
    strcpy(name, app && app->icon[0] ? app->icon : "app");
    strcpy(name + strlen(name), "16");
    return name;
}

int app_start(const app_t *app)
{
    char line[SPAWN_MAX];
    int n = 0;

    if (app->workspace || app->floating) {
        n = snprintf(line, sizeof line, "[");
        if (app->workspace)
            n += snprintf(line + n, sizeof line - n, "workspace %u%s", app->workspace, app->floating ? ";" : "");
        if (app->floating) {
            n += snprintf(line + n, sizeof line - n, "float");
            if (app->w)
                n += snprintf(line + n, sizeof line - n, ";size %u %u", app->w, app->h);
        }
        n += snprintf(line + n, sizeof line - n, "] ");
    }
    snprintf(line + n, sizeof line - n, "%s", app->exec);
    return desk_spawn(line);
}
