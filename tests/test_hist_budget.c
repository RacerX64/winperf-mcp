/* test_hist_budget.c - the adaptive process interval (design 8.3, B2) on simulated hours.
 *
 * `simulate` plays the sampler: a system read every second and a snapshot every interval
 * in use, each with a given cost, and an evaluation every second (the controller itself
 * acts only once a minute). The costs are this PC's measurements (COLLECTOR_NOTES 18). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "core/hist_budget.h"
#include "support/check.h"

#define S 1000000ull /* one second in microseconds */

typedef struct sim {
    hist_budget *b;
    uint64_t now_s;        /* simulated time, seconds since start */
    uint64_t last_snap_s;
    uint64_t changed_at_s; /* the last interval change */
} sim;

/* `ev_us`: the process-event consumer thread's cost per second (Phase 7, D20), 0 without it. */
static void simulate_ev(sim *m, uint64_t seconds, double sys_us, double snap_us, double ev_us)
{
    uint64_t end = m->now_s + seconds;
    while (m->now_s < end) {
        m->now_s++;
        hist_budget_add(m->b, m->now_s * S, false, sys_us);
        if (ev_us > 0.0) {
            hist_budget_add_events(m->b, m->now_s * S, ev_us);
        }
        if (m->now_s - m->last_snap_s >= hist_budget_interval_s(m->b)) {
            hist_budget_add(m->b, m->now_s * S, true, snap_us);
            m->last_snap_s = m->now_s;
        }
        if (hist_budget_evaluate(m->b, m->now_s * S)) {
            m->changed_at_s = m->now_s;
        }
    }
}

static void simulate(sim *m, uint64_t seconds, double sys_us, double snap_us)
{
    simulate_ev(m, seconds, sys_us, snap_us, 0.0);
}

static hist_budget *fresh(sim *m)
{
    hist_budget *b = malloc(sizeof *b); /* about 64 KiB: not on the stack */
    if (b == NULL) { /* exit() never returns, so /analyze knows b is not NULL below */
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    hist_budget_init(b, 0);
    m->b = b;
    m->now_s = 0;
    m->last_snap_s = 0;
    m->changed_at_s = 0;
    return b;
}

/* Idle (10-minute run, corrected read, buffers reused: sys 190 us/s, snapshot 6 187 us):
 * predicted 0.019 + 0.062 = 0.081 %, so 10 s throughout. */
static void test_idle_stays(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    CHECK(hist_budget_predict(b, 0, 10) < 0.0); /* no snapshot yet */
    simulate(&m, 2u * 3600u, 190.0, 6187.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 10);
    CHECK(fabs(b->predicted_pct - 0.0809) < 0.001);
    CHECK(!b->over_budget);
    free(b);
}

/* Nothing changes in the first 30 minutes, however expensive. */
static void test_first_half_hour(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate(&m, 1799u, 361.0, 40000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 10);
    simulate(&m, 2u, 361.0, 40000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    free(b);
}

/* A load that makes a snapshot cost 9 000 us: 0.036 + 0.090 = 0.126 % at 10 s, 0.096 % at
 * 15 s. One step to 15 s, no further. When it ends, back to 10 s within the window. */
static void test_moderate_load_one_step_and_back(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    uint64_t load_end;
    simulate(&m, 3600u, 190.0, 6187.0);
    simulate(&m, 3600u, 361.0, 9000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    CHECK(!b->over_budget);
    load_end = m.now_s;
    simulate(&m, 3600u, 190.0, 6187.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 10);
    CHECK(m.changed_at_s > load_end && m.changed_at_s - load_end <= 30u * 60u);
    free(b);
}

/* One level at a time: a heavy load climbs 10 -> 15 -> 20 -> 30 a minute apart, and at
 * 30 s still over 0.100 % it stays there with over_budget. */
static void test_heavy_load_climbs_and_flags(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate(&m, 1800u, 361.0, 40000.0);  /* first evaluation at 30 min */
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    simulate(&m, 60u, 361.0, 40000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 20);
    simulate(&m, 60u, 361.0, 40000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 30);
    simulate(&m, 600u, 361.0, 40000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 30);
    CHECK(b->over_budget);
    CHECK(b->predicted_pct > 0.1);
    free(b);
}

/* The per-snapshot prediction is not fooled by the rate: right after a step to 15 s, the
 * window's 10 s snapshots give the same prediction for 10 s as before, so it does not step
 * straight back down. */
static void test_no_bounce_after_step(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate(&m, 1801u, 361.0, 9000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    simulate(&m, 600u, 361.0, 9000.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    free(b);
}

/* Between the thresholds (0.090 % < predicted(10 s) <= 0.100 %) nothing moves either way. */
static void test_hysteresis(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate(&m, 3600u, 250.0, 7000.0); /* 0.025 + 0.070 = 0.095 % */
    CHECK_EQ_INT(hist_budget_interval_s(b), 10);
    CHECK(fabs(b->predicted_pct - 0.095) < 0.001);
    free(b);
}

/* Phase 7 (owner, 2026-12-01): the prediction includes the process-event consumer's cost.
 * Measured: 0.39 us an event at 147 events a second under a build = 57 us a second (COLLECTOR_NOTES
 * 20). Idle sampler + that: 0.019 + 0.062 + 0.0057 = 0.087 %: stays at 10 s, the share reported. */
static void test_events_counted(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate_ev(&m, 2u * 3600u, 190.0, 6187.0, 57.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 10);
    CHECK(fabs(b->predicted_pct - (0.019 + 0.06187 + 0.0057)) < 0.001);
    CHECK(fabs(hist_budget_events_pct(b, m.now_s * S) - 0.0057) < 0.0002);
    free(b);
}

/* The busy sampler (sys 361 us/s, snapshot 6 377 us: 0.0999 % at 10 s, just under the line) plus
 * the events: 0.1056 %, so one step up to 15 s (0.0843 %), and it stays there. */
static void test_events_push_one_step(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate_ev(&m, 2u * 3600u, 361.0, 6377.0, 57.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 15);
    CHECK(!b->over_budget);
    free(b);
}

/* Events alone over the budget (1 200 us a second = 0.12 %): no interval can fix that, so the
 * sampler goes to 30 s and says over_budget. */
static void test_events_alone_over_budget(void)
{
    sim m;
    hist_budget *b = fresh(&m);
    simulate_ev(&m, 3u * 3600u, 190.0, 6187.0, 1200.0);
    CHECK_EQ_INT(hist_budget_interval_s(b), 30);
    CHECK(b->over_budget);
    CHECK(fabs(hist_budget_events_pct(b, m.now_s * S) - 0.12) < 0.001);
    free(b);
}

int main(void)
{
    test_idle_stays();
    test_first_half_hour();
    test_moderate_load_one_step_and_back();
    test_heavy_load_climbs_and_flags();
    test_no_bounce_after_step();
    test_hysteresis();
    test_events_counted();
    test_events_push_one_step();
    test_events_alone_over_budget();
    return CHECK_DONE();
}
