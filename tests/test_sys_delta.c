/* test_sys_delta.c - machine-wide CPU percentages from synthetic GetSystemTimes values. */
#include <math.h>
#include <string.h>

#include "core/sys_delta.h"
#include "support/check.h"

#define FREQ 10000000u
#define SECOND 10000000ull

static bool near(double a, double b) { return fabs(a - b) < 1e-6; }

static void snap(sys_snapshot *s, uint64_t qpc, uint64_t idle, uint64_t kernel, uint64_t user)
{
    memset(s, 0, sizeof *s);
    s->qpc = qpc;
    s->qpc_frequency = FREQ;
    s->logical_processors = 4;
    s->idle_100ns = idle;
    s->kernel_100ns = kernel;   /* includes idle, as Windows reports it */
    s->user_100ns = user;
}

/* 4 processors for 2 s = 8 s of CPU time: 1 s user, 1 s kernel work, 6 s idle. */
static void test_basic(void)
{
    sys_snapshot a, b;
    sys_delta d;
    snap(&a, 0, 100u * SECOND, 150u * SECOND, 40u * SECOND);
    snap(&b, 2u * FREQ, 106u * SECOND, 157u * SECOND, 41u * SECOND);
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(d.rates_valid && !d.counters_went_backwards);
    CHECK(near(d.cpu_total_pct, 25.0));
    CHECK(near(d.cpu_user_pct, 12.5));
    CHECK(near(d.cpu_kernel_pct, 12.5));
    CHECK(near(d.cpu_idle_pct, 75.0));
    CHECK(near(d.cpu_user_pct + d.cpu_kernel_pct + d.cpu_idle_pct, 100.0));
    CHECK(near(d.accounted_pct, 100.0));
}

/* The spinner on a 24-thread machine: one processor busy, the rest idle. */
static void test_one_core_busy(void)
{
    sys_snapshot a, b;
    sys_delta d;
    snap(&a, 0, 0, 0, 0);
    a.logical_processors = 24;
    snap(&b, 3u * FREQ, 69u * SECOND, 69u * SECOND, 3u * SECOND);
    b.logical_processors = 24;
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(near(d.cpu_total_pct, 100.0 / 24.0));
    CHECK(near(d.accounted_pct, 100.0));
}

static void test_zero_window_and_guards(void)
{
    sys_snapshot a, b;
    sys_delta d;
    snap(&a, 50, 10, 20, 5);
    snap(&b, 50, 10, 20, 5);                /* same QPC tick, no time accounted */
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(!d.rates_valid && d.cpu_total_pct == 0.0 && d.accounted_pct == 0.0);

    snap(&b, 50 + FREQ, 10, 20, 5);         /* time passed, but no CPU time accounted */
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(!d.rates_valid);

    snap(&b, FREQ, 5, 30, 6);               /* idle went backwards */
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(d.counters_went_backwards);

    snap(&b, FREQ, 100, 30, 6);             /* idle grew more than kernel: impossible */
    CHECK(sys_delta_compute(&a, &b, &d) == WP_OK);
    CHECK(d.counters_went_backwards && d.cpu_idle_pct <= 100.0 && d.cpu_total_pct >= 0.0);

    b.qpc_frequency = FREQ * 2u;
    CHECK(sys_delta_compute(&a, &b, &d) == WP_ERR_INVALID);
    b.qpc_frequency = FREQ;
    b.logical_processors = 8;
    CHECK(sys_delta_compute(&a, &b, &d) == WP_ERR_INVALID);
}

int main(void)
{
    test_basic();
    test_one_core_busy();
    test_zero_window_and_guards();
    return CHECK_DONE();
}
