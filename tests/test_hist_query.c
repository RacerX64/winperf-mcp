/*
 * test_hist_query.c - the history query over a hand-filled ring (design 9). The first test is
 * ROADMAP Phase 6's acceptance question: "what was the top CPU user three minutes ago". QPC
 * runs at 10 MHz; t is seconds since boot; "now" is t = 600.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hist_query.h"
#include "support/check.h"

#define FREQ 10000000ull
#define NOW 600u

typedef struct fixture {
    arena ring_arena, scratch;
    hist_ring ring;
    hist_query q;
} fixture;

static fixture *setup(void)
{
    fixture *x = calloc(1, sizeof *x);
    if (x == NULL) { /* exit() never returns, so /analyze knows x is not NULL below */
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    arena_init(&x->ring_arena, 8u << 20);
    arena_init(&x->scratch, 4u << 20);
    CHECK(hist_ring_init(&x->ring, &x->ring_arena, FREQ) == WP_OK);
    return x;
}

static void teardown(fixture *x)
{
    arena_free(&x->ring_arena);
    arena_free(&x->scratch);
    free(x);
}

static void sys_row(fixture *x, uint32_t t, float cpu, bool rates)
{
    hist_sys_row *r = hist_slots_push(&x->ring.sys);
    if (!x->ring.started) {
        x->ring.started = true;
        x->ring.started_qpc = (uint64_t)t * FREQ;
    }
    r->qpc = (uint64_t)t * FREQ;
    r->cpu_total_pct = cpu;
    r->has_rates = (uint8_t)(rates ? 1 : 0);
    r->available_bytes = 8ull << 30;
    r->commit_bytes = 12ull << 30;
    r->commit_limit_bytes = 40ull << 30;
}

static void top(hist_top *e, uint32_t pid, const char *name, float a, float b)
{
    e->pid = pid;
    e->create_100ns = 1000u + pid;
    hist_copy_name(e->name, name);
    e->a = a;
    e->b = b;
}

/* A process snapshot at t: the background process at 5 %, and the spinner at 100 % from
 * t = 390 to 450 (3:30 to 2:30 before now). */
static void proc_row(fixture *x, uint32_t t, uint32_t seq)
{
    hist_proc_row *r = hist_slots_push(&x->ring.proc);
    r->qpc = (uint64_t)t * FREQ;
    r->seq = seq;
    r->interval_s = 10;
    r->has_rates = (uint8_t)(seq > 1u ? 1 : 0);
    r->cpu_count = 0;
    if (t >= 390u && t <= 450u) {
        top(&r->cpu[r->cpu_count++], 100, "spinner.exe", 100.0f, 99.0f);
    }
    top(&r->cpu[r->cpu_count++], 200, "background.exe", 5.0f, 2.0f);
    r->io_count = 2;
    top(&r->io[0], 300, "copy.exe", 500e6f, 0.0f);
    top(&r->io[1], 301, "writer.exe", 100e6f, 450e6f);
}

/* Ten minutes of readings, a process snapshot every 10 s. */
static void fill(fixture *x, uint32_t from)
{
    uint32_t t, seq = 0;
    for (t = from; t <= NOW; t++) {
        sys_row(x, t, (t >= 390u && t <= 450u) ? 9.0f : 4.0f, t > from);
        if (t % 10u == 0) proc_row(x, t, ++seq);
    }
}

static void ask(fixture *x, hist_metric m, uint32_t minutes, uint32_t buckets, uint32_t top_n)
{
    x->q.metric = m;
    x->q.minutes_back = minutes;
    x->q.buckets = buckets;
    x->q.top_n = top_n;
    x->q.now_qpc = (uint64_t)NOW * FREQ;
    CHECK(hist_query_run(&x->ring, &x->q, &x->scratch) == WP_OK);
}

/* The default call (5 minutes, 10 buckets of 30 s). Three minutes ago is t = 420: bucket 4
 * ([420, 450)); the spinner leads it and the one before, and nowhere else. */
