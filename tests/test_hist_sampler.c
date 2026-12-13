/*
 * test_hist_sampler.c - what goes into the history ring: rates, top lists, starts and exits,
 * and the gaps (design 8.4; STATUS "Phase 6 handoff": gaps, never bogus rates), from made-up
 * readings. QPC runs at 10 MHz here; one second is FREQ ticks.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hist_sampler.h"
#include "support/check.h"

#define FREQ 10000000ull
#define SEC 10000000ull                 /* one second in 100-ns units */
#define T0 133000000000000000ull        /* a FILETIME for t = 0 */
#define CPUS 24u
#define MAX_P 320

typedef struct fake_snap {
    proc_snapshot s;
    proc_entry procs[MAX_P];
    proc_thread threads[MAX_P];
} fake_snap;

static fake_snap snap_a, snap_b, snap_c; /* static: about 80 KB each, too big for the stack */

static bool near(double a, double b, double tol) { return fabs(a - b) <= tol; }

/* A system reading at t seconds. `busy_s` is the CPU time used so far, summed over all
 * processors; everything else is idle. */
static sampler_sys sys_at(double t, double busy_s)
{
    sampler_sys r;
    memset(&r, 0, sizeof r);
    r.qpc = (uint64_t)(t * (double)FREQ);
    r.qpc_frequency = FREQ;
    r.system_time_100ns = T0 + (uint64_t)(t * (double)SEC);
    r.logical_processors = CPUS;
    r.user_100ns = (uint64_t)(busy_s * (double)SEC);
    r.idle_100ns = (uint64_t)((t * CPUS - busy_s) * (double)SEC);
    r.kernel_100ns = r.idle_100ns; /* kernel includes idle; no kernel work here */
    r.available_bytes = 8ull << 30;
    r.commit_bytes = 12ull << 30;
    return r;
}

static void snap_init(fake_snap *f, double t)
{
    memset(f, 0, sizeof *f);
    f->s.qpc = (uint64_t)(t * (double)FREQ);
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = T0 + (uint64_t)(t * (double)SEC);
    f->s.logical_processors = CPUS;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
}

/* Add a process (in pid order) with one thread; cpu_s is its total CPU time so far. */
static void add_proc(fake_snap *f, uint32_t pid, uint32_t ppid, double created_t, double cpu_s, const char *name)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *th = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->parent_pid = ppid;
    p->create_time_100ns = T0 + (uint64_t)(created_t * (double)SEC);
    p->user_100ns = (uint64_t)(cpu_s * (double)SEC);
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    th->tid = pid + 1u;
    th->create_time_100ns = p->create_time_100ns;
    th->user_100ns = p->user_100ns;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
}

typedef struct fixture {
    arena ring_arena, scratch;
    hist_ring ring;
    hist_sampler s;
} fixture;

