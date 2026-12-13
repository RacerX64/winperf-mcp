/*
 * test_powerlog.c - the rule that turns power events into power-ons (core/powerlog.c; Phase 12 item
 * 2), with the engineering team's cases: each kind, a wake from sleep after a Fast Startup, interrupted
 * sequences, the Kernel-Power 107 trap, an empty log and a log that starts after the last full start;
 * and the owner's own sequence of 2026-11-29 to 12-03 (measurement M3, build\p12-batch3.md).
 */
#include <string.h>
#include <wchar.h>

#include "core/powerlog.h"
#include "support/check.h"

#define MIN 600000000ull                 /* one minute in FILETIME units */
#define T0 134400000000000000ull         /* a FILETIME in 2026 */

static pl_event EV[64];
static size_t N;
static pl_power_on ON[64];

static void reset(void) { N = 0; memset(EV, 0, sizeof EV); }

/* The event times are minutes after T0; record numbers follow the order they are added. */
static void start(uint64_t min) /* Kernel-General 12 with its StartTime */
{
    pl_event *e = &EV[N++];
    e->source = PL_OS_STARTED;
    e->record_id = 1000u + N;
    e->time_ft = T0 + min * MIN + 5000000u;
    e->data_time_ft = T0 + min * MIN;
    e->target = e->effective = -1;
}

static void entry(uint64_t min, int32_t target, int32_t effective) /* Kernel-Power 42 */
{
    pl_event *e = &EV[N++];
    e->source = PL_POWER_ENTRY;
    e->record_id = 1000u + N;
    e->time_ft = T0 + min * MIN;
    e->target = target;
    e->effective = effective;
}

static void wake(uint64_t min, int32_t target, int32_t effective) /* Power-Troubleshooter 1 */
{
    pl_event *e = &EV[N++];
    e->source = PL_WAKE;
    e->record_id = 1000u + N;
    e->time_ft = T0 + min * MIN + 10000000u; /* logged a second after the wake */
    e->data_time_ft = T0 + min * MIN;        /* WakeTime */
    e->target = target;
    e->effective = effective;
}

static size_t classify(void) { return pl_classify(EV, N, ON, 64); }

static void test_each_kind(void)
{
    size_t n;
    const pl_power_on *last, *off;
    reset();
    start(0);
    entry(10, 6, 5); wake(20, 6, 5);   /* Shut down with Fast Startup, then on */
    entry(30, 5, 5); wake(40, 5, 5);   /* hibernate */
    entry(50, 4, 4); wake(60, 4, 4);   /* sleep (S3) */
    entry(70, 3, 3); wake(80, 3, 3);   /* S2 */
    n = classify();
    CHECK(n == 5u);
    CHECK(ON[0].kind == PL_FULL_START && ON[0].utc_ft == T0 && ON[0].entry == -1);
    CHECK(ON[1].kind == PL_FAST_STARTUP && ON[1].utc_ft == T0 + 20u * MIN && ON[1].entry == 1);
    CHECK(ON[2].kind == PL_HIBERNATE_RESUME && ON[3].kind == PL_SLEEP_RESUME && ON[4].kind == PL_SLEEP_RESUME);
    pl_latest(ON, n, &last, &off);
    CHECK(last == &ON[4] && off == &ON[1]);     /* a wake from sleep after a Fast Startup: they differ */
    CHECK(strcmp(pl_kind_names[PL_FAST_STARTUP], "fast_startup") == 0 && strcmp(pl_kind_names[PL_UNKNOWN], "unknown") == 0);
}

/* Not exactly a documented pattern: unknown, never the nearest match. */
static void test_interrupted(void)
{
    size_t n;
    const pl_power_on *last, *off;
    reset();
    start(0);
    wake(5, 4, 4);                     /* a wake with no entry before it */
    entry(10, 4, 4); wake(20, 6, 5);   /* entered sleep, woke "from off": the states differ */
    wake(25, 6, 5);                    /* a second wake in a row */
    entry(30, 4, 5); wake(40, 4, 5);   /* matching, but no documented pattern (S3 asked, S4 done) */
    entry(50, 6, 6); wake(60, 6, 6);   /* S5 and S5: a wake cannot come from a real off */
    entry(70, 4, 4); wake(80, 4, 4);
    EV[N - 1u].data_time_ft = 0;       /* a wake without its WakeTime */
    n = classify();
    CHECK(n == 7u);
    CHECK(ON[1].kind == PL_UNKNOWN && ON[2].kind == PL_UNKNOWN && ON[3].kind == PL_UNKNOWN);
    CHECK(ON[4].kind == PL_UNKNOWN && ON[5].kind == PL_UNKNOWN && ON[6].kind == PL_UNKNOWN);
    CHECK(ON[6].utc_ft == EV[N - 1u].time_ft); /* no WakeTime: its own time, and unknown */
    pl_latest(ON, n, &last, &off);
    CHECK(last == &ON[6] && off == &ON[6]); /* an unknown one could have been from off: never skipped */

    reset();                           /* entered Fast Startup, but came back as a full start */
    start(0);
    entry(10, 6, 5);
    start(20);                         /* power lost, or the hibernation file not used */
    entry(30, 4, 4);
    start(40);                         /* lost power while asleep */
    EV[N - 1u].data_time_ft = 0;       /* ... and this start has no StartTime */
    n = classify();
    CHECK(n == 3u && ON[1].kind == PL_FULL_START && ON[1].utc_ft == T0 + 20u * MIN);
    CHECK(ON[2].kind == PL_UNKNOWN);
}

