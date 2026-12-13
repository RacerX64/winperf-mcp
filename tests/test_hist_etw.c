/*
 * test_hist_etw.c - process events from the ETW session in the history ring (Phase 7, D20,
 * core/hist_etw.h): one row per process with exact times; the snapshots silent while the
 * session covers them; no process counted twice around a change of source; an exit whose start
 * is not among the recent rows; and what `history` makes of all of it (core/hist_query.c).
 * QPC runs at 10 MHz; one second is FREQ ticks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hist_etw.h"
#include "core/hist_name.h"
#include "core/hist_query.h"
#include "support/check.h"

#define FREQ 10000000ull
#define SEC 10000000ull
#define T0 133000000000000000ull
#define CPUS 8u
#define MAX_P 64

typedef struct fake_snap {
    proc_snapshot s;
    proc_entry procs[MAX_P];
    proc_thread threads[MAX_P];
} fake_snap;

static fake_snap snaps[4];

typedef struct fixture {
    arena ring_arena, scratch;
    hist_ring ring;
    hist_sampler s;
    hist_query q;
    double sys_t;       /* the last system reading, seconds */
} fixture;

static fixture *setup(void)
{
    fixture *x = calloc(1, sizeof *x);
    if (x == NULL) {
        (void)fprintf(stderr, "out of memory\n");
        exit(1);
    }
    arena_init(&x->ring_arena, 8u << 20);
    arena_init(&x->scratch, 8u << 20);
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

static uint64_t qpc(double t) { return (uint64_t)(t * (double)FREQ); }
static uint64_t ft(double t) { return T0 + (uint64_t)(t * (double)SEC); }

/* System readings every second up to t (the query needs them for its period). */
static void sys_to(fixture *x, double t)
{
    for (; x->sys_t <= t; x->sys_t += 1.0) {
        sampler_sys r;
        memset(&r, 0, sizeof r);
        r.qpc = qpc(x->sys_t);
        r.qpc_frequency = FREQ;
        r.system_time_100ns = ft(x->sys_t);
        r.logical_processors = CPUS;
        r.idle_100ns = (uint64_t)(x->sys_t * CPUS * (double)SEC);
        r.kernel_100ns = r.idle_100ns;
        hist_sampler_sys(&x->s, &r);
    }
}

static fake_snap *snap(int i, double t)
{
    fake_snap *f = &snaps[i];
    memset(f, 0, sizeof *f);
    f->s.qpc = qpc(t);
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = ft(t);
    f->s.logical_processors = CPUS;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
    return f;
}

static void add(fake_snap *f, uint32_t pid, uint32_t ppid, double created_t, const char *name)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *th = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->parent_pid = ppid;
    p->create_time_100ns = ft(created_t);
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    th->tid = pid + 1u;
    th->create_time_100ns = p->create_time_100ns;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
}

static void take(fixture *x, fake_snap *f)
{
    sys_to(x, (double)f->s.qpc / (double)FREQ);
    CHECK(hist_sampler_procs(&x->s, &f->s, 10, &x->scratch) == WP_OK);
}

static void start_ev(fixture *x, double t, uint32_t pid, uint32_t ppid, const char *name)
{
    procev_event e;
    memset(&e, 0, sizeof e);
    e.kind = (uint8_t)PROCEV_KIND_START;
    e.pid = pid;
    e.parent_pid = ppid;
    e.create_100ns = ft(t);
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    hist_etw_event(&x->s, &e, qpc(t));
}

static void stop_ev(fixture *x, double t, uint32_t pid, double created_t, uint32_t code, const char *name)
{
    procev_event e;
    memset(&e, 0, sizeof e);
    e.kind = (uint8_t)PROCEV_KIND_STOP;
    e.pid = pid;
    e.create_100ns = ft(created_t);
    e.exit_100ns = ft(t);
    e.exit_code = code;
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    hist_etw_event(&x->s, &e, qpc(t));
}

static const hist_event *row(const fixture *x, size_t i) { return hist_slots_at(&x->ring.events, i); }
static const hist_pev_period *period(const fixture *x, size_t i) { return hist_slots_at(&x->ring.pev, i); }

/* The session starts running (on) or is switched off (off) at t seconds. */
static void on(fixture *x, double t) { hist_etw_set_state(&x->s, HIST_ETW_RUNNING, 0, qpc(t), ft(t)); }
static void off(fixture *x, double t) { hist_etw_set_state(&x->s, HIST_ETW_DISABLED, 0, qpc(t), ft(t)); }