static void test_top_three_minutes_ago(void)
{
    fixture *x = setup();
    const hq_bucket *b;
    fill(x, 0);
    ask(x, HQ_CPU, 5, 10, 3);
    CHECK(x->q.bucket_qpc == 30ull * FREQ);
    b = &x->q.bucket[4];
    CHECK(b->start_qpc == 420ull * FREQ && b->end_qpc == 450ull * FREQ);
    CHECK(b->samples == 30 && b->process_samples == 3);
    CHECK(b->top_count == 2 && b->top[0].pid == 100 && strcmp(b->top[0].name, "spinner.exe") == 0);
    CHECK(fabs(b->top[0].a_sum / b->top[0].samples - 100.0) < 1e-9 && b->top[0].samples == 3);
    CHECK(fabs(b->cpu_sum / b->samples - 9.0) < 1e-6 && fabs(b->cpu_max - 9.0) < 1e-6);
    CHECK(x->q.bucket[3].top[0].pid == 100);
    CHECK(x->q.bucket[6].top[0].pid == 200 && x->q.bucket[6].top_count == 1);
    CHECK(x->q.bucket[1].top[0].pid == 200);
    CHECK_EQ_INT(x->q.gap_count, 0);
    CHECK(fabs(x->q.coverage_pct - 100.0) < 0.5);
    CHECK_EQ_INT(x->q.interval_max_s, 10);
    teardown(x);
}

/* A service that started 3 minutes ago (t = 420): everything before is a service_started
 * gap; those buckets have no samples (not zeros); coverage about 60 %. */
static void test_service_started(void)
{
    fixture *x = setup();
    fill(x, 420);
    ask(x, HQ_CPU, 5, 10, 3);
    CHECK_EQ_INT(x->q.gap_count, 1);
    CHECK(x->q.gaps[0].reason == HIST_GAP_SERVICE_STARTED);
    CHECK(x->q.gaps[0].from_qpc == 300ull * FREQ && x->q.gaps[0].to_qpc == 420ull * FREQ);
    CHECK(x->q.bucket[0].samples == 0 && x->q.bucket[3].samples == 0 && x->q.bucket[0].top_count == 0);
    CHECK(x->q.bucket[4].samples == 29); /* t = 420 is the baseline: 421..449 */
    CHECK(fabs(x->q.coverage_pct - 60.0) < 0.5);
    teardown(x);
}

/* A stored sleep gap inside the period is reported, clipped to it. */
static void test_sleep_gap_reported(void)
{
    fixture *x = setup();
    hist_gap *g;
    fill(x, 0);
    g = hist_slots_push(&x->ring.gaps);
    g->from_qpc = 200ull * FREQ; /* starts before the period: clipped to t = 300 */
    g->to_qpc = 320ull * FREQ;
    g->reason = (uint8_t)HIST_GAP_SLEEP;
    ask(x, HQ_CPU, 5, 10, 3);
    CHECK_EQ_INT(x->q.gap_count, 1);
    CHECK(x->q.gaps[0].reason == HIST_GAP_SLEEP && x->q.gaps[0].from_qpc == 300ull * FREQ);
    teardown(x);
}

/* I/O ranks by read + write: writer.exe (550 MB/s together) before copy.exe (500 MB/s). */
static void test_io_ranking(void)
{
    fixture *x = setup();
    fill(x, 0);
    ask(x, HQ_IO, 5, 1, 5);
    CHECK(x->q.bucket[0].top_count == 2);
    CHECK(x->q.bucket[0].top[0].pid == 301 && x->q.bucket[0].top[1].pid == 300);
    teardown(x);
}

static hist_event *event(fixture *x, hist_event_kind k, uint32_t pid, uint32_t seq, uint32_t t_seen, uint32_t t_gone)
{
    hist_event *e = hist_slots_push(&x->ring.events);
    e->kind = (uint8_t)k;
    e->pid = pid;
    e->seq = seq;
    e->create_100ns = 5000u + pid;
    e->seen_qpc = (uint64_t)t_seen * FREQ;
    e->gone_qpc = (uint64_t)t_gone * FREQ;
    (void)snprintf(e->name, sizeof e->name, "p%u.exe", (unsigned)pid);
    return e;
}

/* Starts and exits of one process become one entry, newest activity first; an exit whose
 * start is not in the ring has seen_samples -1; a running one counts to the last snapshot. */
