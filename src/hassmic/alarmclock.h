/* The alarms this Echo keeps: what they are and when each rings.  See alarmclock.c.
 *
 * The rules alone: no lock, no thread, no sound.  main.c holds the one book under core_lock, asks what is due and rings
 * it; proto_esphome.c gives Home Assistant the actions that change and read it. */
#ifndef ALARMCLOCK_H
#define ALARMCLOCK_H
#include <stddef.h>

#define ALARM_MAX      16       /* with their labels they fit one answer to Home Assistant (proto_esphome.c) */
#define ALARM_ID_MAX   40
#define ALARM_LABEL_MAX 64
#define ALARM_LATE_S   600      /* later than this it is missed, not rung: an alarm for 7 at 9 is worse than none */
#define ALARM_NEVER    (-1LL)

struct alarm {
    char id[ALARM_ID_MAX], label[ALARM_LABEL_MAX];
    int hour, minute;
    unsigned days;              /* bit 0 Monday .. bit 6 Sunday; 0: once, on date */
    int date;                   /* yyyymmdd, 0 with days */
    int volume;                 /* percent, 0: the timers' volume */
    int on;
    long long snooze;           /* Unix seconds it rings again, 0 none */
    long long since;            /* its times up to here are dealt with */
};
struct alarmbook { struct alarm a[ALARM_MAX]; int n; };

/* Adds the alarm ID or replaces it.  AT "HH:MM"; DAYS "" (the next time the clock shows AT), a date "2026-12-24", or
 * weekdays "mon tue"; VOLUME 0..100.  0, or -1 with the reason in ERR and the book as it was. */
int alarm_put(struct alarmbook *b, const char *id, const char *at, const char *days, const char *label, int volume,
              int on, long long now, char *err, size_t cap);
int alarm_find(const struct alarmbook *b, const char *id);              /* its index, -1 none */
int alarm_remove(struct alarmbook *b, const char *id);                  /* 1 if it was there */
int alarm_snooze(struct alarmbook *b, const char *id, long long until); /* not before then, and then; 1 if it is there */

long long alarm_next(const struct alarm *a, long long after);   /* its first ring after AFTER, ALARM_NEVER none */
long long alarm_wake(const struct alarmbook *b);                /* when alarm_due next has something, ALARM_NEVER */

/* The next alarm whose time has come, taken as dealt with: its index in *I and its time in *AT; a one-off is then off.
 * 1 ring it, 2 missed (over ALARM_LATE_S ago), 0 none left. */
int alarm_due(struct alarmbook *b, long long now, int *i, long long *at);

/* The book as JSON, for the flash and for Home Assistant alike: its length, -1 if it did not fit.  NOW: "next" is
 * worked out from it. */
int alarm_json(const struct alarmbook *b, long long now, char *out, size_t cap);
int alarm_parse(struct alarmbook *b, const char *json, size_t len);     /* what alarm_json wrote: how many, -1 not JSON */
#endif
