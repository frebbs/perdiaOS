/* user/desk/clock.c: the time on the wall for the taskbar's tray: the clock's UTC in the zone of /etc/TZ.
 *
 * Job: what lib/tz.inc and lib/time.inc do for the assembly programs (date, /bin/clock, the tiling session's bar),
 * written again in C for the desk, so that its clock shows the same time as theirs. The real-time clock keeps UTC
 * (docs/HARDWARE.md); /etc/TZ holds a zone in the form POSIX gives the TZ variable (TZ(5)):
 *       CET-1CEST,M3.5.0,M10.5.0/3
 * the standard zone's name (three letters or more, or <...>), its offset WEST of Greenwich (hours, or hh:mm), and if
 * it has daylight saving time that zone's name, its offset (one hour more than the standard's when none is
 * given), and the dates it starts and ends: "Mm.w.d" (month m, week w of 1 to 5, 5 the last, weekday d, 0 Sunday),
 * "Jn" (day n of 1 to 365, no 29th of February counted) or "n" (day n of 0 to 365, counted), each with "/time" (hours,
 * 2:00 when none) in the local time then in force. A zone with daylight saving time and no dates takes the United
 * States's (M3.2.0, M11.1.0). A zone that is wrong, an empty /etc/TZ or none is UTC, as for lib/tz.inc.
 *
 * Seconds since 1970 fit a signed long until 2038, as the kernel's clock does. The days are counted year by year from
 * 1970 (about 57 steps): a 286 does it in well under a millisecond, once a minute.
 */
#include "desk.h"
#include <stdio.h>

#define TZ_TEXT_MAX 63
#define DAY_SECONDS 86400L
#define RULE_MONTH 0
#define RULE_JULIAN 1
#define RULE_DAY 2
#define DEFAULT_TIME 120                /* a rule's time when it has none: 2:00, in minutes */

typedef struct rule_t {
    unsigned char kind, month, week, day;
    int yday;                           /* a "Jn" or "n" rule's n */
    int time;                           /* minutes after midnight, of the local time then in force */
} rule_t;

static int std_min, dst_min;            /* minutes added to UTC (CET: 60, CEST: 120) */
static int has_dst;
static rule_t start = { RULE_MONTH, 3, 2, 0, 0, DEFAULT_TIME };     /* the United States's, unless the zone says */
static rule_t end = { RULE_MONTH, 11, 1, 0, 0, DEFAULT_TIME };
static const char *p;                   /* where the TZ string is being read */

static const char month_days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
static const char *const weekdays[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov",
                                        "Dec" };

static int number(void)
{
    int n = 0;

    if (*p < '0' || *p > '9')
        return -1;
    while (*p >= '0' && *p <= '9' && n < 1000)
        n = n * 10 + *p++ - '0';
    return n;
}

/* name: a zone's name: three letters or more, or any text in <...>. */
static int name(void)
{
    int n = 0;

    if (*p == '<') {
        while (*p && *p != '>')
            p++;
        return *p ? (p++, 1) : 0;
    }
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
        p++;
        n++;
    }
    return n >= 3;
}

/* offset: [+-]hh[:mm[:ss]] in minutes into *MINUTES. */
static int offset(int *minutes)
{
    int sign = 1, h, m = 0;

    if (*p == '+' || *p == '-')
        sign = *p++ == '-' ? -1 : 1;
    h = number();
    if (h < 0 || h > 167)
        return 0;
    if (*p == ':') {
        p++;
        m = number();
        if (m < 0 || m > 59)
            return 0;
        if (*p == ':') {
            p++;
            if (number() < 0)
                return 0;
        }
    }
    *minutes = sign * (h * 60 + m);
    return 1;
}

static int rule(rule_t *r)
{
    int n;

    if (*p == 'M') {
        p++;
        r->kind = RULE_MONTH;
        n = number();
        r->month = (unsigned char)n;
        if (n < 1 || n > 12 || *p++ != '.')
            return 0;
        n = number();
        r->week = (unsigned char)n;
        if (n < 1 || n > 5 || *p++ != '.')
            return 0;
        n = number();
        r->day = (unsigned char)n;
        if (n < 0 || n > 6)
            return 0;
    } else {
        r->kind = RULE_DAY;
        if (*p == 'J') {
            p++;
            r->kind = RULE_JULIAN;
        }
        r->yday = number();
        if (r->yday < (r->kind == RULE_JULIAN) || r->yday > 365)
            return 0;
    }
    r->time = DEFAULT_TIME;
    if (*p == '/') {
        p++;
        return offset(&r->time);
    }
    return 1;
}

