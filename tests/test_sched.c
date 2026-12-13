/*
 * test_sched.c - periodic due times (core/sched.h): no tick skipped when wakes land a little
 * early or late, no drift over a long run (600 runs in 600 s), one run and no burst after a
 * stall, and the same across a sleep gap of hours. The old rule (next = now + period) is
 * simulated beside it as a negative control: it skips ticks under the same wakes.
 */
#include <stdbool.h>
#include <stdint.h>

#include "core/sched.h"
#include "support/check.h"

#define P 1000000ull /* 1 s in microseconds */

/* A small deterministic random number generator (a "linear congruential generator"), so the
 * test is the same on every run: jitter in [-range, +range] microseconds. */
static uint64_t rng = 12345u;
static int64_t jitter(int64_t range)
{
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return (int64_t)((rng >> 33) % (uint64_t)(2 * range + 1)) - range;
}

static void test_basics(void)
{
    uint64_t d = 10u * P;
    CHECK(sched_after(d, P, d - 1u) == d);            /* not due yet: unchanged */
    CHECK(sched_after(d, P, d) == d + P);             /* on time */
    CHECK(sched_after(d, P, d + P - 1u) == d + P);    /* almost a period late: still the next point */
    CHECK(sched_after(d, P, d + P) == d + 2u * P);    /* exactly a period late: skip to the future */
    CHECK(sched_after(d, P, d + 3u * P + P / 2u) == d + 4u * P);
    CHECK(sched_after(d, 20u * P, d + 3u) == d + 20u * P); /* the process interval changed to 20 s */
    CHECK(sched_after(d, 0u, d) == d + 1u);           /* period 0: no division by zero */

    CHECK(!sched_take(&d, P, d - 1u) && d == 10u * P);
    CHECK(sched_take(&d, P, d + 7u) && d == 11u * P);
    CHECK(!sched_take(&d, P, 10u * P + 8u)); /* a second wake in the same period: nothing */
}

/* The service loop, simulated: the 1 s system sample (due on whole seconds) and the 1 s drain
 * (due 0.6 s later) share one loop. Each wake lands up to 2 ms early or 16 ms late (Windows'
 * timer tick is 15.6 ms; an early wake just waits again). With `honour_drain`, the loop's wait
 * also stops at the drain's due time; with `old_rule`, the drain counts from when it ran.
 * Gives the drain's runs over 600 s, the longest gap between two of them, and the most a run
 * came after its due time. */
static void loop_sim(bool old_rule, bool honour_drain, unsigned *runs, uint64_t *gap, uint64_t *late)
{
    uint64_t now = 0u, sys_due = P, drain_due = P + 600000u, last = 0u, end = 600u * P;
    *runs = 0;
    *gap = 0u;
    *late = 0u;
    while (now < end) {
        uint64_t target = sys_due, wake;
        if (honour_drain && drain_due < target) target = drain_due;
        if (target > now + P) target = now + P; /* IDLE_WAIT_MS: at least once a second */
        wake = (uint64_t)((int64_t)target + jitter(9000) + 7000); /* -2 ms .. +16 ms */
        now = wake > now ? wake : now + 1u;
        (void)sched_take(&sys_due, P, now);
        uint64_t was_due = drain_due;
        if (old_rule ? now >= drain_due : sched_take(&drain_due, P, now)) {
            if (now - was_due > *late) *late = now - was_due;
            if (old_rule) drain_due = now + P;
            if (last != 0u && now - last > *gap) *gap = now - last;
            last = now;
            (*runs)++;
        }
    }
}

static void test_early_wakes(void)
{
    unsigned runs;
    uint64_t gap, late;
    loop_sim(false, true, &runs, &gap, &late); /* the fix: due-time rule, and the wait honours it */
    CHECK(runs >= 599u && runs <= 600u);
    CHECK(gap <= P + 20000u);  /* never more than a period plus the wakes' lateness */
    CHECK(late <= 20000u);     /* each drain within 20 ms of its due time */
    loop_sim(false, false, &runs, &gap, &late); /* the rule alone: no skips, but up to 0.4 s late */
    CHECK(runs >= 599u && late >= 350000u);
    loop_sim(true, false, &runs, &gap, &late); /* negative control: the code as it was */
    CHECK(runs < 560u);
    CHECK(gap >= 2u * P - 20000u); /* the 2 s gaps of the service log */
}

/* Every wake 3 ms late, for 600 periods: exactly 600 runs and no drift of the grid. */
static void test_no_drift(void)
{
    uint64_t start = 5u * P, due = start;
    unsigned runs = 0, k;
    for (k = 0; k < 600u; k++) {
        if (sched_take(&due, P, start + k * P + 3000u)) runs++;
    }
    CHECK(runs == 600u);
    CHECK(due == start + 600u * P);
}

/* A stall (a long call, a debugger, a sleep the clock counts): one run, then the grid. */
static void test_stall_no_burst(void)
{
    uint64_t due = 100u * P, now = due + 3600u * P + 250000u; /* an hour and a quarter second late */
    unsigned runs = 0;
    uint64_t t;
    CHECK(sched_take(&due, P, now));
    CHECK(due == 100u * P + 3601u * P); /* the first grid point after now: 0.75 s away */
    /* wake every millisecond for the next 2 s: exactly 2 runs, both on the grid */
    for (t = now + 1000u; t <= now + 2u * P; t += 1000u) {
        if (sched_take(&due, P, t)) runs++;
    }
    CHECK(runs == 2u);
    CHECK(due == 100u * P + 3603u * P);
}

/* A sleep gap of 9 hours at a large uptime (the steady clock may or may not count sleep; both
 * cases): one run after waking, and the next due time within one period. */
static void test_sleep_gap(void)
{
    uint64_t base = (1ull << 52), due = base, wake = base + 9ull * 3600u * P + 123u;
    CHECK(sched_take(&due, 10u * P, wake));
    CHECK(due > wake && due - wake <= 10u * P && (due - base) % (10u * P) == 0u);
    CHECK(!sched_take(&due, 10u * P, wake + 1u)); /* no second run right after */
    /* a clock that did not count the sleep: just the next ordinary tick */
    due = base + P;
    CHECK(sched_take(&due, P, base + P + 2u) && due == base + 2u * P);
}

int main(void)
{
    test_basics();
    test_early_wakes();
    test_no_drift();
    test_stall_no_burst();
    test_sleep_gap();
    return CHECK_DONE();
}