/* The processes view over the last `minutes` up to t; returns the summed starts and exits. */
static void ask(fixture *x, double t, uint32_t minutes, uint32_t *starts, uint32_t *exits)
{
    uint32_t b;
    sys_to(x, t);
    memset(&x->q, 0, sizeof x->q);
    x->q.metric = HQ_PROCESSES;
    x->q.minutes_back = minutes;
    x->q.buckets = 10;
    x->q.top_n = 3;
    x->q.now_qpc = qpc(t);
    CHECK(hist_query_run(&x->ring, &x->q, &x->scratch) == WP_OK);
    *starts = *exits = 0;
    for (b = 0; b < x->q.buckets; b++) {
        *starts += x->q.bucket[b].starts;
        *exits += x->q.bucket[b].exits;
    }
}

static const hq_event *listed(const fixture *x, uint32_t pid)
{
    size_t k;
    for (k = 0; k < x->q.event_count; k++) {
        if (x->q.events[k].pid == pid) return &x->q.events[k];
    }
    return NULL;
}

/* A start and its exit: one row, exact times, exit code; the parent named from the snapshot;
 * a process that lived between two snapshots is in none of them. */
static void test_one_row_per_process(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100);
    const hq_event *o;
    uint32_t st, ex;
    add(a, 4, 0, 0, "System");
    add(a, 500, 4, 50, "build.exe");
    take(x, a);
    on(x, 0);
    start_ev(x, 101.5, 600, 500, "cl.exe");
    stop_ev(x, 103.25, 600, 101.5, 2, "cl.exe");
    CHECK_EQ_INT(x->ring.events.count, 1);
    CHECK(row(x, 0)->source == HIST_SRC_ETW && row(x, 0)->kind == HIST_EV_STARTED && row(x, 0)->exited);
    CHECK(row(x, 0)->seen_qpc == qpc(101.5) && row(x, 0)->gone_qpc == qpc(103.25));
    CHECK(row(x, 0)->gone_wall_100ns == ft(103.25) && row(x, 0)->has_exit_code && row(x, 0)->exit_code == 2u);
    CHECK(strcmp(row(x, 0)->parent_name, "build.exe") == 0 && row(x, 0)->parent_pid == 500u);

    ask(x, 110, 5, &st, &ex);
    CHECK_EQ_INT(st, 1);
    CHECK_EQ_INT(ex, 1);
    o = listed(x, 600);
    CHECK(o != NULL && o->start_exact && o->exit_exact && o->has_exit_code && o->exit_code == 2u);
    CHECK(o != NULL && o->exited_after_qpc == o->exited_before_qpc);
    CHECK(o != NULL && o->seen_samples == 0);
    teardown(x);
}

/* A parent that started since the last snapshot is named from its own ETW row. */
static void test_parent_from_recent_rows(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100);
    add(a, 4, 0, 0, "System");
    take(x, a);
    on(x, 0);
    start_ev(x, 101, 700, 4, "msbuild.exe");
    start_ev(x, 102, 701, 700, "cl.exe");
    CHECK(strcmp(row(x, 1)->parent_name, "msbuild.exe") == 0);
    /* A parent pid that is not found stays unnamed: never a guess. */
    start_ev(x, 103, 702, 999, "x.exe");
    CHECK(row(x, 2)->parent_name[0] == '\0' && row(x, 2)->parent_pid == 999u);
    teardown(x);
}

/* While the session covers a whole interval, snapshots write no starts or exits; but a start the
 * snapshot saw (settled: at least 5 s old) that the session never delivered is a loss: a LOSS
 * period opens and that snapshot writes what it saw. */
static void test_covered_and_cross_check(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a); /* the first snapshot after the change */
    add(b, 4, 0, 0, "System");
    add(b, 790, 4, 104, "seen.exe");
    start_ev(x, 104, 790, 4, "seen.exe");
    take(x, b); /* the second: covered from here on; seen.exe delivered, so no row from it */
    CHECK_EQ_INT(x->ring.events.count, 1);
    CHECK_EQ_INT(x->ring.pev.count, 0);
    add(c, 4, 0, 0, "System");
    add(c, 790, 4, 104, "seen.exe");
    add(c, 800, 4, 112, "lost.exe"); /* settled (8 s old) and never delivered */
    take(x, c);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->kind == HIST_PEV_LOSS && period(x, 0)->why == HIST_LOSS_SNAPSHOT && period(x, 0)->count == 1u);
    /* back-dated to the last passing cross-check (110 s), not the detection (120 s) */
    CHECK(period(x, 0)->to_qpc == 0u && period(x, 0)->from_qpc == qpc(110) && period(x, 0)->from_wall_100ns == ft(110));
    CHECK_EQ_INT(x->ring.events.count, 2);
    CHECK(row(x, 1)->pid == 800u && row(x, 1)->source == HIST_SRC_SNAPSHOT);
    teardown(x);
}