/* The trap: Kernel-Power 107's time is the time the PC went down. It is never read, and a wake's time
 * is its WakeTime, never the event's own time. */
static void test_107_trap(void)
{
    size_t n;
    reset();
    start(0);
    entry(10, 6, 5);
    wake(20, 6, 5);
    EV[N - 1u].time_ft = T0 + 10u * MIN + 20000000u; /* logged with the going-down time, as 107 is */
    n = classify();
    CHECK(n == 2u && ON[1].kind == PL_FAST_STARTUP && ON[1].utc_ft == T0 + 20u * MIN);
    CHECK(wcsstr(pl_xpath_format, L"EventID=12") != NULL && wcsstr(pl_xpath_format, L"EventID=42") != NULL &&
          wcsstr(pl_xpath_format, L"EventID=1)") != NULL);
    CHECK(wcsstr(pl_xpath_format, L"107") == NULL && wcsstr(pl_xpath_format, L"27") == NULL);
    CHECK(wcsstr(pl_xpath_format, L"%llu") != NULL && wcschr(pl_xpath_format, L'\'') == NULL);
}

static void test_check(void)
{
    size_t first = 99;
    uint64_t boot = T0 + 100u * MIN;
    reset();
    CHECK(pl_check(EV, 0, boot, 0, &first) == PL_CHECK_LOG_SHORT);                    /* empty log */
    start(50);
    start(100);
    entry(110, 4, 4); wake(120, 4, 4);
    CHECK(pl_check(EV, N, boot, boot + 5u * MIN, &first) == PL_CHECK_LOG_SHORT);     /* starts after it */
    CHECK(pl_check(EV, N, boot, T0, &first) == PL_CHECK_OK && first == 1u);           /* the newest one at boot */
    CHECK(pl_check(EV, N, boot + 2500000u, boot + 1u * MIN, &first) == PL_CHECK_OK);  /* within the slack */
    CHECK(pl_check(EV, N, boot + 10u * MIN, T0, &first) == PL_CHECK_NO_START);        /* none at boot time */
    reset();
    entry(110, 4, 4); wake(120, 4, 4);
    CHECK(pl_check(EV, N, boot, T0, &first) == PL_CHECK_NO_START);                    /* no start at all */
}

/* The owner's power events of 2026-11-29 08:35 to 12-03 14:47 (M3), minutes after 11-29 08:35:12. */
static void test_owner_sequence(void)
{
    static const pl_kind want[] = {PL_FULL_START, PL_FULL_START, PL_FAST_STARTUP, PL_SLEEP_RESUME, PL_FULL_START,
                                   PL_FULL_START, PL_SLEEP_RESUME, PL_SLEEP_RESUME, PL_FAST_STARTUP, PL_FULL_START,
                                   PL_SLEEP_RESUME, PL_SLEEP_RESUME, PL_FAST_STARTUP, PL_SLEEP_RESUME, PL_SLEEP_RESUME,
                                   PL_FAST_STARTUP};
    size_t n, i, first = 0;
    const pl_power_on *last, *off;
    reset();
    start(0);                          /* 11-29 08:35 restart */
    start(105);                        /* 10:20 restart */
    entry(111, 6, 5); wake(111, 6, 5); /* 10:26 shut down (Fast Startup), on 10:26:48 */
    entry(118, 4, 4); wake(118, 4, 4); /* 10:33 sleep */
    start(121);                        /* 10:36 restart */
    start(123);                        /* 10:38 start after the unexpected shutdown */
    entry(1228, 4, 4); wake(1230, 4, 4);   /* 11-30 07:03 sleep */
    entry(1253, 4, 4); wake(1257, 4, 4);   /* 07:28 sleep */
    entry(1261, 6, 5); wake(1264, 6, 5);   /* 07:36 shut down (Fast Startup) */
    start(1267);                           /* 07:42:52 the last full start (uptime's) */
    entry(1492, 4, 4); wake(2823, 4, 4);   /* 11:27 sleep to 12-01 10:38 */
    entry(5662, 4, 4); wake(5664, 4, 4);   /* 12-03 06:57 */
    entry(5677, 6, 5); wake(5677, 6, 5);   /* 07:12 shut down (Fast Startup) */
    entry(5797, 4, 4); wake(5800, 4, 4);   /* 09:12 */
    entry(6123, 4, 4); wake(6125, 4, 4);   /* 14:38 */
    entry(6128, 6, 5); wake(6131, 6, 5);   /* 14:43 shut down (Fast Startup), on 14:46:58 */
    n = classify();
    CHECK(n == sizeof want / sizeof want[0]);
    for (i = 0; i < n && i < sizeof want / sizeof want[0]; i++) CHECK(ON[i].kind == want[i]);
    pl_latest(ON, n, &last, &off);
    CHECK(last == &ON[n - 1u] && last->kind == PL_FAST_STARTUP && off == last);
    CHECK(pl_check(EV, N, T0 + 1267u * MIN + 25000000u, T0 - 1000u * MIN, &first) == PL_CHECK_OK);
    CHECK(EV[first].data_time_ft == T0 + 1267u * MIN);
}

int main(void)
{
    test_each_kind();
    test_interrupted();
    test_107_trap();
    test_check();
    test_owner_sequence();
    return CHECK_DONE();
}