/* zone: read the TZ string TEXT; 0 when it is wrong. */
static int zone(const char *text)
{
    int west;

    p = text;
    if (!name() || !offset(&west))
        return 0;
    std_min = -west;
    dst_min = std_min;
    if (*p == 0)
        return 1;
    if (!name())
        return 0;
    has_dst = 1;
    dst_min = std_min + 60;
    if (*p && *p != ',') {
        if (!offset(&west))
            return 0;
        dst_min = -west;
    }
    if (*p == 0)
        return 1;
    return *p++ == ',' && rule(&start) && *p++ == ',' && rule(&end) && *p == 0;
}

void clock_load(void)
{
    char text[TZ_TEXT_MAX + 2];
    int fd, n;

    fd = open("/etc/TZ", O_RDONLY, 0);
    if (fd < 0)
        return;
    n = read(fd, text, TZ_TEXT_MAX + 1);
    close(fd);
    if (n <= 0)
        return;
    text[n] = 0;
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r' || text[n - 1] == ' '))
        text[--n] = 0;
    if (n == 0 || n > TZ_TEXT_MAX || !zone(text)) {
        std_min = dst_min = 0;          /* UTC */
        has_dst = 0;
    }
}

static int leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

/* days_before: the days from 1 January 1970 to 1 January of Y (1970 or later). */
static long days_before(int y)
{
    return 365L * (y - 1970) + (y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400;
}

/* rule_day: the day of the year (from 0) a rule names in year Y. */
static int rule_day(const rule_t *r, int y)
{
    int first = 0, m, length, wday, d;

    if (r->kind == RULE_JULIAN)
        return r->yday - 1 + (leap(y) && r->yday >= 60);
    if (r->kind == RULE_DAY)
        return r->yday;
    for (m = 0; m < r->month - 1; m++)
        first += month_days[m] + (m == 1 && leap(y));
    length = month_days[r->month - 1] + (r->month == 2 && leap(y));
    wday = (int)((days_before(y) + first + 4) % 7);     /* 1 January 1970 was a Thursday */
    d = (r->day - wday + 7) % 7 + (r->week - 1) * 7;
    while (d >= length)
        d -= 7;
    return first + d;
}

/* change: the moment (UTC) of a rule's change in year Y, its time being in the local time of MINUTES then. */
static long change(const rule_t *r, int y, int minutes)
{
    return (days_before(y) + rule_day(r, y)) * DAY_SECONDS + (long)(r->time - minutes) * 60;
}

/* year_of: the year of a moment T (seconds since 1970, not negative). */
static int year_of(long t)
{
    int y = 1970;
    long days = t / DAY_SECONDS;

    while (days >= 365 + leap(y))
        days -= 365 + leap(y++);
    return y;
}

int clock_text(char *date, char *time_text)
{
    long t = (long)time(0), local, s, e, days;
    int y, m, in_dst = 0, length;

    if (has_dst) {
        y = year_of(t + std_min * 60L);
        s = change(&start, y, std_min);
        e = change(&end, y, dst_min);
        in_dst = s < e ? t >= s && t < e : t >= s || t < e;
    }
    local = t + (in_dst ? dst_min : std_min) * 60L;
    if (local < 0)
        local = 0;
    days = local / DAY_SECONDS;
    y = 1970;
    while (days >= 365 + leap(y))
        days -= 365 + leap(y++);
    for (m = 0; days >= (length = month_days[m] + (m == 1 && leap(y))); m++)
        days -= length;
    snprintf(date, 12, "%s %d %s", weekdays[(int)((local / DAY_SECONDS + 4) % 7)], (int)days + 1, months[m]);
    snprintf(time_text, 6, "%02d:%02d", (int)(local % DAY_SECONDS / 3600), (int)(local % 3600 / 60));
    return 60 - (int)(local % 60);
}