/* The cross-check's record (owner, 2026-12-02, P1-1a): each pass stores its time and the
 * interval in force; a failure with no pass since the session became the source is dated from
 * that moment, never earlier; a new stretch as the source starts with no pass. */
static void test_cross_check_record_and_back_dating(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 130), *c = snap(2, 160), *d = snap(3, 190);
    on(x, 50);
    add(a, 4, 0, 0, "System");
    take(x, a); /* the first after the change: no check yet (both sources may hold a process) */
    CHECK(x->s.check_ok_qpc == 0u);
    add(b, 4, 0, 0, "System");
    sys_to(x, 130);
    CHECK(hist_sampler_procs(&x->s, &b->s, 30, &x->scratch) == WP_OK); /* at the 30 s level */
    CHECK(x->s.check_ok_qpc == qpc(130) && x->s.check_ok_wall == ft(130) && x->s.check_ok_interval_s == 30u);
    add(c, 4, 0, 0, "System");
    add(c, 900, 4, 140, "gone.exe"); /* settled, never delivered */
    sys_to(x, 160);
    CHECK(hist_sampler_procs(&x->s, &c->s, 30, &x->scratch) == WP_OK);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->kind == HIST_PEV_LOSS && period(x, 0)->from_qpc == qpc(130)); /* the whole 30 s */
    CHECK(x->s.check_ok_qpc == 0u && !x->s.etw_on);
    /* recovery: a whole interval with no loss after the detection (160 s) closes it, at the
     * second snapshot after it; the new stretch as the source starts with no pass */
    add(d, 4, 0, 0, "System");
    add(d, 900, 4, 140, "gone.exe");
    sys_to(x, 190);
    CHECK(hist_sampler_procs(&x->s, &d->s, 30, &x->scratch) == WP_OK);
    CHECK(period(x, 0)->to_qpc == 0u && !x->s.etw_on);
    a = snap(0, 220);
    add(a, 4, 0, 0, "System");
    add(a, 900, 4, 140, "gone.exe");
    sys_to(x, 220);
    CHECK(hist_sampler_procs(&x->s, &a->s, 30, &x->scratch) == WP_OK);
    CHECK(period(x, 0)->to_qpc == qpc(220) && x->s.etw_on && x->s.check_ok_qpc == 0u);
    teardown(x);

    /* no passing check at all since the session became the source: from that moment (50 s) */
    x = setup();
    a = snap(0, 100);
    b = snap(1, 110);
    on(x, 50);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    add(b, 910, 4, 104, "early.exe"); /* settled at 110 s, never delivered; no check has passed yet */
    take(x, b);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->from_qpc == qpc(50) && period(x, 0)->from_wall_100ns == ft(50));
    teardown(x);
}

/* A start younger than 5 s at a snapshot is checked at the next one: delivered by then, no loss. */
static void test_young_start_checked_later(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120), *d = snap(3, 130);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    add(c, 4, 0, 0, "System");
    add(c, 810, 4, 118, "young.exe"); /* 2 s old at the snapshot: its event may still be on its way */
    take(x, c);
    CHECK_EQ_INT(x->ring.pev.count, 0);
    start_ev(x, 118, 810, 4, "young.exe"); /* delivered after the snapshot */
    add(d, 4, 0, 0, "System");
    add(d, 810, 4, 118, "young.exe");
    add(d, 820, 4, 124, "other.exe"); /* settled (6 s old), never delivered: this one is a loss */
    take(x, d);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->count == 1u);
    teardown(x);
}

/* The first start a failed check found missing is kept for the log (owner, 2026-12-03): its
 * pid, name, start and the check's time; then, if its start arrives from ETW after all, that is
 * noted too (late, not lost). A held-back young start that exited before the next check has no
 * name there; a check with two missing keeps the first and the count. */
