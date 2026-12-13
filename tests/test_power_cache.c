/*
 * test_power_cache.c - system_snapshot's power-on fields kept between calls (tools/power_cache.c;
 * Phase 12 item 2, build\p12-batch4.md C1-C3 and the engineering team's cases): a first call in a new
 * process reads; the 120 s window after a change re-reads, then stops; a small movement of the clocks
 * keeps the result and one past the threshold re-reads; a failed read is not kept; and each kind, a
 * wake from sleep after a Fast Startup, an interrupted sequence, an empty log and a log that starts
 * after the last full start, through the fake collector.
 */
#include <string.h>

#include "core/arena.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/power_cache.h"

#define MS 10000ull                       /* one millisecond in 100 ns units */

static power_cache C;

static power_facts call(void)
{
    arena a;
    power_facts f;
    arena_init(&a, 8u << 20);
    memset(&f, 0, sizeof f);
    CHECK(power_cache_get(&C, &collector_ops_fake, &a, &f) == WP_OK);
    arena_free(&a);
    return f;
}

/* Time passes with the PC awake: all three clocks move together. */
static void awake(uint64_t ms)
{
    fake.power_tick_ms += ms;
    fake.power_unbiased_100ns += ms * MS;
    fake.power_now_ft += ms * MS;
}

/* The PC slept for `ms`: the tick and the wall clock move, the unbiased clock does not. */
static void asleep(uint64_t ms)
{
    fake.power_tick_ms += ms;
    fake.power_now_ft += ms * MS;
}

static uint64_t boot_ft(void) { return fake.power_now_ft - fake.power_tick_ms * MS; }

static void add_event(pl_source src, uint64_t ft, int32_t target, int32_t effective)
{
    pl_event *e = &fake.power_events[fake.power_event_count];
    memset(e, 0, sizeof *e);
    e->source = src;
    e->record_id = 200u + fake.power_event_count;
    e->time_ft = ft + 10000000u;
    e->data_time_ft = src == PL_POWER_ENTRY ? 0u : ft;
    e->target = target;
    e->effective = effective;
    fake.power_event_count++;
}

static void start(void)
{
    fake_reset();
    memset(&C, 0, sizeof C);              /* a new process: tool_ctx_init zeroes the cache */
}

static void test_first_call_and_window(void)
{
    power_facts f;
    start();
    f = call();                           /* a first call in a new process reads */
    CHECK(f.read_now && C.reads == 1u && f.known && f.has_last && f.last_kind == PL_FULL_START);
    CHECK(f.last_ft == boot_ft() && f.has_off && f.off_kind == PL_FULL_START);
    CHECK(f.running_s == 86400u);
    awake(30000);                         /* 30 s later, same key: still inside the 120 s window */
    f = call();
    CHECK(f.read_now && C.reads == 2u);
    awake(100000);                        /* 130 s after the key was first seen: one more read ... */
    f = call();
    CHECK(f.read_now && C.reads == 3u);
    awake(5000);                          /* ... and from then on the kept result */
    f = call();
    CHECK(!f.read_now && C.reads == 3u && f.known && f.last_kind == PL_FULL_START);
    awake(3600000);
    f = call();
    CHECK(!f.read_now && C.reads == 3u && f.running_s == 86400u + 3600u + 135u);
}

static void settle(void)
{
    (void)call();
    awake(121000);
    (void)call();                         /* read 121 s after the key: settled */
}

