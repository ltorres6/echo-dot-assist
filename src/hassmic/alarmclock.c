/* The alarms this Echo keeps: what they are and when each rings.
 *
 * An alarm is a time of day in the Echo's time zone, so its moments are worked out from the calendar each time they are
 * asked for and never stored: a change of the zone or to summer time moves them as it moves the clock on the wall.  A
 * time the clocks skip in spring rings where mktime puts it, an hour off; one they pass twice in autumn rings once.
 *
 * What was dealt with is kept as a moment (since), not as a flag: the same question gives the right answer whether the
 * Echo looked in time, was off for a day, or had its clock set forward. */
#define _GNU_SOURCE
#include "alarmclock.h"
#include "json.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static const char *const day_names[7] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };

/* that time of day, AHEAD days after the day DAY is in */
static long long at_time(const struct tm *day, int ahead, int hour, int minute)
{
    struct tm t = { .tm_year = day->tm_year, .tm_mon = day->tm_mon, .tm_mday = day->tm_mday + ahead,
                    .tm_hour = hour, .tm_min = minute, .tm_isdst = -1 };
    return (long long)mktime(&t);
}

static int local(long long at, struct tm *t) { time_t s = (time_t)at; return localtime_r(&s, t) != NULL; }

static int as_date(const struct tm *t) { return (t->tm_year + 1900) * 10000 + (t->tm_mon + 1) * 100 + t->tm_mday; }

static long long on_date(int date, int hour, int minute)
{
    struct tm d = { .tm_year = date / 10000 - 1900, .tm_mon = date / 100 % 100 - 1, .tm_mday = date % 100 };
    return at_time(&d, 0, hour, minute);
}

/* its own first time after AFTER, snoozes aside */
static long long planned(const struct alarm *a, long long after)
{
    struct tm t;
    if (!a->on) return ALARM_NEVER;
    if (!a->days) { long long at = on_date(a->date, a->hour, a->minute); return at > after ? at : ALARM_NEVER; }
    if (!local(after, &t)) return ALARM_NEVER;
    for (int ahead = 0; ahead <= 7; ahead++) {
        if (!(a->days & 1u << (t.tm_wday + 6 + ahead) % 7)) continue;
        long long at = at_time(&t, ahead, a->hour, a->minute);
        if (at > after) return at;
    }
    return ALARM_NEVER;
}

long long alarm_next(const struct alarm *a, long long after)
{
    long long at = planned(a, a->since > after ? a->since : after);
    return a->snooze > after && (at == ALARM_NEVER || a->snooze < at) ? a->snooze : at;
}

/* the first time not dealt with yet, past or ahead */
static long long pending(const struct alarm *a)
{
    long long at = planned(a, a->since);
    return a->snooze && (at == ALARM_NEVER || a->snooze < at) ? a->snooze : at;
}

long long alarm_wake(const struct alarmbook *b)
{
    long long first = ALARM_NEVER;
    for (int i = 0; i < b->n; i++) {
        long long at = pending(&b->a[i]);
        if (at != ALARM_NEVER && (first == ALARM_NEVER || at < first)) first = at;
    }
    return first;
}

int alarm_due(struct alarmbook *b, long long now, int *i, long long *at)
{
    for (int k = 0; k < b->n; k++) {
        struct alarm *a = &b->a[k];
        long long t = pending(a);
        if (t == ALARM_NEVER || t > now) continue;
        /* the latest one passed: a daily alarm on an Echo that was off for a week is one alarm, not seven.  From a
         * week back at most: a repeat's latest time is within it, whatever the clock said when it was set */
        long long from = a->since > now - 8 * 86400 ? a->since : now - 8 * 86400;
        for (long long p = planned(a, from); p != ALARM_NEVER && p <= now; p = planned(a, p)) if (p > t) t = p;
        if (a->snooze && a->snooze <= now && a->snooze > t) t = a->snooze;
        if (a->snooze <= now) a->snooze = 0;
        a->since = now;
        if (!a->days && planned(a, now) == ALARM_NEVER) a->on = 0;
        *i = k; *at = t;
        return now - t > ALARM_LATE_S ? 2 : 1;
    }
    return 0;
}

int alarm_find(const struct alarmbook *b, const char *id)
{
    for (int i = 0; i < b->n; i++) if (!strcmp(b->a[i].id, id)) return i;
    return -1;
}

int alarm_remove(struct alarmbook *b, const char *id)
{
    int i = alarm_find(b, id);
    if (i < 0) return 0;
    memmove(b->a + i, b->a + i + 1, sizeof b->a[0] * (size_t)(b->n - i - 1));
    b->n--;
    return 1;
}

int alarm_snooze(struct alarmbook *b, const char *id, long long until)
{
    int i = alarm_find(b, id);
    if (i < 0) return 0;
    b->a[i].snooze = until;
    /* its own times until then are put off with it.  Whoever sounds an alarm in another way (Home Assistant, music)
     * snoozes it a minute or two on, again and again: the Echo keeps silent, and rings when that stops coming */
    if (b->a[i].since < until - 1) b->a[i].since = until - 1;
    return 1;
}

static int read_days(const char *s, unsigned *days)     /* "mon tue", "mon,tue": 1, or 0 for a word that is no day */
{
    *days = 0;
    for (;;) {
        s += strspn(s, " ,");
        size_t n = strcspn(s, " ,"); int d = 0;
        if (!n) return *days != 0;
        while (d < 7 && (n != 3 || strncasecmp(s, day_names[d], 3))) d++;
        if (d == 7) return 0;
        *days |= 1u << d; s += n;
    }
}

