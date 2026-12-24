/* alarmclock.c: when the Echo's own alarms ring */
#include "alarmclock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); } else printf("ok   "); printf(__VA_ARGS__); printf("\n"); } while (0)

static long long at(int y, int mo, int d, int h, int mi)
{
    struct tm t = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi, .tm_isdst = -1 };
    return (long long)mktime(&t);
}

int main(void)
{
    static struct alarmbook b, c; static char js[20000]; char err[100]; int i = -1; long long t = 0;
    setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1); tzset();
    long long now = at(2026, 12, 22, 21, 0);                    /* a Tuesday */
#define PUT(id, time, days) alarm_put(&b, id, time, days, "", 0, 1, now, err, sizeof err)

    CHECK(!PUT("a", "07:00", "") && alarm_next(&b.a[0], now) == at(2026, 12, 23, 7, 0), "once, passed today: tomorrow");
    CHECK(!PUT("a", "22:00", "") && b.n == 1 && alarm_next(&b.a[0], now) == at(2026, 12, 22, 22, 0), "the same id replaces it: today");
    CHECK(!PUT("b", "06:30", "mon tue wed thu fri") && alarm_next(&b.a[1], now) == at(2026, 12, 23, 6, 30), "weekdays: Wednesday");
    CHECK(alarm_next(&b.a[1], at(2026, 12, 25, 6, 30)) == at(2026, 12, 28, 6, 30), "from Friday's ring: Monday");
    CHECK(!PUT("c", "20:00", "tue") && alarm_next(&b.a[2], now) == at(2026, 12, 29, 20, 0), "Tuesday, passed today: a week on");
    CHECK(!PUT("d", "07:00", "2027-03-14") && alarm_next(&b.a[3], now) == at(2027, 3, 14, 7, 0), "a date, over the change to summer time");

    static const char *const bad[][2] = { { "7", "" }, { "24:00", "" }, { "07:60", "" }, { "07:00x", "" }, { "07:00", "2026-02-31" },
                                          { "07:00", "2026-12-01" }, { "07:00", "someday" }, { "07:00", "mon funday" } };
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        err[0] = 0;
        CHECK(PUT("x", bad[k][0], bad[k][1]) && err[0] && b.n == 4, "refused: \"%s\" \"%s\" (%s)", bad[k][0], bad[k][1], err);
    }
    CHECK(PUT("", "07:00", "") && alarm_put(&b, "x", "07:00", "", "", 101, 1, now, err, sizeof err), "refused: no id, volume 101");

    CHECK(alarm_wake(&b) == at(2026, 12, 22, 22, 0) && !alarm_due(&b, now, &i, &t), "nothing due before the first");
    now = at(2026, 12, 22, 22, 0);
    CHECK(alarm_due(&b, now, &i, &t) == 1 && i == 0 && t == now && !b.a[0].on, "the one-off rings at its time and is off");
    CHECK(!alarm_due(&b, now, &i, &t), "once");
    CHECK(alarm_snooze(&b, "a", now + 540) && alarm_wake(&b) == now + 540 && !alarm_due(&b, now + 539, &i, &t)
          && alarm_due(&b, now + 540, &i, &t) == 1 && i == 0 && !b.a[0].snooze, "snoozed: again after 9 minutes, once");

    /* off over Wednesday's and Thursday's: one ring at most, judged by the latest */
    CHECK(alarm_due(&b, at(2026, 12, 24, 6, 35), &i, &t) == 1 && i == 1 && t == at(2026, 12, 24, 6, 30), "back 5 min late: it rings");
    CHECK(alarm_due(&b, at(2026, 12, 25, 9, 0), &i, &t) == 2 && t == at(2026, 12, 25, 6, 30), "back at 9: missed");
    CHECK(alarm_next(&b.a[1], at(2026, 12, 25, 9, 0)) == at(2026, 12, 28, 6, 30), "and it goes on on Monday");

    /* put off before its time, again and again (Home Assistant plays music for it): silent, then it rings */
    long long nine = at(2026, 12, 28, 6, 30);
    CHECK(alarm_snooze(&b, "b", nine + 60) && alarm_next(&b.a[1], nine - 30) == nine + 60 && !alarm_due(&b, nine, &i, &t)
          && !alarm_due(&b, nine + 59, &i, &t), "put off before its time: silent at it");
    CHECK(alarm_snooze(&b, "b", nine + 120) && !alarm_due(&b, nine + 119, &i, &t) && alarm_due(&b, nine + 120, &i, &t) == 1
          && i == 1 && t == nine + 120, "put off again, then left alone: it rings");
    CHECK(alarm_next(&b.a[1], nine + 120) == at(2026, 12, 29, 6, 30) && b.a[1].on, "and on Tuesday as ever");

    /* a clock at 1970 (a power cut): what was dealt with lies ahead, nothing is due */
    CHECK(!alarm_due(&b, 60, &i, &t), "nothing rings while the clock is at 1970");

    alarm_put(&b, "q", "05:05", "sat sun", "Say \"hi\" \xC3\xA4", 40, 1, now, err, sizeof err);
    int n = alarm_json(&b, now, js, sizeof js);
    CHECK(n > 0 && alarm_parse(&c, js, (size_t)n) == b.n && !memcmp(&b.a[4], &c.a[4], sizeof b.a[4]), "kept and read back the same: %s", js);
    CHECK(c.a[1].since == b.a[1].since && c.a[0].on == b.a[0].on, "with what was dealt with");
    CHECK(alarm_json(&b, now, js, 50) == -1 && alarm_parse(&c, "{\"a\"", 4) == -1 && c.n == 0, "too small, not JSON");

    CHECK(alarm_remove(&b, "b") && !alarm_remove(&b, "b") && alarm_find(&b, "c") == 1, "removed");
    b.n = 0;
    for (int k = 0; k < ALARM_MAX; k++) { char id[12]; snprintf(id, sizeof id, "%d", k); PUT(id, "07:00", "mon"); }
    CHECK(b.n == ALARM_MAX && PUT("more", "07:00", "mon") && !PUT("3", "08:00", "mon"), "full: a new one refused, a change taken");
    memset(js, 'x', 70); js[62] = (char)0xC3; js[63] = (char)0xA4; js[70] = 0;
    alarm_put(&b, "3", "08:00", "mon", js, 0, 1, now, err, sizeof err);
    CHECK(strlen(b.a[3].label) == 62, "a long label is cut between characters (%zu)", strlen(b.a[3].label));
    printf(fails ? "%d failed\n" : "alarmclock: ok\n", fails);
    return fails != 0;
}