static fixture *setup(void)
{
    fixture *x = malloc(sizeof *x);
    if (x == NULL) { /* exit() never returns, so /analyze knows x is not NULL below */
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    arena_init(&x->ring_arena, 8u << 20);
    arena_init(&x->scratch, 4u << 20);
    CHECK(hist_ring_init(&x->ring, &x->ring_arena, FREQ) == WP_OK);
    hist_sampler_init(&x->s, &x->ring);
    return x;
}

static void teardown(fixture *x)
{
    arena_free(&x->ring_arena);
    arena_free(&x->scratch);
    free(x);
}

static const hist_sys_row *sys_row(const fixture *x, size_t i) { return hist_slots_at(&x->ring.sys, i); }

/* One core busy on 24 processors: 4.1667 % each second; the first row is a baseline. */
static void test_steady_rates(void)
{
    fixture *x = setup();
    int t;
    for (t = 0; t <= 5; t++) {
        sampler_sys r = sys_at(t, t * 1.0);
        hist_sampler_sys(&x->s, &r);
    }
    CHECK_EQ_INT(x->ring.sys.count, 6);
    CHECK(!sys_row(x, 0)->has_rates);
    CHECK(sys_row(x, 1)->has_rates && near(sys_row(x, 1)->cpu_total_pct, 100.0 / 24.0, 1e-3));
    CHECK(near(sys_row(x, 5)->cpu_total_pct, 100.0 / 24.0, 1e-3));
    CHECK_EQ_INT(x->ring.gaps.count, 0);
    CHECK(x->ring.started && x->ring.started_qpc == 0);
    teardown(x);
}

/* A sleep of 35 s: QPC keeps counting, the CPU counters do not. Across it the CPU would read
 * 1/36 of the truth; instead there is a gap from the last reading to the first after, and
 * that reading is a baseline. */
static void test_sleep_is_a_gap(void)
{
    fixture *x = setup();
    sampler_sys r;
    const hist_gap *g;
    int t;
    for (t = 0; t <= 10; t++) {
        r = sys_at(t, t * 12.0); /* half the machine busy */
        hist_sampler_sys(&x->s, &r);
    }
    hist_sampler_suspending(&x->s);   /* the notice opens nothing; the late reading is the sleep */
    r = sys_at(45, 10 * 12.0 + 0.5);  /* asleep: almost no CPU time passed */
    hist_sampler_sys(&x->s, &r);
    r = sys_at(46, 10 * 12.0 + 0.5 + 12.0);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    g = hist_slots_at(&x->ring.gaps, 0);
    CHECK(g->reason == HIST_GAP_SLEEP);
    CHECK(g->from_qpc == 10ull * FREQ && g->to_qpc == 45ull * FREQ);
    CHECK(!sys_row(x, 11)->has_rates);                 /* the reading at 45 s */
    CHECK(sys_row(x, 12)->has_rates && near(sys_row(x, 12)->cpu_total_pct, 50.0, 1e-3));
    teardown(x);
}

/* Fast Startup arrives as suspend, then a clock change, then resume: one gap (sleep). */
static void test_fast_startup_one_gap(void)
{
    fixture *x = setup();
    sampler_sys r = sys_at(0, 0);
    hist_sampler_sys(&x->s, &r);
    r = sys_at(1, 1);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_suspending(&x->s);
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);
    hist_sampler_resumed(&x->s);
    r = sys_at(600, 2);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_SLEEP);
    CHECK(!sys_row(x, 2)->has_rates);
    teardown(x);
}

/* This morning's sleep (2026-11-30, the owner's PC): the suspend notice at 12:03:36, three
 * more readings while the PC ran on, the sleep from 12:03:39, then on waking the clock-change
 * notice and the resume, and the next reading at 12:05:41. One gap, `sleep`, from the last
 * reading before the sleep to the first after; the three readings after the notice are
 * valid. (The first version opened the gap at the notice: a 1 s `sleep` gap, then the real
 * sleep labelled clock_changed.) */
static void test_sleep_after_late_notice(void)
{
    fixture *x = setup();
    sampler_sys r;
    const hist_gap *g;
    int t;
    for (t = 0; t <= 36; t++) {
        r = sys_at(t, t * 2.0);
        hist_sampler_sys(&x->s, &r);
    }
    hist_sampler_suspending(&x->s);
    for (t = 37; t <= 39; t++) {
        r = sys_at(t, t * 2.0);
        hist_sampler_sys(&x->s, &r);
        CHECK(sys_row(x, (size_t)t)->has_rates); /* still awake: real readings */
    }
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED); /* on waking */
    hist_sampler_resumed(&x->s);
    r = sys_at(161, 39 * 2.0 + 0.3);
    hist_sampler_sys(&x->s, &r);
    r = sys_at(162, 39 * 2.0 + 0.3 + 2.0);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    g = hist_slots_at(&x->ring.gaps, 0);
    CHECK(g->reason == HIST_GAP_SLEEP);
    CHECK(g->from_qpc == 39ull * FREQ && g->to_qpc == 161ull * FREQ);
    CHECK(!sys_row(x, 40)->has_rates);   /* 161 s: a baseline */
    CHECK(sys_row(x, 41)->has_rates);    /* 162 s: rates again */
    teardown(x);
}

/* A resume notice with no clock change, before any late reading: the sleep gap starts at the
 * last reading before it. A clock change with no suspend notice stays clock_changed. */