static void test_miss_named_then_arrived(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120), *d = snap(3, 130);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    CHECK(x->s.miss.seq == 0u);
    add(c, 4, 0, 0, "System");
    add(c, 800, 4, 112, "lost.exe"); /* settled (8 s old) and not delivered */
    take(x, c);
    CHECK(x->s.miss.seq == 1u && x->s.miss.pid == 800u && x->s.miss.create_100ns == ft(112));
    CHECK(strcmp(x->s.miss.name, "lost.exe") == 0 && x->s.miss.check_wall_100ns == ft(120));
    CHECK(x->s.miss.missing == 1u && x->s.miss.arrived_seq != x->s.miss.seq);
    start_ev(x, 113, 800, 4, "lost.exe"); /* another process with the same pid: not it */
    CHECK(x->s.miss.arrived_seq != x->s.miss.seq);
    start_ev(x, 112, 800, 4, "lost.exe"); /* it, after the check: late, not lost */
    CHECK(x->s.miss.arrived_seq == x->s.miss.seq && x->s.miss.arrived_ts_qpc == qpc(112));
    teardown(x);

    x = setup();
    a = snap(0, 100);
    b = snap(1, 110);
    c = snap(2, 120);
    d = snap(3, 130);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    add(c, 4, 0, 0, "System");
    add(c, 810, 4, 118, "young.exe"); /* 2 s old: held back for the next check */
    take(x, c);
    add(d, 4, 0, 0, "System"); /* young.exe has exited, never delivered */
    add(d, 820, 4, 124, "other.exe"); /* settled, never delivered either */
    take(x, d);
    CHECK(x->s.miss.seq == 1u && x->s.miss.pid == 810u && x->s.miss.name[0] == '\0');
    CHECK(x->s.miss.missing == 2u);
    teardown(x);
}

/* Lost notices open a LOSS period; the snapshots write events during it (left to the session
 * when it delivered them); it closes at the first snapshot after a whole interval without loss. */
static void test_loss_period_and_recovery(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120), *d = snap(3, 130);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    hist_etw_loss(&x->s, HIST_LOSS_NOTICE, 3, qpc(112), ft(112));
    hist_etw_loss(&x->s, HIST_LOSS_QUEUE, 2, qpc(113), ft(113));
    start_ev(x, 114, 830, 4, "kept.exe"); /* the session still delivers some */
    add(c, 4, 0, 0, "System");
    add(c, 830, 4, 114, "kept.exe");
    add(c, 831, 4, 115, "missed.exe");
    take(x, c); /* writes missed.exe only */
    CHECK_EQ_INT(x->ring.events.count, 2);
    CHECK(row(x, 1)->pid == 831u && row(x, 1)->source == HIST_SRC_SNAPSHOT);
    CHECK(period(x, 0)->kind == HIST_PEV_LOSS && period(x, 0)->count == 5u &&
          period(x, 0)->why == (HIST_LOSS_NOTICE | HIST_LOSS_QUEUE) && period(x, 0)->to_qpc == 0u);
    CHECK(!x->s.etw_on);
    add(d, 4, 0, 0, "System");
    add(d, 830, 4, 114, "kept.exe");
    add(d, 831, 4, 115, "missed.exe");
    take(x, d); /* nothing since 113, before the previous snapshot (120): closed here */
    CHECK(period(x, 0)->to_qpc == qpc(130));
    CHECK(x->s.etw_on);
    teardown(x);
}

/* Switched off, failed, on again: one period each, a failure with its Windows error; a loss
 * while not running adds nothing. */
static void test_state_periods(void)
{
    fixture *x = setup();
    off(x, 10);
    off(x, 11); /* the same state again: no new period */
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->kind == HIST_PEV_DISABLED && period(x, 0)->to_qpc == 0u);
    hist_etw_loss(&x->s, HIST_LOSS_NOTICE, 1, qpc(12), ft(12));
    CHECK_EQ_INT(x->ring.pev.count, 1);
    on(x, 20);
    CHECK(period(x, 0)->to_qpc == qpc(20) && x->s.etw_on);
    hist_etw_set_state(&x->s, HIST_ETW_FAILED, 1450u, qpc(30), ft(30));
    CHECK_EQ_INT(x->ring.pev.count, 2);
    CHECK(period(x, 1)->kind == HIST_PEV_FAILED && period(x, 1)->error == 1450u && !x->s.etw_on);
    hist_etw_set_state(&x->s, HIST_ETW_FAILED, 1450u, qpc(31), ft(31));
    CHECK_EQ_INT(x->ring.pev.count, 2);
    hist_etw_set_state(&x->s, HIST_ETW_FAILED, 5u, qpc(32), ft(32)); /* another error: a new period */
    CHECK_EQ_INT(x->ring.pev.count, 3);
    CHECK(period(x, 1)->to_qpc == qpc(32));
    on(x, 40);
    CHECK(period(x, 2)->to_qpc == qpc(40));
    teardown(x);
}