/* The two clocks have different resolutions (M5: the gap moved 16.3 ms at most while awake). */
static void test_jitter_threshold(void)
{
    power_facts f;
    uint32_t reads;
    start();
    settle();
    reads = C.reads;
    fake.power_tick_ms += 16u;            /* one tick of difference, no power change */
    f = call();
    CHECK(!f.read_now && C.reads == reads);
    fake.power_tick_ms += 900u;           /* 916 ms in all: still under the 1 000 ms threshold */
    f = call();
    CHECK(!f.read_now && C.reads == reads);
    fake.power_tick_ms += 100u;           /* 1 016 ms: past it */
    f = call();
    CHECK(f.read_now && C.reads == reads + 1u);

    start();
    settle();
    reads = C.reads;
    fake.power_now_ft += 1500u * MS;      /* a 1.5 s clock step: the boot time moves within 2 s */
    f = call();
    CHECK(!f.read_now && C.reads == reads);
    fake.power_now_ft += 1000u * MS;      /* 2.5 s in all: read again (one extra read, never wrong) */
    f = call();
    CHECK(f.read_now && C.reads == reads + 1u);
}

/* A wake: the tick grows by the sleep, so the key changes and the log is read again. */
static void test_wake_after_fast_startup(void)
{
    power_facts f;
    uint64_t t;
    start();
    settle();
    t = fake.power_now_ft;
    add_event(PL_POWER_ENTRY, t, 6, 5);   /* Shut down with Fast Startup ... */
    asleep(600000);
    add_event(PL_WAKE, fake.power_now_ft, 6, 5); /* ... on again 10 min later */
    f = call();
    CHECK(f.read_now && f.known && f.last_kind == PL_FAST_STARTUP && f.off_kind == PL_FAST_STARTUP);
    CHECK(f.last_ft == fake.power_now_ft);
    awake(121000);
    (void)call();
    t = fake.power_now_ft;
    add_event(PL_POWER_ENTRY, t, 4, 4);   /* then a sleep */
    asleep(3600000);
    add_event(PL_WAKE, fake.power_now_ft, 4, 4);
    f = call();
    CHECK(f.read_now && f.last_kind == PL_SLEEP_RESUME && f.off_kind == PL_FAST_STARTUP); /* they differ */
    CHECK(f.running_s == 86400u + 121u * 2u); /* asleep and off time are not running time */
}

/* A wake whose events do not match a documented pattern: unknown, in both fields. */
static void test_interrupted(void)
{
    power_facts f;
    start();
    add_event(PL_POWER_ENTRY, fake.power_now_ft, 4, 4); /* entered sleep ... */
    asleep(60000);
    add_event(PL_WAKE, fake.power_now_ft, 6, 5);        /* ... woke "from off" */
    f = call();
    CHECK(f.known && f.last_kind == PL_UNKNOWN && f.off_kind == PL_UNKNOWN);
}

static void test_log_cannot_say(void)
{
    power_facts f;
    start();
    fake.power_event_count = 0;
    fake.power_log_oldest_ft = 0;          /* an empty log */
    f = call();
    CHECK(!f.known && f.why_not != NULL && strstr(f.why_not, "does not reach back") != NULL && f.running_s == 86400u);
    start();
    fake.power_log_oldest_ft = boot_ft() + 600u * 1000u * MS; /* starts 10 min after the full start */
    f = call();
    CHECK(!f.known && strstr(f.why_not, "does not reach back") != NULL);
    start();
    fake.power_events[0].data_time_ft -= 3600u * 1000u * MS;  /* the only start is an hour too early */
    f = call();
    CHECK(!f.known && strstr(f.why_not, "no full start") != NULL);
}

/* A failed read is not kept: the next call tries again. */
static void test_failure_not_kept(void)
{
    power_facts f;
    start();
    fake.power_error = 5u;
    f = call();
    CHECK(!f.known && f.win_error == 5u && strstr(f.why_not, "could not be read") != NULL && C.reads == 1u);
    awake(200000);                         /* well past the window: a kept failure would not read */
    fake.power_error = 0u;
    f = call();
    CHECK(f.read_now && f.known && C.reads == 2u);
    start();
    fake.power_status = WP_ERR_IO;
    f = call();
    CHECK(!f.known && !C.valid);
}

int main(void)
{
    test_first_call_and_window();
    test_jitter_threshold();
    test_wake_after_fast_startup();
    test_interrupted();
    test_log_cannot_say();
    test_failure_not_kept();
    return CHECK_DONE();
}
