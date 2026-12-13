/*
 * test_procev_delay.c - how late process events are (core/procev_delay.h): ETW's delivery delay
 * (queue time minus event time) decides "late", never the time an event then waited in our
 * queue; the 4 s and 5 s boundaries; percentiles to the 10 ms bin; and the tick arithmetic at
 * QPC rates and uptimes far beyond real ones.
 */
#include <stdint.h>

#include "core/procev_delay.h"
#include "support/check.h"

#define FREQ 10000000ull /* 10 MHz, Windows' usual QPC rate */
#define S(x) ((uint64_t)((x) * (double)FREQ))

/* The three times of one event, as the service measures it: ETW's delay into one distribution,
 * the queue wait into another. Returns "late". */
static bool event(procev_delay *etw, procev_delay *wait, double ts, double enq, double drained)
{
    (void)procev_delay_add(wait, procev_ticks_us(S(enq), S(drained), FREQ));
    return procev_delay_add(etw, procev_ticks_us(S(ts), S(enq), FREQ));
}

static void test_late_is_etw_delay_only(void)
{
    static procev_delay etw, wait; /* static: 4 KiB each, zeroed */
    /* Delivered 3 s after it happened, then 3 s in our queue: 6 s in all, but not late. */
    CHECK(!event(&etw, &wait, 100.0, 103.0, 106.0));
    CHECK(etw.late == 0u && wait.max_us == 3000000u);
    /* Delivered 5.2 s after it happened, drained at once: late. */
    CHECK(event(&etw, &wait, 200.0, 205.2, 205.2));
    CHECK(etw.late == 1u && etw.over_warn == 1u && etw.max_us == 5200000u);
}

static void test_bounds(void)
{
    static procev_delay d;
    CHECK(!procev_delay_add(&d, 4000000u)); /* exactly 4 s: not over */
    CHECK(d.over_warn == 0u);
    CHECK(!procev_delay_add(&d, 4000001u)); /* 1 us over 4 s: reported */
    CHECK(d.over_warn == 1u && d.late == 0u);
    CHECK(!procev_delay_add(&d, 5000000u)); /* exactly the margin: complete */
    CHECK(d.late == 0u);
    CHECK(procev_delay_add(&d, 5000001u)); /* 1 us past it: late */
    CHECK(d.late == 1u && d.over_warn == 3u && d.n == 4u);
}

/* 1 000 delays: 990 of 1.2 s, 9 of 3.5 s, one of 12 s (past the last bin). */
static void test_percentiles(void)
{
    static procev_delay d;
    uint32_t i;
    CHECK(procev_delay_pct(&d, 50) == 0u); /* none yet */
    for (i = 0; i < 990u; i++) (void)procev_delay_add(&d, 1200000u);
    for (i = 0; i < 9u; i++) (void)procev_delay_add(&d, 3500000u);
    (void)procev_delay_add(&d, 12000000u);
    CHECK(procev_delay_pct(&d, 50) == 1210000u);  /* the upper edge of the 1.20-1.21 s bin */
    CHECK(procev_delay_pct(&d, 99) == 1210000u);  /* the 990th value */
    CHECK(procev_delay_pct(&d, 100) == 12000000u); /* the last bin gives the maximum */
    CHECK(d.max_us == 12000000u && d.bins[PROCEV_DELAY_BINS - 1u] == 1u);
    for (i = 0; i < 20u; i++) (void)procev_delay_add(&d, 3500000u); /* now 29 of 1 020 at 3.5 s */
    CHECK(procev_delay_pct(&d, 99) == 3510000u);
}

static void test_ticks(void)
{
    uint64_t f = 3000000000ull, now = 365ull * 86400ull * f; /* 3 GHz, a year of uptime */
    CHECK(procev_ticks_us(now - 60ull * f - f / 2u, now, f) == 60500000u);
    CHECK(procev_ticks_us(2000u, 1000u, FREQ) == 0u); /* not later: no delay */
    CHECK(procev_ticks_us(0u, 1000u, 0u) == 0u);      /* no frequency */
}

int main(void)
{
    test_late_is_etw_delay_only();
    test_bounds();
    test_percentiles();
    test_ticks();
    return CHECK_DONE();
}