/* Unread versions (design 2.2): a LOSS period that names the event and its version, the first
 * version kept with a "more" bit, other ids ignored, nothing recorded while not running; the
 * period stays 48 bytes (the three bytes fill padding). */
static void test_unread_versions(void)
{
    fixture *x = setup();
    CHECK(sizeof(hist_pev_period) == 48u);
    on(x, 0);
    hist_etw_unread(&x->s, 1u, 5u, qpc(10), ft(10));
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->kind == HIST_PEV_LOSS && period(x, 0)->why == HIST_LOSS_UNSUPPORTED &&
          period(x, 0)->count == 1u && period(x, 0)->from_qpc == qpc(10));
    CHECK(period(x, 0)->unread == HIST_UNREAD_START && period(x, 0)->unread_start_version == 5u);
    CHECK(!x->s.etw_on); /* snapshots cover this time */
    hist_etw_unread(&x->s, 1u, 5u, qpc(11), ft(11));
    hist_etw_unread(&x->s, 2u, 3u, qpc(12), ft(12));
    CHECK(period(x, 0)->count == 3u && period(x, 0)->unread == (HIST_UNREAD_START | HIST_UNREAD_STOP) &&
          period(x, 0)->unread_stop_version == 3u);
    hist_etw_unread(&x->s, 1u, 6u, qpc(13), ft(13)); /* a second start version in the same period */
    CHECK(period(x, 0)->unread_start_version == 5u && (period(x, 0)->unread & HIST_UNREAD_MORE) != 0u);
    hist_etw_unread(&x->s, 9u, 1u, qpc(14), ft(14)); /* not a start or a stop: nothing */
    CHECK(period(x, 0)->count == 4u);
    hist_etw_loss(&x->s, HIST_LOSS_QUEUE, 2u, qpc(15), ft(15)); /* other losses join the same period */
    CHECK(period(x, 0)->why == (HIST_LOSS_UNSUPPORTED | HIST_LOSS_QUEUE) && period(x, 0)->count == 6u);
    off(x, 20);
    hist_etw_unread(&x->s, 1u, 5u, qpc(21), ft(21)); /* switched off: the DISABLED period stands */
    CHECK_EQ_INT(x->ring.pev.count, 2);
    CHECK(period(x, 1)->kind == HIST_PEV_DISABLED && period(x, 1)->unread == 0u);
    teardown(x);
}

/* The index of recent rows keeps finding every recent process while old entries are reused
 * (the hash table's removal), and forgets only the oldest. */
static void test_index_reuse(void)
{
    fixture *x = setup();
    uint32_t i, found = 0, gone = 0;
    on(x, 0);
    for (i = 0; i < 3u * HIST_ETW_RECENT; i++) {
        start_ev(x, 1 + (double)i * 1e-4, 10000 + i, 4, "p.exe");
    }
    for (i = 0; i < 3u * HIST_ETW_RECENT; i++) {
        bool r = hist_etw_recorded(&x->s, HIST_EV_STARTED, 10000 + i, ft(1 + (double)i * 1e-4));
        if (i >= 2u * HIST_ETW_RECENT) found += r ? 1u : 0u; else gone += r ? 0u : 1u;
    }
    CHECK_EQ_INT(found, HIST_ETW_RECENT);
    CHECK_EQ_INT(gone, 2u * HIST_ETW_RECENT);
    teardown(x);
}

/* Around the change: the snapshot wrote a start before the (late) ETW event came; the event
 * makes that row exact instead of adding one. And the other way round. */
static void test_no_double_count_at_change(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110);
    uint32_t st, ex;
    add(a, 4, 0, 0, "System");
    take(x, a);
    on(x, 0);
    start_ev(x, 104, 900, 4, "early.exe"); /* delivered before the snapshot */
    add(b, 4, 0, 0, "System");
    add(b, 900, 4, 104, "early.exe");
    add(b, 901, 4, 108, "late.exe");
    take(x, b); /* late.exe: its event is still in the session's buffers */
    CHECK_EQ_INT(x->ring.events.count, 2); /* early.exe (ETW), late.exe (snapshot) */
    start_ev(x, 108, 901, 4, "late.exe"); /* delivered 3 s later */
    CHECK_EQ_INT(x->ring.events.count, 2);
    CHECK(row(x, 1)->pid == 901u && row(x, 1)->source == HIST_SRC_ETW && row(x, 1)->seen_qpc == qpc(108));
    ask(x, 115, 5, &st, &ex);
    CHECK_EQ_INT(st, 2);
    CHECK_EQ_INT(ex, 0);
    teardown(x);
}

