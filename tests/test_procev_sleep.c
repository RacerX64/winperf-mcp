/*
 * test_procev_sleep.c - a delay that spans a sleep or hibernate (core/procev_sleep.h; owner,
 * 2026-12-03): the Fast Startup sequence of 2026-12-03 (an event 49.98 s "late" across the
 * shutdown), a sleep while idle, clock jitter that is not a sleep, and events after the wake.
 */
#include <stdint.h>

#include "core/procev_sleep.h"
#include "support/check.h"

#define FREQ 10000000ull                         /* 10 MHz, Windows' usual QPC rate */
#define Q(s) ((uint64_t)((s) * (double)FREQ))    /* seconds since boot as QPC ticks */
#define U(s) ((uint64_t)((s) * 1e7))             /* seconds as 100 ns units */

static void test_fast_startup(void)
{
    procev_sleep_watch w = {0};
    double asleep = 1000.0; /* earlier sleeps since boot: the offset is already there */
    double t;
    /* awake, checked every second: no sleep */
    for (t = 65000.0; t <= 65010.0; t += 1.0) CHECK(!procev_sleep_check(&w, Q(t), FREQ, U(t - asleep)));
    CHECK(!w.seen);
    /* an event at 65009.3 is held in ETW's buffers; the machine hibernates at 65010.5 for 45 s
     * and wakes at 65055.5; the next check is at 65056.0 */
    CHECK(procev_sleep_check(&w, Q(65056.0), FREQ, U(65056.0 - asleep - 45.0)));
    CHECK(w.seen && w.sleeps == 1u && w.asleep_us == 45000000u);
    /* the held event, delivered at 65055.9: spans the sleep (not "late") */
    CHECK(procev_sleep_spans(&w, Q(65009.3), Q(65055.9)));
    /* its queue wait (delivered before the wake's check, drained after) spans it too */
    CHECK(procev_sleep_spans(&w, Q(65009.6), Q(65056.0)));
    /* an event from before the sleep, delivered before it: does not */
    CHECK(!procev_sleep_spans(&w, Q(65008.0), Q(65009.0)));
    /* events after the wake's check: do not, however long their delay */
    CHECK(!procev_sleep_check(&w, Q(65057.0), FREQ, U(65057.0 - asleep - 45.0)));
    CHECK(!procev_sleep_spans(&w, Q(65056.5), Q(65062.0)));
    CHECK(w.sleeps == 1u);
}

static void test_not_a_sleep(void)
{
    procev_sleep_watch w = {0};
    /* the unbiased time advances in clock ticks (15.6 ms): jitter well under 1 s is not a sleep */
    CHECK(!procev_sleep_check(&w, Q(100.0), FREQ, U(100.0)));
    CHECK(!procev_sleep_check(&w, Q(101.0), FREQ, U(100.9844)));
    CHECK(!procev_sleep_check(&w, Q(102.0), FREQ, U(102.0)));
    /* a loop stalled for 30 s while awake: both clocks advanced, no sleep */
    CHECK(!procev_sleep_check(&w, Q(132.0), FREQ, U(132.0)));
    /* exactly 1 s asleep is not counted; 1.1 s is */
    CHECK(!procev_sleep_check(&w, Q(134.0), FREQ, U(133.0)));
    CHECK(procev_sleep_check(&w, Q(136.1), FREQ, U(134.0)));
    /* the first check after the service starts sees nothing, whatever the offset */
    {
        procev_sleep_watch v = {0};
        CHECK(!procev_sleep_check(&v, Q(500000.0), FREQ, U(100.0)));
        CHECK(!v.seen && !procev_sleep_spans(&v, 0u, UINT64_MAX));
    }
}

static void test_two_sleeps(void)
{
    procev_sleep_watch w = {0};
    CHECK(!procev_sleep_check(&w, Q(10.0), FREQ, U(10.0)));
    CHECK(procev_sleep_check(&w, Q(200.0), FREQ, U(11.0)));  /* 189 s asleep */
    CHECK(!procev_sleep_check(&w, Q(201.0), FREQ, U(12.0)));
    CHECK(procev_sleep_check(&w, Q(400.0), FREQ, U(13.0)));  /* 198 s asleep */
    CHECK(w.sleeps == 2u && w.asleep_us == 198000000u);
    /* an event held through both: overlaps the latest */
    CHECK(procev_sleep_spans(&w, Q(9.5), Q(400.0)));
    /* the latest only is kept: a stretch inside the first sleep alone is not recognised (the
     * queue is drained after every check, so no event waits that way) */
    CHECK(!procev_sleep_spans(&w, Q(9.5), Q(200.0)));
}

int main(void)
{
    test_fast_startup();
    test_not_a_sleep();
    test_two_sleeps();
    return CHECK_DONE();
}
