#include "core/timefmt.h"

#include <stdio.h>

/*
 * Days since 1970-01-01 -> year, month, day (proleptic Gregorian calendar). This is the
 * well-known "civil from days" method: shift the year to start in March so the leap day
 * falls at the end, then work in 400-year cycles (146 097 days each).
 */
static void civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d)
{
    int64_t era, yoe, doy, mp;
    z += 719468;                                   /* days from 0000-03-01 to 1970-01-01 */
    era = (z >= 0 ? z : z - 146096) / 146097;
    {
        int64_t doe = z - era * 146097;            /* day of era, 0..146096 */
        yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    }
    mp = (5 * doy + 2) / 153;
    *d = (unsigned)(doy - (153 * mp + 2) / 5 + 1);
    *m = (unsigned)(mp < 10 ? mp + 3 : mp - 9);
    *y = yoe + era * 400 + (*m <= 2 ? 1 : 0);
}

void wp_filetime_to_iso(uint64_t filetime_100ns, char *buf, size_t cap)
{
    /* 1601-01-01 to 1970-01-01 is 11 644 473 600 seconds. */
    const uint64_t unix_epoch_100ns = 116444736000000000ull;
    uint64_t ms, secs_of_day;
    int64_t days, y;
    unsigned m, d;

    if (cap == 0) {
        return;
    }
    if (filetime_100ns < unix_epoch_100ns) {
        (void)snprintf(buf, cap, "1970-01-01T00:00:00.000Z");
        return;
    }
    ms = (filetime_100ns - unix_epoch_100ns) / 10000u;
    days = (int64_t)(ms / 86400000u);
    secs_of_day = (ms % 86400000u) / 1000u;
    civil_from_days(days, &y, &m, &d);
    (void)snprintf(buf, cap, "%04lld-%02u-%02uT%02u:%02u:%02u.%03uZ", (long long)y, m, d,
                   (unsigned)(secs_of_day / 3600u), (unsigned)(secs_of_day / 60u % 60u),
                   (unsigned)(secs_of_day % 60u), (unsigned)(ms % 1000u));
}