/* The session stops: the next snapshot writes what the session did not record, and only that. */
static void test_source_off(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    add(a, 950, 4, 90, "a.exe");
    add(a, 951, 4, 91, "b.exe");
    take(x, a);
    add(b, 4, 0, 0, "System");
    add(b, 950, 4, 90, "a.exe");
    add(b, 951, 4, 91, "b.exe");
    take(x, b);
    stop_ev(x, 112, 950, 90, 0, "a.exe"); /* recorded by the session (exit-only: start before it) */
    off(x, 112.5);       /* then the session stops */
    add(c, 4, 0, 0, "System");
    take(x, c); /* a.exe and b.exe gone: only b.exe's exit is new */
    CHECK_EQ_INT(x->ring.events.count, 2);
    CHECK(row(x, 0)->pid == 950u && row(x, 0)->source == HIST_SRC_ETW && row(x, 0)->kind == HIST_EV_EXITED);
    CHECK(row(x, 1)->pid == 951u && row(x, 1)->source == HIST_SRC_SNAPSHOT && row(x, 1)->kind == HIST_EV_EXITED);
    teardown(x);
}

/* An exit whose start is no longer among the recent ETW rows gets its own row; `history`
 * still shows one process, with the start from its own row. A duplicate start is ignored. */
static void test_exit_only_and_merge(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100);
    const hq_event *o;
    uint32_t i, st, ex;
    add(a, 4, 0, 0, "System");
    take(x, a);
    on(x, 0);
    start_ev(x, 101, 2000, 4, "long.exe");
    start_ev(x, 101, 2000, 4, "long.exe"); /* the same event twice */
    CHECK_EQ_INT(x->ring.events.count, 1);
    for (i = 0; i < HIST_ETW_RECENT; i++) {
        start_ev(x, 102 + (double)i * 0.001, 3000 + i, 4, "w.exe");
    }
    stop_ev(x, 130, 2000, 101, 0, "long.exe");
    CHECK_EQ_INT(x->ring.events.count, HIST_ETW_RECENT + 2u);
    CHECK(row(x, 0)->exited == 0u); /* the start row is not completed... */
    CHECK(row(x, HIST_ETW_RECENT + 1u)->kind == HIST_EV_EXITED && row(x, HIST_ETW_RECENT + 1u)->pid == 2000u);
    ask(x, 131, 5, &st, &ex);
    CHECK_EQ_INT(st, HIST_ETW_RECENT + 1u);
    CHECK_EQ_INT(ex, 1);
    o = listed(x, 2000);
    CHECK(o != NULL && o->start_seen && o->exited && o->exit_exact && o->parent_pid == 4u);
    teardown(x);
}

/* Issue #39 (owner's E1, 2026-12-04): an exit-only row takes its full name, its parent's pid and
 * the parent's name from the last snapshot when that holds the process (pid and create time);
 * otherwise the stop event's short name stays, the parent unknown, and a 14-character name is
 * possibly cut. */
static const hist_event *last_row(const fixture *x) { return row(x, x->ring.events.count - 1u); }