static void test_events_merged(void)
{
    fixture *x = setup();
    uint32_t i;
    fill(x, 0); /* the last snapshot (t = 600) is seq 61 */
    event(x, HIST_EV_STARTED, 10, 40, 400, 0);
    event(x, HIST_EV_EXITED, 10, 42, 420, 430);     /* seen in snapshots 40, 41, 42 */
    event(x, HIST_EV_EXITED, 11, 50, 500, 510);     /* started before the ring */
    event(x, HIST_EV_STARTED, 12, 59, 580, 0);      /* still running: 59, 60, 61 */
    event(x, HIST_EV_STARTED, 13, 5, 50, 0);        /* outside the 5 minutes */
    ask(x, HQ_PROCESSES, 5, 10, 3);
    CHECK_EQ_INT(x->q.event_count, 3);
    CHECK(x->q.events[0].pid == 12 && x->q.events[0].seen_samples == 3 && !x->q.events[0].exited);
    CHECK(x->q.events[1].pid == 11 && x->q.events[1].seen_samples == -1 && x->q.events[1].exited);
    CHECK(x->q.events[2].pid == 10 && x->q.events[2].seen_samples == 3 && x->q.events[2].start_seen);
    CHECK(x->q.events[2].exited_after_qpc == 420ull * FREQ && x->q.events[2].exited_before_qpc == 430ull * FREQ);
    /* more than 50: capped, and counted */
    for (i = 0; i < 60; i++) event(x, HIST_EV_STARTED, 1000u + i, 60, 590, 0);
    ask(x, HQ_PROCESSES, 5, 10, 3);
    CHECK_EQ_INT(x->q.event_count, HQ_MAX_EVENTS);
    CHECK_EQ_INT(x->q.events_in_period, 63);
    teardown(x);
}

/* Asked further back than the boot (2026-11-30, a restart: minutes_back 10 at 5.9 minutes of
 * uptime). The period keeps its asked length and bucket width; everything before the
 * service's first reading, boot included, is one service_started gap from the period's start. */
static void test_period_before_boot(void)
{
    fixture *x = setup();
    uint32_t t;
    for (t = 150; t <= 354; t++) {       /* the service started 150 s after boot; now = 354 s */
        sys_row(x, t, 4.0f, t > 150);
        if (t % 10u == 0) proc_row(x, t, t / 10u - 14u);
    }
    x->q.metric = HQ_CPU;
    x->q.minutes_back = 10;
    x->q.buckets = 10;
    x->q.top_n = 3;
    x->q.now_qpc = 354ull * FREQ;
    CHECK(hist_query_run(&x->ring, &x->q, &x->scratch) == WP_OK);
    CHECK(x->q.bucket_qpc == 60ull * FREQ);            /* 10 minutes in 60 s buckets, as asked */
    CHECK(x->q.shift_qpc == 246ull * FREQ);            /* 600 s asked, 354 s since boot */
    CHECK(x->q.axis_now_qpc - x->q.period_start_qpc == 600ull * FREQ);
    CHECK_EQ_INT(x->q.gap_count, 1);
    CHECK(x->q.gaps[0].reason == HIST_GAP_SERVICE_STARTED);
    CHECK(x->q.gaps[0].from_qpc == x->q.period_start_qpc);
    CHECK(x->q.gaps[0].to_qpc == (150ull + 246ull) * FREQ); /* the first reading, on the shifted axis */
    CHECK(x->q.bucket[0].samples == 0 && x->q.bucket[5].samples == 0);
    CHECK(x->q.bucket[9].samples == 61);              /* 294..354 s: the last bucket includes now */
    CHECK(x->q.oldest_qpc == (150ull + 246ull) * FREQ);
    teardown(x);
}

/* An empty ring: one service_started gap over the whole period, no rows. */
static void test_empty_and_invalid(void)
{
    fixture *x = setup();
    ask(x, HQ_CPU, 5, 10, 3);
    CHECK(!x->q.has_rows && x->q.gap_count == 1 && x->q.gaps[0].reason == HIST_GAP_SERVICE_STARTED);
    x->q.buckets = 21;
    CHECK(hist_query_run(&x->ring, &x->q, &x->scratch) == WP_ERR_INVALID);
    teardown(x);
}

int main(void)
{
    test_top_three_minutes_ago();
    test_service_started();
    test_sleep_gap_reported();
    test_io_ranking();
    test_events_merged();
    test_period_before_boot();
    test_empty_and_invalid();
    return CHECK_DONE();
}
