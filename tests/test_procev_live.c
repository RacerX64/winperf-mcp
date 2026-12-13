/*
 * test_procev_live.c - when `complete_through_utc` may be given (core/procev_live.h; owner,
 * 2026-12-02, P1-1 and P1-1a): each of the three conditions failing on its own, the
 * cross-check's window at every process interval level (10, 15, 20, 30 s), a missed scheduled
 * snapshot, and the value itself (now minus 5 s, or null).
 */
#include <string.h>

#include "core/hist_budget.h" /* hist_budget_levels_s: the process interval levels */
#include "core/procev_live.h"
#include "support/check.h"

#define S 1000000ull /* one second in microseconds */

/* A live session: everything seen just now, the cross-check 2 s ago, at a 10 s interval. */
static procev_live_in live(void)
{
    procev_live_in in;
    memset(&in, 0, sizeof in);
    in.running = true;
    in.complete = true;
    in.query_age_us = 3u * S;
    in.thread_age_us = 0u;
    in.check_age_us = 2u * S;
    in.interval_s = 10u;
    return in;
}

static void test_each_condition_alone(void)
{
    procev_live_in in = live();
    CHECK(procev_live(&in) == PROCEV_LIVE_YES);

    in = live(); in.running = false;
    CHECK(procev_live(&in) == PROCEV_LIVE_NOT_RUNNING);
    in = live(); in.complete = false; /* a loss period is open */
    CHECK(procev_live(&in) == PROCEV_LIVE_LOSS);

    /* 1. the session query: 15 s is still live, a microsecond more is not, never is not */
    in = live(); in.query_age_us = 15u * S;
    CHECK(procev_live(&in) == PROCEV_LIVE_YES);
    in.query_age_us = 15u * S + 1u;
    CHECK(procev_live(&in) == PROCEV_LIVE_QUERY_OLD);
    in.query_age_us = PROCEV_AGE_NEVER; /* not yet since the session started: its own words */
    CHECK(procev_live(&in) == PROCEV_LIVE_QUERY_NONE);

    /* 2. the consumer thread inside ProcessTrace: the same 15 s, whatever the interval */
    in = live(); in.thread_age_us = 15u * S;
    CHECK(procev_live(&in) == PROCEV_LIVE_YES);
    in.thread_age_us = 15u * S + 1u;
    CHECK(procev_live(&in) == PROCEV_LIVE_THREAD_OLD);
    in.interval_s = 30u; /* a long process interval does not widen conditions 1 and 2 */
    CHECK(procev_live(&in) == PROCEV_LIVE_THREAD_OLD);
    in = live(); in.interval_s = 30u; in.query_age_us = 16u * S;
    CHECK(procev_live(&in) == PROCEV_LIVE_QUERY_OLD);
    in = live(); in.thread_age_us = PROCEV_AGE_NEVER;
    CHECK(procev_live(&in) == PROCEV_LIVE_THREAD_NONE);
    CHECK(strcmp(procev_live_text(PROCEV_LIVE_THREAD_NONE), procev_live_text(PROCEV_LIVE_THREAD_OLD)) != 0);

    /* 3. the cross-check: none yet, then too old */
    in = live(); in.check_age_us = PROCEV_AGE_NEVER;
    CHECK(procev_live(&in) == PROCEV_LIVE_NO_CHECK);
    in.check_age_us = 15u * S + 1u;
    CHECK(procev_live(&in) == PROCEV_LIVE_CHECK_OLD);
}

/* Condition 3's window is the interval plus 5 s, at every level the budget can choose. */
static void test_window_scales_with_interval(void)
{
    unsigned i;
    CHECK(HIST_BUDGET_LEVELS == 4u);
    CHECK(hist_budget_levels_s[0] == 10u && hist_budget_levels_s[3] == 30u);
    for (i = 0; i < HIST_BUDGET_LEVELS; i++) {
        uint32_t iv = hist_budget_levels_s[i];
        procev_live_in in = live();
        in.interval_s = iv;
        CHECK(procev_check_window_us(iv) == ((uint64_t)iv + 5u) * S);
        in.check_age_us = ((uint64_t)iv + 5u) * S;      /* the next snapshot is 5 s late: still live */
        CHECK(procev_live(&in) == PROCEV_LIVE_YES);
        in.check_age_us = ((uint64_t)iv + 5u) * S + 1u; /* later than that: not live */
        CHECK(procev_live(&in) == PROCEV_LIVE_CHECK_OLD);
    }
    { /* the worst case recorded in D20: 35 s at 30 s */
        procev_live_in in = live();
        in.interval_s = 30u;
        in.check_age_us = 35u * S;
        CHECK(procev_live(&in) == PROCEV_LIVE_YES);
    }
}

/* A scheduled snapshot that did not happen (failed, or the loop stalled): the last check ages
 * past interval + 5 s and the session is no longer live, though queries and the thread are fine. */
static void test_missed_snapshot(void)
{
    procev_live_in in = live();
    uint64_t t;
    unsigned not_live_from = 0;
    /* checks at 0 s; the one due at 10 s is missed; walk the clock second by second */
    for (t = 0; t <= 25u; t++) {
        in.check_age_us = t * S;
        in.query_age_us = (t % 10u) * S; /* the session query keeps succeeding */
        if (procev_live(&in) != PROCEV_LIVE_YES && not_live_from == 0u) not_live_from = (unsigned)t;
    }
    CHECK(not_live_from == 16u); /* live through 15 s, not live from the first second after */
    in.check_age_us = 16u * S;
    CHECK(procev_live(&in) == PROCEV_LIVE_CHECK_OLD);
}

static void test_value(void)
{
    uint64_t now = 133000000000000000ull;
    unsigned r;
    CHECK(procev_complete_through_100ns(PROCEV_LIVE_YES, now) == now - 50000000u); /* 5 s in 100 ns */
    for (r = 1; r < PROCEV_LIVE_REASONS; r++) {
        CHECK(procev_complete_through_100ns((procev_live_reason)r, now) == 0u); /* null */
        CHECK(procev_live_text((procev_live_reason)r)[0] != '\0');
    }
    CHECK(procev_complete_through_100ns(PROCEV_LIVE_YES, 10u) == 0u); /* no underflow */
    CHECK(strcmp(procev_live_text(PROCEV_LIVE_REASONS), "unknown") == 0);
}

int main(void)
{
    test_each_condition_alone();
    test_window_scales_with_interval();
    test_missed_snapshot();
    test_value();
    return CHECK_DONE();
}