static void test_exit_only_names(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100);
    const hist_event *e;
    const hq_event *o;
    uint32_t st, ex;
    add(a, 4, 0, 0, "System");
    add(a, 600, 4, 5, "parent.exe");
    add(a, 5000, 600, 10, "verylongprocessname.exe");
    add(a, 5100, 600, 12, "SearchHost.exe");
    add(a, 5200, 600, 14, "reused.exe");
    take(x, a);
    on(x, 0);
    stop_ev(x, 101, 5000, 10, 0, "verylongproces"); /* found: the full name and the parent */
    e = last_row(x);
    CHECK(e->kind == HIST_EV_EXITED && strcmp(e->name, "verylongprocessname.exe") == 0);
    CHECK(e->parent_pid == 600u && strcmp(e->parent_name, "parent.exe") == 0 && !hist_event_name_cut(e));
    stop_ev(x, 102, 5100, 12, 0, "SearchHost.exe"); /* exactly 14 characters, complete in the snapshot */
    e = last_row(x);
    CHECK(strcmp(e->name, "SearchHost.exe") == 0 && e->parent_pid == 600u && !hist_event_name_cut(e));
    stop_ev(x, 103, 5200, 50, 0, "anotherlongnam"); /* the pid reused: another create time, not taken */
    e = last_row(x);
    CHECK(strcmp(e->name, "anotherlongnam") == 0 && e->parent_pid == 0u && e->parent_name[0] == '\0');
    CHECK(hist_event_name_cut(e));
    stop_ev(x, 104, 5300, 20, 0, "tiny.exe");       /* not found, shorter than 14: complete */
    e = last_row(x);
    CHECK(e->parent_pid == 0u && !hist_event_name_cut(e));
    stop_ev(x, 105, 5400, 20, 0, "notinsnapshotx"); /* not found, 14 characters: possibly cut */
    CHECK(hist_event_name_cut(last_row(x)));
    ask(x, 106, 5, &st, &ex);
    CHECK_EQ_INT(ex, 5);
    o = listed(x, 5000);
    CHECK(o != NULL && !o->name_cut && o->parent_pid == 600u && strcmp(o->name, "verylongprocessname.exe") == 0);
    o = listed(x, 5400);
    CHECK(o != NULL && o->name_cut && o->parent_pid == 0u);
    o = listed(x, 5300);
    CHECK(o != NULL && !o->name_cut);
    teardown(x);

    x = setup(); /* no snapshot yet (the service just started): the short name stays */
    on(x, 0);
    stop_ev(x, 10, 77, 5, 0, "nosnapshotyetx");
    CHECK(strcmp(last_row(x)->name, "nosnapshotyetx") == 0 && hist_event_name_cut(last_row(x)));
    teardown(x);
}

/* Issue #29 item 2. Up to a wake, the session checks out (snapshots at 100 and 110); a process
 * starts at 115 and its event is held through the sleep (116 to 160). The first snapshot after
 * the wake (160) would check it, settled and undelivered, and open a loss; instead it is held
 * back once and checked at the next snapshot (170), by which time ETW has delivered it. */
static void sleep_until(fixture *x, double from, double wake)
{
    sys_to(x, from);
    hist_sampler_suspending(&x->s);
    x->sys_t = wake; /* no readings while asleep: the next one is late, a `sleep` gap */
}

static void test_wake_holds_the_cross_check_once(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 160), *d = snap(3, 170);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    sleep_until(x, 116, 160);
    add(c, 4, 0, 0, "System");
    add(c, 900, 4, 115, "held.exe");
    take(x, c); /* the late reading at 160 is the sleep; the check is held back */
    CHECK_EQ_INT(x->ring.gaps.count, 1);
    CHECK(((const hist_gap *)hist_slots_at(&x->ring.gaps, 0))->reason == HIST_GAP_SLEEP);
    CHECK_EQ_INT(x->ring.pev.count, 0);
    CHECK(x->s.wake_deferred == 1u && x->s.pending_n == 1u);
    CHECK(x->s.check_ok_qpc == qpc(110)); /* held back: neither passed nor failed */
    start_ev(x, 115, 900, 4, "held.exe"); /* delivered 0.1 s after that snapshot */
    add(d, 4, 0, 0, "System");
    add(d, 900, 4, 115, "held.exe");
    take(x, d);
    CHECK_EQ_INT(x->ring.pev.count, 0);
    CHECK(x->s.check_ok_qpc == qpc(170) && x->s.wake_deferred == 1u);
    teardown(x);

    /* Not delivered by the next snapshot either: a loss, as before (only one snapshot is held). */
    x = setup();
    a = snap(0, 100); b = snap(1, 110); c = snap(2, 160); d = snap(3, 170);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    sleep_until(x, 116, 160);
    add(c, 4, 0, 0, "System");
    add(c, 900, 4, 115, "held.exe");
    take(x, c);
    add(d, 4, 0, 0, "System");
    add(d, 900, 4, 115, "held.exe");
    take(x, d);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    CHECK(period(x, 0)->why == HIST_LOSS_SNAPSHOT && period(x, 0)->count == 1u);
    CHECK(x->s.miss.pid == 900u);
    teardown(x);

    /* The session delivered an event after the wake and before the snapshot: no hold, the check
     * runs and finds the missing start at once. */
    x = setup();
    a = snap(0, 100); b = snap(1, 110); c = snap(2, 160);
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    sleep_until(x, 116, 159);
    sys_to(x, 159);
    start_ev(x, 159.5, 950, 4, "fresh.exe");
    add(c, 4, 0, 0, "System");
    add(c, 900, 4, 115, "held.exe");
    add(c, 950, 4, 159.5, "fresh.exe");
    take(x, c);
    CHECK(x->s.wake_deferred == 0u);
    CHECK_EQ_INT(x->ring.pev.count, 1);
    teardown(x);
}

