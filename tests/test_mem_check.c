/*
 * test_mem_check.c - the service's memory rules (core/mem_check.h, DESIGN.md section 4):
 * the two alarm thresholds, warm-up, and the growth slope fitted only over windows without
 * tool calls, with each quiet run fitted on its own so a level change made by calls is not
 * read as growth. Readings every 10 minutes, as the service takes them.
 */
#include <math.h>
#include <stdint.h>

#include "core/mem_check.h"
#include "support/check.h"

#define MIB (1024ull * 1024ull)
#define TEN_MIN_US (600ull * 1000000ull)

/* Deterministic noise in [-600, 600] KiB, as in test_lsq.c (the spread measured on the
 * owner's PC, 2026-11-30). */
static double noise_kib(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return ((double)(*state >> 8) / 16777215.0) * 1200.0 - 600.0;
}

static void test_thresholds(void)
{
    mem_check m;
    mem_verdict v;
    mem_check_init(&m, 0);
    mem_check_reading(&m, TEN_MIN_US, 30u * MIB, 0, false, &v);
    CHECK(v.alarm_bytes == 24u * MIB && v.over && !v.vendor_loaded);
    mem_check_reading(&m, 2 * TEN_MIN_US, 30u * MIB, 0, true, &v);
    CHECK(v.alarm_bytes == 48u * MIB && !v.over && v.vendor_loaded);
    mem_check_reading(&m, 3 * TEN_MIN_US, 48u * MIB + 1u, 0, true, &v);
    CHECK(v.over);
    mem_check_reading(&m, 4 * TEN_MIN_US, 24u * MIB, 0, false, &v);
    CHECK(!v.over); /* "above", not "at" */
}

static void test_warm_up(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t i;
    mem_check_init(&m, 0);
    for (i = 1; i <= 8; i++) {
        mem_check_reading(&m, i * TEN_MIN_US, (9u + i) * MIB, 0, false, &v); /* 1 MiB a reading */
        CHECK(!v.warm && !v.judged);
    }
    mem_check_reading(&m, 9 * TEN_MIN_US, 18u * MIB, 0, false, &v); /* 90 minutes */
    CHECK(v.warm && !v.judged);
}

/* Feeds `count` readings from t = start (in 10-minute steps), each at `kib` plus `per_hour`
 * KiB an hour plus noise; `calls` is the call count to report (constant = quiet). */
static void feed(mem_check *m, uint32_t *step, uint32_t count, double kib, double per_hour,
                 uint32_t calls, uint32_t *seed, mem_verdict *v)
{
    uint32_t i;
    for (i = 0; i < count; i++) {
        double hours = (double)*step / 6.0;
        double y = kib + per_hour * hours + noise_kib(seed);
        mem_check_reading(m, (uint64_t)*step * TEN_MIN_US, (uint64_t)(y * 1024.0), calls, false, v);
        (*step)++;
    }
}

/* Quiet and flat for 24 hours: judged, near 0, not growing. */
static void test_quiet_flat(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t step = 0, seed = 7;
    mem_check_init(&m, 0);
    feed(&m, &step, 144, 9000.0, 0.0, 0, &seed, &v);
    CHECK(v.judged && !v.growing && fabs(v.kib_per_hour) < 30.0);
    CHECK(v.runs == 1 && v.readings >= 130.0);
}

/* A leak while quiet: 400 KiB an hour over 24 hours is found. */
static void test_quiet_leak(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t step = 0, seed = 11;
    mem_check_init(&m, 0);
    feed(&m, &step, 144, 9000.0, 400.0, 0, &seed, &v);
    CHECK(v.judged && v.growing && fabs(v.kib_per_hour - 400.0) < 30.0);
}

/* The case that made the rule: flat while quiet, but calls in between raise the level by
 * 26 MiB once (the GPU vendor library) and 1 MiB later. A single line through every quiet
 * reading would read those steps as growth; the pooled runs read about 0. */
static void test_steps_between_quiet_runs(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t step = 0, seed = 3, calls = 0;
    mem_check_init(&m, 0);
    feed(&m, &step, 30, 9500.0, 0.0, calls, &seed, &v);   /* 5 h quiet at 9.3 MiB */
    feed(&m, &step, 1, 36000.0, 0.0, ++calls, &seed, &v); /* a window with calls */
    CHECK(!v.quiet);
    feed(&m, &step, 30, 36000.0, 0.0, calls, &seed, &v);  /* 5 h quiet at 35 MiB */
    feed(&m, &step, 2, 37000.0, 0.0, calls += 63, &seed, &v);
    feed(&m, &step, 30, 37000.0, 0.0, calls, &seed, &v);
    CHECK(v.judged && !v.growing && fabs(v.kib_per_hour) < 60.0);
    CHECK(v.runs == 3);
}

/* Busy all the time: no quiet window, so nothing is judged (the per-call rule covers it). */
static void test_never_quiet(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t i;
    mem_check_init(&m, 0);
    for (i = 1; i <= 60; i++) {
        mem_check_reading(&m, i * TEN_MIN_US, (36u * MIB) + i * 200u * 1024u, i * 140u, true, &v);
        CHECK(!v.quiet);
    }
    CHECK(v.warm && !v.judged && !v.growing && v.readings == 0.0);
}

/* Quiet runs of a single reading carry no slope; isolated quiet windows are not judged. */
static void test_single_quiet_windows(void)
{
    mem_check m;
    mem_verdict v;
    uint32_t i, calls = 0;
    mem_check_init(&m, 0);
    for (i = 1; i <= 60; i++) {
        if (i % 2 == 0) calls++; /* every other window has a call */
        mem_check_reading(&m, i * TEN_MIN_US, 30u * MIB + i * 100u * 1024u, calls, false, &v);
    }
    CHECK(!v.judged && v.readings == 0.0);
}

int main(void)
{
    test_thresholds();
    test_warm_up();
    test_quiet_flat();
    test_quiet_leak();
    test_steps_between_quiet_runs();
    test_never_quiet();
    test_single_quiet_windows();
    return CHECK_DONE();
}