static void test_resume_only_and_plain_clock_change(void)
{
    fixture *x = setup();
    sampler_sys r = sys_at(0, 0);
    hist_sampler_sys(&x->s, &r);
    r = sys_at(1, 1);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_suspending(&x->s);
    hist_sampler_resumed(&x->s);
    r = sys_at(2, 2);                  /* on time: the gap is the resume's, not a late one */
    hist_sampler_sys(&x->s, &r);
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);
    r = sys_at(3, 3);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_resumed(&x->s);       /* a stray resume after the sleep was handled: nothing */
    r = sys_at(4, 4);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 2);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_SLEEP);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 1))->reason == HIST_GAP_CLOCK_CHANGED);
    CHECK(sys_row(x, 4)->has_rates);
    teardown(x);
}

/* The sleep of 2026-12-03 (Issue #29; COLLECTOR_NOTES 27), in its exact order: the suspend
 * notice at 11:57:40.275, a time-zone refresh 4 ms later (a clock-change notice while awake),
 * readings for 3 s more, the sleep, the wake's clock change, the resume. v0.7.0 gave a 1 s
 * `sleep` gap and a 129 s `clock_changed` one; the mark now waits for a gap longer than 2 s or
 * the resume notice: a short `clock_changed` gap, then the `sleep` gap. */
static void test_clock_change_just_before_sleep(void)
{
    fixture *x = setup();
    sampler_sys r;
    const hist_gap *g;
    int t;
    for (t = 0; t <= 10; t++) {
        r = sys_at(t, t * 2.0);
        hist_sampler_sys(&x->s, &r);
    }
    hist_sampler_suspending(&x->s);                       /* 10.275 */
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);   /* 10.279: the time-zone refresh */
    for (t = 11; t <= 13; t++) {                         /* still awake */
        r = sys_at(t, t * 2.0);
        hist_sampler_sys(&x->s, &r);
    }
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    g = hist_slots_at(&x->ring.gaps, 0);
    CHECK(g->reason == HIST_GAP_CLOCK_CHANGED && g->from_qpc == 10ull * FREQ && g->to_qpc == 11ull * FREQ);
    CHECK(x->s.sleep_coming);                            /* the mark is still there for the sleep */
    CHECK(sys_row(x, 13)->has_rates);                    /* 13 s: a real reading after the short gap */
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);   /* the wake's clock correction, 129 s later */
    r = sys_at(142, 13 * 2.0 + 0.3);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_resumed(&x->s);                         /* the resume notice, after that reading */
    r = sys_at(143, 13 * 2.0 + 0.3 + 2.0);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 2);
    g = hist_slots_at(&x->ring.gaps, 1);
    CHECK(g->reason == HIST_GAP_SLEEP && g->from_qpc == 13ull * FREQ && g->to_qpc == 142ull * FREQ);
    CHECK(!x->s.sleep_coming);
    CHECK(!sys_row(x, 14)->has_rates && sys_row(x, 15)->has_rates);
    teardown(x);

    /* The same, with the resume notice before the first reading after the wake: the open gap
     * is relabelled by the notice (Fast Startup's order). */
    x = setup();
    for (t = 0; t <= 10; t++) {
        r = sys_at(t, t * 2.0);
        hist_sampler_sys(&x->s, &r);
    }
    hist_sampler_suspending(&x->s);
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);
    r = sys_at(11, 22.0);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);
    hist_sampler_resumed(&x->s);
    r = sys_at(140, 22.3);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 2);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_CLOCK_CHANGED);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 1))->reason == HIST_GAP_SLEEP);
    teardown(x);

    /* A clock change opens a gap that a late reading closes (over 2 s) with no suspend notice:
     * still clock_changed, as before. */
    x = setup();
    r = sys_at(0, 0);
    hist_sampler_sys(&x->s, &r);
    hist_sampler_break(&x->s, HIST_GAP_CLOCK_CHANGED);
    r = sys_at(5, 1);
    hist_sampler_sys(&x->s, &r);
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_CLOCK_CHANGED);
    teardown(x);
}

/* A reading 3 s after the last (nominal 1 s): a late_ticks gap and a baseline, even with no
 * notice; a missed sleep looks exactly like this. 2 s is still on time. */