/* Issue #29 item 4: the stop of a process delivered before its start (per-processor buffers,
 * Learn: events from different processors "may appear out of order"). v0.7.0 kept the exit-only
 * row and dropped the start as a duplicate, so the cross-check found no start: a loss. Now the
 * start completes the row: one row, exact start and exit, no loss, counted for the log. */
static void test_stop_before_start(void)
{
    fixture *x = setup();
    fake_snap *a = snap(0, 100), *b = snap(1, 110), *c = snap(2, 120), *d = snap(3, 130);
    const hq_event *o;
    uint32_t st, ex;
    on(x, 0);
    add(a, 4, 0, 0, "System");
    take(x, a);
    add(b, 4, 0, 0, "System");
    take(x, b);
    add(c, 4, 0, 0, "System");
    add(c, 960, 4, 118, "flip.exe"); /* 2 s old: held for the next check */
    take(x, c);
    stop_ev(x, 121, 960, 118, 3, "flip.exe");   /* the stop first */
    start_ev(x, 118, 960, 4, "flip.exe");       /* then its start */
    CHECK_EQ_INT(x->ring.events.count, 1);
    CHECK(row(x, 0)->kind == HIST_EV_STARTED && row(x, 0)->exited == 1u && row(x, 0)->exit_code == 3u);
    CHECK(row(x, 0)->seen_wall_100ns == ft(118) && row(x, 0)->gone_wall_100ns == ft(121));
    CHECK(strcmp(row(x, 0)->parent_name, "System") == 0);
    CHECK(x->s.reorder.count == 1u && x->s.reorder.pid == 960u && strcmp(x->s.reorder.name, "flip.exe") == 0);
    CHECK(hist_etw_recorded(&x->s, HIST_EV_STARTED, 960, ft(118)));
    add(d, 4, 0, 0, "System");
    take(x, d);
    CHECK_EQ_INT(x->ring.pev.count, 0);
    ask(x, 131, 5, &st, &ex);
    CHECK_EQ_INT(st, 1);
    CHECK_EQ_INT(ex, 1);
    o = listed(x, 960);
    CHECK(o != NULL && o->start_exact && o->exit_exact && o->has_exit_code && o->exit_code == 3u && o->seen_samples == 0);
    start_ev(x, 118, 960, 4, "flip.exe"); /* the same start again: nothing more */
    CHECK(x->s.reorder.count == 1u && x->ring.events.count == 1u);
    teardown(x);
}

/* The ring wraps: a recent entry whose row was overwritten is not trusted. */
static void test_ring_wrap(void)
{
    fixture *x = setup();
    uint32_t i;
    on(x, 0);
    start_ev(x, 1, 10, 4, "first.exe");
    for (i = 0; i < HIST_EVENT_CAP; i++) { /* pushes first.exe's row out */
        stop_ev(x, 2, 100000 + i, 0.5, 0, "old.exe");
    }
    CHECK(x->ring.events.overwritten == 1u);
    stop_ev(x, 3, 10, 1, 0, "first.exe");
    CHECK(((const hist_event *)hist_slots_last(&x->ring.events))->pid == 10u);
    CHECK(((const hist_event *)hist_slots_last(&x->ring.events))->kind == HIST_EV_EXITED);
    teardown(x);
}

int main(void)
{
    test_one_row_per_process();
    test_parent_from_recent_rows();
    test_covered_and_cross_check();
    test_young_start_checked_later();
    test_miss_named_then_arrived();
    test_cross_check_record_and_back_dating();
    test_loss_period_and_recovery();
    test_state_periods();
    test_unread_versions();
    test_index_reuse();
    test_no_double_count_at_change();
    test_source_off();
    test_exit_only_and_merge();
    test_exit_only_names();
    test_ring_wrap();
    test_wake_holds_the_cross_check_once();
    test_stop_before_start();
    return CHECK_DONE();
}