static int read_date(const char *s, int *date)          /* "2026-12-24", a day the calendar has */
{
    int y, m, d, n = 0; struct tm t;
    if (sscanf(s, "%4d-%2d-%2d%n", &y, &m, &d, &n) != 3 || s[n] || y < 2000 || y > 2037 || m < 1 || m > 12 || d < 1) return 0;
    *date = y * 10000 + m * 100 + d;
    return local(on_date(*date, 12, 0), &t) && as_date(&t) == *date;    /* 31 February comes back as March */
}

static int fail(char *err, size_t cap, const char *why) { snprintf(err, cap, "%s", why); return -1; }

int alarm_put(struct alarmbook *b, const char *id, const char *at, const char *days, const char *label, int volume,
              int on, long long now, char *err, size_t cap)
{
    struct alarm a = { .volume = volume, .on = on != 0, .since = now };
    int n = 0, i = alarm_find(b, id);
    if (!id[0] || strlen(id) >= sizeof a.id) return fail(err, cap, "an alarm needs an id of 1 to 39 characters");
    if (sscanf(at, "%2d:%2d%n", &a.hour, &a.minute, &n) != 2 || at[n] || a.hour < 0 || a.hour > 23 || a.minute < 0 || a.minute > 59)
        return fail(err, cap, "the time is not HH:MM");
    if (volume < 0 || volume > 100) return fail(err, cap, "the volume is not 0 to 100");
    if (!days[0]) {
        struct tm t;
        if (!local(now, &t)) return fail(err, cap, "the clock is not set");
        long long when = at_time(&t, 0, a.hour, a.minute);
        if (when <= now) when = at_time(&t, 1, a.hour, a.minute);
        if (!local(when, &t)) return fail(err, cap, "the clock is not set");
        a.date = as_date(&t);
    } else if (!read_date(days, &a.date)) {
        a.date = 0;
        if (!read_days(days, &a.days)) return fail(err, cap, "the days are neither a date (2026-12-24) nor weekdays (mon tue)");
    }
    if (a.on && planned(&a, now) == ALARM_NEVER) return fail(err, cap, "that time has passed");
    if (i < 0 && b->n == ALARM_MAX) return fail(err, cap, "the Echo keeps 16 alarms at most");
    snprintf(a.id, sizeof a.id, "%s", id);
    snprintf(a.label, sizeof a.label, "%s", label);
    for (size_t k = strlen(a.label); strlen(label) > k && k && (label[k] & 0xC0) == 0x80; ) a.label[--k] = 0;  /* no half character */
    b->a[i < 0 ? b->n++ : i] = a;
    return 0;
}

int alarm_json(const struct alarmbook *b, long long now, char *out, size_t cap)
{
    size_t n = 0; int w;
#define PUT(...) do { w = snprintf(out + n, cap - n, __VA_ARGS__); if (w < 0 || (size_t)w >= cap - n) return -1; n += (size_t)w; } while (0)
    PUT("[");
    for (int i = 0; i < b->n; i++) {
        const struct alarm *a = &b->a[i];
        char id[ALARM_ID_MAX * 6 + 3], label[ALARM_LABEL_MAX * 6 + 3], days[32] = ""; size_t d = 0;
        if (json_esc(id, sizeof id, a->id) < 0 || json_esc(label, sizeof label, a->label) < 0) return -1;
        if (!a->days) snprintf(days, sizeof days, "%04d-%02d-%02d", a->date / 10000 % 10000, a->date / 100 % 100, a->date % 100);
        else for (int k = 0; k < 7; k++) if (a->days & 1u << k) d += (size_t)snprintf(days + d, sizeof days - d, "%s%s", d ? " " : "", day_names[k]);
        long long next = alarm_next(a, now);
        PUT("%s{\"id\":%s,\"time\":\"%02d:%02d\",\"days\":\"%s\",\"label\":%s,\"volume\":%d,\"on\":%s,\"snooze\":%lld,\"since\":%lld,\"next\":%lld}",
            i ? "," : "", id, a->hour, a->minute, days, label, a->volume, a->on ? "true" : "false", a->snooze, a->since,
            next == ALARM_NEVER ? 0 : next);
    }
    PUT("]");
#undef PUT
    return (int)n;
}

int alarm_parse(struct alarmbook *b, const char *json, size_t len)
{
    struct json j = { 0 };
    b->n = 0;
    if (json_parse(&j, json, len) || json_type(&j, 0) != J_ARR) { json_free(&j); return -1; }
    JSON_EACH(&j, 0, k) {
        char id[ALARM_ID_MAX], at[8], days[32], label[ALARM_LABEL_MAX], err[80];
        json_str(&j, json_get(&j, k, "id"), id, sizeof id); json_str(&j, json_get(&j, k, "time"), at, sizeof at);
        json_str(&j, json_get(&j, k, "days"), days, sizeof days); json_str(&j, json_get(&j, k, "label"), label, sizeof label);
        int on = json_bool(&j, json_get(&j, k, "on"), 0);
        /* put as switched off: a time that passed while the Echo was off is alarm_due's to judge */
        if (!days[0] || alarm_put(b, id, at, days, label, (int)json_int(&j, json_get(&j, k, "volume"), 0), 0, 0, err, sizeof err)) continue;
        struct alarm *a = &b->a[alarm_find(b, id)];
        a->on = on;
        a->snooze = json_int(&j, json_get(&j, k, "snooze"), 0); a->since = json_int(&j, json_get(&j, k, "since"), 0);
    }
    json_free(&j);
    return b->n;
}