static void test_late_ticks(void)
{
    fixture *x = setup();
    sampler_sys r = sys_at(0, 0);
    hist_sampler_sys(&x->s, &r);
    r = sys_at(2, 2);
    hist_sampler_sys(&x->s, &r);
    CHECK(sys_row(x, 1)->has_rates);
    r = sys_at(5, 5);
    hist_sampler_sys(&x->s, &r);
    CHECK(!sys_row(x, 2)->has_rates);
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_LATE_TICKS);
    teardown(x);
}

/* Two snapshots 10 s apart: the spinner tops the CPU list at 100 % of one core; a process
 * started in between is an event with its parent's name; one that exited is an event that
 * gives the two snapshots around its exit. */
static void test_snapshots_tops_and_events(void)
{
    fixture *x = setup();
    const hist_proc_row *row;
    const hist_event *e0, *e1;

    snap_init(&snap_a, 100);
    add_proc(&snap_a, 4, 0, 0, 50, "System");
    add_proc(&snap_a, 100, 4, 10, 20, "spinner.exe");
    add_proc(&snap_a, 300, 4, 20, 1, "short.exe");
    snap_init(&snap_b, 110);
    add_proc(&snap_b, 4, 0, 0, 50.1, "System");
    add_proc(&snap_b, 100, 4, 10, 30, "spinner.exe");
    add_proc(&snap_b, 200, 100, 105, 0.2, "child.exe");

    CHECK(hist_sampler_procs(&x->s, &snap_a.s, 10, &x->scratch) == WP_OK);
    CHECK(hist_sampler_procs(&x->s, &snap_b.s, 10, &x->scratch) == WP_OK);
    CHECK_EQ_INT(x->ring.proc.count, 2);
    CHECK(!((const hist_proc_row *)hist_slots_at(&x->ring.proc, 0))->has_rates);
    row = hist_slots_at(&x->ring.proc, 1);
    CHECK(row->has_rates && row->seq == 2 && row->interval_s == 10);
    CHECK(row->cpu_count == 3);
    CHECK(row->cpu[0].pid == 100 && strcmp(row->cpu[0].name, "spinner.exe") == 0);
    CHECK(near(row->cpu[0].a, 100.0, 0.01));
    CHECK(row->window_100ns == 10ull * SEC);

    CHECK_EQ_INT(x->ring.events.count, 2);
    e0 = hist_slots_at(&x->ring.events, 0);
    e1 = hist_slots_at(&x->ring.events, 1);
    CHECK(e0->kind == HIST_EV_STARTED && e0->pid == 200 && e0->seq == 2);
    CHECK(strcmp(e0->parent_name, "spinner.exe") == 0);
    CHECK(e0->create_100ns == T0 + 105ull * SEC);
    CHECK(e1->kind == HIST_EV_EXITED && e1->pid == 300 && e1->seq == 1);
    CHECK(e1->seen_qpc == 100ull * FREQ && e1->gone_qpc == 110ull * FREQ);
    CHECK(strcmp(e1->parent_name, "System") == 0);
    teardown(x);
}

/* Across a sleep, the snapshot after it has no rates, but its starts and exits are kept. */
static void test_snapshot_across_sleep(void)
{
    fixture *x = setup();
    const hist_proc_row *row;
    sampler_sys r = sys_at(100, 0);
    hist_sampler_sys(&x->s, &r);
    snap_init(&snap_a, 100);
    add_proc(&snap_a, 100, 4, 10, 20, "spinner.exe");
    add_proc(&snap_a, 300, 4, 20, 1, "short.exe");
    CHECK(hist_sampler_procs(&x->s, &snap_a.s, 10, &x->scratch) == WP_OK);
    hist_sampler_break(&x->s, HIST_GAP_SLEEP);
    r = sys_at(105, 1); /* the gap closes at the first reading after it */
    hist_sampler_sys(&x->s, &r);
    snap_init(&snap_b, 105);
    add_proc(&snap_b, 100, 4, 10, 20.5, "spinner.exe");
    CHECK(hist_sampler_procs(&x->s, &snap_b.s, 10, &x->scratch) == WP_OK);
    row = hist_slots_at(&x->ring.proc, 1);
    CHECK(!row->has_rates && row->cpu_count == 0);
    CHECK_EQ_INT(x->ring.events.count, 1);
    CHECK(((const hist_event *)hist_slots_at(&x->ring.events, 0))->kind == HIST_EV_EXITED);
    snap_init(&snap_c, 115); /* the next one has rates again */
    add_proc(&snap_c, 100, 4, 10, 30.5, "spinner.exe");
    CHECK(hist_sampler_procs(&x->s, &snap_c.s, 10, &x->scratch) == WP_OK);
    CHECK(((const hist_proc_row *)hist_slots_at(&x->ring.proc, 2))->has_rates);
    teardown(x);
}

