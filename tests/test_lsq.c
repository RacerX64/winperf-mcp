/*
 * test_lsq.c - the least-squares slope behind the service's memory growth check (DESIGN.md
 * section 4). A week of 10-minute readings (1 008), as the service would see them: hours
 * since warm-up, KiB above the warm-up reading. The noise is +-600 KiB, the spread measured
 * on the owner's PC on 2026-11-30, from a fixed pseudo-random sequence so the result is the
 * same on every run.
 */
#include <math.h>
#include <stdint.h>

#include "core/lsq.h"
#include "support/check.h"

#define WEEK_READINGS 1008

/* A small linear congruential generator: deterministic noise in [-600, 600] KiB. */
static double noise(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return ((double)(*state >> 8) / 16777215.0) * 1200.0 - 600.0;
}

static double fit_week(double kib_per_hour, uint32_t seed)
{
    lsq_fit f;
    double slope;
    int i;
    lsq_init(&f);
    for (i = 0; i < WEEK_READINGS; i++) {
        double t = (double)i / 6.0; /* every 10 minutes, in hours */
        lsq_add(&f, t, kib_per_hour * t + noise(&seed));
    }
    CHECK(lsq_slope(&f, &slope));
    return slope;
}

/* Flat memory: the slope comes out near 0. With this noise its standard error is about
 * 0.2 KiB an hour, so 2 KiB an hour is generous, and far below the 256 KiB limit. */
static void test_flat_week(void)
{
    CHECK(fabs(fit_week(0.0, 1u)) < 2.0);
    CHECK(fabs(fit_week(0.0, 99u)) < 2.0);
}

/* A slow leak of 100 KiB an hour, under the limit, is measured within 1 %; one of 300, over
 * it, too. */
static void test_known_slopes(void)
{
    CHECK(fabs(fit_week(100.0, 7u) - 100.0) < 1.0);
    CHECK(fabs(fit_week(300.0, 7u) - 300.0) < 3.0);
}

/* Last night's readings (2026-11-30 04:03-11:24 UTC, private bytes in KiB above the warm-up
 * reading of 9 052 160 bytes at 04:03:50), as the service now fits them: +63 KiB an hour,
 * the figure computed outside the build. */
static void test_last_night(void)
{
    static const double minutes[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140,
                                     150, 160, 170, 180, 190, 200, 210, 220, 230, 240, 250, 260, 270,
                                     280, 290, 300, 310, 320, 330, 340, 350, 360, 370, 380, 390, 400,
                                     410, 420, 430, 440};
    static const double bytes[] = {9052160, 9146368, 9433088, 9433088, 9433088, 8916992, 8925184,
                                   9785344, 9433088, 9146368, 9433088, 8929280, 9437184, 9433088,
                                   9433088, 9433088, 9809920, 9809920, 9809920, 9437184, 9809920,
                                   9809920, 9433088, 9809920, 9433088, 9809920, 9785344, 9809920,
                                   9809920, 9809920, 9052160, 9809920, 9809920, 9809920, 9433088,
                                   9814016, 9052160, 9809920, 9433088, 9433088, 9809920, 9809920,
                                   9809920, 9814016, 9437184};
    lsq_fit f;
    double slope;
    size_t i;
    CHECK_EQ_INT(sizeof minutes / sizeof minutes[0], sizeof bytes / sizeof bytes[0]);
    lsq_init(&f);
    for (i = 0; i < sizeof bytes / sizeof bytes[0]; i++) {
        lsq_add(&f, minutes[i] / 60.0, (bytes[i] - bytes[0]) / 1024.0);
    }
    CHECK(lsq_slope(&f, &slope));
    CHECK(slope > 40.0 && slope < 80.0);
    CHECK(slope < 256.0);
}

/* Too few readings, or all at one time: no slope, and 0. */
static void test_degenerate(void)
{
    lsq_fit f;
    double slope = 1.0;
    lsq_init(&f);
    CHECK(!lsq_slope(&f, &slope) && slope == 0.0);
    lsq_add(&f, 1.0, 5.0);
    CHECK(!lsq_slope(&f, &slope));
    lsq_add(&f, 1.0, 9.0);
    CHECK(!lsq_slope(&f, &slope)); /* same t twice */
    lsq_add(&f, 2.0, 9.0);
    CHECK(lsq_slope(&f, &slope));
}

int main(void)
{
    test_flat_week();
    test_known_slopes();
    test_last_night();
    test_degenerate();
    return CHECK_DONE();
}