/* A late snapshot (25 s at a 10 s interval): no rates. */
static void test_late_snapshot(void)
{
    fixture *x = setup();
    snap_init(&snap_a, 0);
    add_proc(&snap_a, 100, 4, 0, 0, "spinner.exe");
    snap_init(&snap_b, 25);
    add_proc(&snap_b, 100, 4, 0, 25, "spinner.exe");
    CHECK(hist_sampler_procs(&x->s, &snap_a.s, 10, &x->scratch) == WP_OK);
    CHECK(hist_sampler_procs(&x->s, &snap_b.s, 10, &x->scratch) == WP_OK);
    CHECK(!((const hist_proc_row *)hist_slots_at(&x->ring.proc, 1))->has_rates);
    teardown(x);
}

/* A build starts hundreds of processes: at most HIST_EVENTS_PER_SNAPSHOT per snapshot, and
 * the rest counted. */
static void test_event_cap(void)
{
    fixture *x = setup();
    uint32_t i;
    snap_init(&snap_a, 0);
    add_proc(&snap_a, 4, 0, 0, 0, "System");
    snap_init(&snap_b, 10);
    add_proc(&snap_b, 4, 0, 0, 0, "System");
    for (i = 0; i < 300; i++) {
        add_proc(&snap_b, 1000u + i, 4, 5, 0, "cl.exe");
    }
    CHECK(hist_sampler_procs(&x->s, &snap_a.s, 10, &x->scratch) == WP_OK);
    CHECK(hist_sampler_procs(&x->s, &snap_b.s, 10, &x->scratch) == WP_OK);
    CHECK_EQ_INT(x->ring.events.count, HIST_EVENTS_PER_SNAPSHOT);
    CHECK_EQ_INT(x->s.events_dropped, 300 - HIST_EVENTS_PER_SNAPSHOT);
    teardown(x);
}

/* The ring overwrites its oldest row when full, and counts it. */
static void test_ring_wraps(void)
{
    fixture *x = setup();
    int t;
    for (t = 0; t < (int)HIST_SYS_CAP + 10; t++) {
        sampler_sys r = sys_at(t, t);
        hist_sampler_sys(&x->s, &r);
    }
    CHECK_EQ_INT(x->ring.sys.count, HIST_SYS_CAP);
    CHECK_EQ_INT(x->ring.sys.overwritten, 10);
    CHECK(sys_row(x, 0)->qpc == 10ull * FREQ);
    CHECK(((const hist_sys_row *)hist_slots_last(&x->ring.sys))->qpc == (uint64_t)(HIST_SYS_CAP + 9u) * FREQ);
    CHECK(hist_slots_at(&x->ring.sys, HIST_SYS_CAP) == NULL);
    teardown(x);
}

/* Names are cut at a UTF-8 character boundary. */
static void test_name_cut(void)
{
    char out[HIST_NAME_MAX];
    char in[80];
    memset(in, 'a', 46);
    /* The two bytes of U+00E9, straddling the cut at 47. Copied from a string literal: on
     * MSVC `char` is signed, so (char)0xC3 would not compile cleanly (C4310, Phase 2). */
    memcpy(in + 46, "\xC3\xA9", 3);
    hist_copy_name(out, in);
    CHECK_EQ_INT(strlen(out), 46);
    hist_copy_name(out, "short.exe");
    CHECK(strcmp(out, "short.exe") == 0);
}

int main(void)
{
    test_steady_rates();
    test_sleep_is_a_gap();
    test_fast_startup_one_gap();
    test_sleep_after_late_notice();
    test_resume_only_and_plain_clock_change();
    test_clock_change_just_before_sleep();
    test_late_ticks();
    test_snapshots_tops_and_events();
    test_snapshot_across_sleep();
    test_late_snapshot();
    test_event_cap();
    test_ring_wraps();
    test_name_cut();
    return CHECK_DONE();
}
