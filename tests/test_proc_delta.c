/*
 * test_proc_delta.c - the pure delta/rate functions, fed with hand-made ("synthetic")
 * snapshots. No Windows calls: these situations are rare or racy on a real machine, so we
 * build them exactly instead of hoping they happen.
 */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "support/check.h"

#define FREQ 10000000u          /* a 10 MHz QPC, the usual value on Windows 10/11 */
#define SECOND 10000000u        /* one second in 100-ns ticks */
#define T0 133000000000000000ull /* some wall-clock time (FILETIME) for the first snapshot */

#define MAX_P 16
#define MAX_T 64

/* A snapshot with fixed-size storage, so tests need no allocation. */
typedef struct fake_snap {
    proc_snapshot s;
    proc_entry procs[MAX_P];
    proc_thread threads[MAX_T];
} fake_snap;

static void snap_init(fake_snap *f, uint64_t qpc, uint64_t system_time)
{
    memset(f, 0, sizeof *f);
    f->s.qpc = qpc;
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = system_time;
    f->s.logical_processors = 24;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
}

/* Add a process; returns it so the test can adjust fields. */
static proc_entry *add_proc(fake_snap *f, uint32_t pid, uint64_t created, uint64_t cpu_100ns)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    p->pid = pid;
    p->create_time_100ns = created;
    p->user_100ns = cpu_100ns;
    p->first_thread = f->s.thread_count;
    (void)snprintf(p->name, sizeof p->name, "p%u.exe", (unsigned)pid);
    return p;
}

/* Add a thread to the most recently added process. */
static proc_thread *add_thread(fake_snap *f, uint32_t tid, uint64_t created, uint64_t cpu_100ns,
                               uint32_t switches)
{
    proc_entry *p = &f->procs[f->s.proc_count - 1];
    proc_thread *t = &f->threads[f->s.thread_count++];
    t->tid = tid;
    t->create_time_100ns = created;
    t->user_100ns = cpu_100ns;
    t->context_switches = switches;
    p->thread_count++;
    return t;
}

static const proc_rate *rate_for(const proc_delta *d, uint32_t pid)
{
    size_t i;
    for (i = 0; i < d->rate_count; i++) {
        if (d->rates[i].proc->pid == pid) {
            return &d->rates[i];
        }
    }
    return NULL;
}

static bool near(double a, double b) { return fabs(a - b) < 1e-6; }

/* One thread saturating one core for exactly two seconds on a 24-thread machine. */
static void test_spinner_shape(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 1000u, T0);
    add_proc(&a, 500, T0 - SECOND, 7u * SECOND);
    add_thread(&a, 501, T0 - SECOND, 7u * SECOND, 10);
    add_thread(&a, 502, T0 - SECOND, 0, 5);

    snap_init(&b, 1000u + 2u * FREQ, T0 + 2u * SECOND);
    add_proc(&b, 500, T0 - SECOND, 9u * SECOND);
    add_thread(&b, 501, T0 - SECOND, 9u * SECOND, 12);
    add_thread(&b, 502, T0 - SECOND, 0, 9);

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(d.rates_valid);
    CHECK(d.window_100ns == 2u * SECOND);
    r = rate_for(&d, 500);
    CHECK(r != NULL && r->status == PROC_STEADY);
    CHECK(r != NULL && near(r->cpu_pct_of_one_core, 100.0));
    CHECK(r != NULL && near(r->cpu_pct_total, 100.0 / 24.0));
    CHECK(r != NULL && near(r->hottest_thread_pct, 100.0) && r->hottest_tid == 501 && r->has_hottest);
    CHECK(r != NULL && r->context_switches == 6 && near(r->context_switches_per_s, 3.0));
    CHECK(d.exited_count == 0 && d.started_count == 0 && d.pid_reused_count == 0);
    arena_free(&ar);
}

/* Both snapshots in the same QPC tick: no rates, no division by zero, counts still right. */
static void test_zero_length_window(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 5000u, T0);
    add_proc(&a, 500, T0 - SECOND, SECOND);
    add_thread(&a, 501, T0 - SECOND, SECOND, 1);
    snap_init(&b, 5000u, T0);
    add_proc(&b, 500, T0 - SECOND, SECOND + 10u);
    add_thread(&b, 501, T0 - SECOND, SECOND + 10u, 2);

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(!d.rates_valid);
    CHECK(d.window_100ns == 0);
    r = rate_for(&d, 500);
    CHECK(r != NULL && r->cpu_100ns == 10u);              /* the raw delta is still known */
    CHECK(r != NULL && r->cpu_pct_of_one_core == 0.0 && r->cpu_pct_total == 0.0);
    CHECK(r != NULL && r->hottest_thread_pct == 0.0 && r->context_switches_per_s == 0.0);
    CHECK(r != NULL && r->io_read_bytes_per_s == 0.0 && r->io_write_bytes_per_s == 0.0); /* not NaN or inf */

    /* The second snapshot older than the first (caller bug): same treatment. */
    b.s.qpc = 4000u;
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(!d.rates_valid && d.window_100ns == 0);
    arena_free(&ar);
}

/*
 * PID 100 exits and Windows hands the same PID to a new process within the window. The new
 * process has far less CPU time than the old one; comparing them by pid alone would give a
 * negative (or, unsigned, enormous) delta.
 */
static void test_pid_reuse(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 0, T0);
    add_proc(&a, 100, T0 - 3600u * (uint64_t)SECOND, 500u * SECOND); /* old, busy process */
    add_thread(&a, 104, T0 - 3600u * (uint64_t)SECOND, 500u * SECOND, 1000);

    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 100, T0 + SECOND / 2u, SECOND / 4u); /* new process, same pid */
    add_thread(&b, 104, T0 + SECOND / 2u, SECOND / 4u, 3); /* and even the same tid */

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    r = rate_for(&d, 100);
    CHECK(r != NULL && r->status == PROC_STARTED);
    CHECK(r != NULL && r->cpu_100ns == SECOND / 4u);      /* its own lifetime, not a diff */
    CHECK(r != NULL && near(r->cpu_pct_of_one_core, 25.0));
    CHECK(r != NULL && r->context_switches == 3);
    CHECK(r != NULL && !r->counters_went_backwards);
    CHECK(d.exited_count == 1 && d.exited[0]->create_time_100ns == T0 - 3600u * (uint64_t)SECOND);
    CHECK(d.pid_reused_count == 1);
    CHECK(d.started_count == 1);
    arena_free(&ar);
}

/* A process starts during the window; another exits during it. */
static void test_start_and_exit_mid_window(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 0, T0);
    add_proc(&a, 4, 0, 100u * SECOND);                      /* System, steady */
    add_proc(&a, 300, T0 - SECOND, SECOND);                 /* will exit */
    add_thread(&a, 301, T0 - SECOND, SECOND, 1);

    snap_init(&b, 3u * FREQ, T0 + 3u * SECOND);
    add_proc(&b, 4, 0, 100u * SECOND + SECOND);
    add_proc(&b, 200, T0 + SECOND, 3u * SECOND / 2u);       /* started 1 s in */
    add_thread(&b, 201, T0 + SECOND, SECOND, 4);
    add_thread(&b, 202, T0 + 2u * SECOND, SECOND / 2u, 2);

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(d.rate_count == 2);
    r = rate_for(&d, 200);
    CHECK(r != NULL && r->status == PROC_STARTED);
    /* 1.5 s of CPU over a 3 s window = 50% of one core; never more than the window allows */
    CHECK(r != NULL && near(r->cpu_pct_of_one_core, 50.0));
    CHECK(r != NULL && r->hottest_tid == 201 && near(r->hottest_thread_pct, 100.0 / 3.0));
    CHECK(r != NULL && r->context_switches == 6);
    r = rate_for(&d, 4);
    CHECK(r != NULL && r->status == PROC_STEADY && near(r->cpu_pct_of_one_core, 100.0 / 3.0));
    CHECK(d.exited_count == 1 && d.exited[0]->pid == 300);
    CHECK(d.pid_reused_count == 0);
    CHECK(rate_for(&d, 300) == NULL);
    arena_free(&ar);
}

/* Missing from the first snapshot but older than it: rates must stay unknown (0). */
static void test_no_baseline(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 0, T0);
    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 400, T0 - 10u * SECOND, 9u * SECOND);
    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    r = rate_for(&d, 400);
    CHECK(r != NULL && r->status == PROC_NO_BASELINE);
    CHECK(r != NULL && r->cpu_100ns == 0 && r->cpu_pct_of_one_core == 0.0);
    CHECK(d.no_baseline_count == 1 && d.started_count == 0);
    arena_free(&ar);
}

/* Inside a steady process: a thread id reused, a thread that exited, a counter that wrapped. */
static void test_threads(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 0, T0);
    add_proc(&a, 50, T0 - SECOND, 10u * SECOND);
    add_thread(&a, 7, T0 - SECOND, 9u * SECOND, 0xFFFFFFF0u);  /* tid 7, will exit */
    add_thread(&a, 8, T0 - SECOND, SECOND, 0xFFFFFFF0u);

    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 50, T0 - SECOND, 10u * SECOND + SECOND);
    add_thread(&b, 7, T0 + SECOND / 2u, SECOND / 2u, 1);       /* new thread reusing tid 7 */
    add_thread(&b, 8, T0 - SECOND, SECOND + SECOND / 2u, 0x10u); /* counter wrapped */
    add_thread(&b, 9, T0 - 5u * SECOND, 4u * SECOND, 7);         /* old, but unseen: skipped */

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    r = rate_for(&d, 50);
    CHECK(r != NULL && r->status == PROC_STEADY);
    CHECK(r != NULL && near(r->cpu_pct_of_one_core, 100.0));      /* process totals */
    CHECK(r != NULL && near(r->hottest_thread_pct, 50.0));        /* not 400% from tid 9 */
    CHECK(r != NULL && r->context_switches == 1u + 0x20u);         /* wrap handled */
    CHECK(r != NULL && r->threads_no_baseline == 1);              /* tid 9 */
    CHECK(r != NULL && !r->counters_went_backwards);
    arena_free(&ar);
}

/* The same scenario as test_threads, thread by thread (proc_thread_rates). */
static void test_thread_rates(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    thread_rate *tr = NULL;
    size_t n = 0;

    snap_init(&a, 0, T0);
    add_proc(&a, 50, T0 - SECOND, 10u * SECOND);
    add_thread(&a, 7, T0 - SECOND, 9u * SECOND, 0xFFFFFFF0u);
    add_thread(&a, 8, T0 - SECOND, SECOND, 0xFFFFFFF0u);
    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 50, T0 - SECOND, 10u * SECOND + SECOND);
    add_thread(&b, 7, T0 + SECOND / 2u, SECOND / 2u, 1);
    add_thread(&b, 8, T0 - SECOND, SECOND + SECOND / 2u, 0x10u);
    add_thread(&b, 9, T0 - 5u * SECOND, 4u * SECOND, 7);

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(proc_thread_rates(&a.s, &b.s, &d, rate_for(&d, 50), &ar, &tr, &n) == WP_OK);
    CHECK(n == 3);
    if (n == 3) {
        CHECK(tr[0].thread->tid == 7 && tr[0].known && tr[0].started);    /* new tid 7: whole life */
        CHECK(near(tr[0].cpu_pct_of_one_core, 50.0) && near(tr[0].ctx_switches_per_s, 1.0));
        CHECK(tr[1].thread->tid == 8 && tr[1].known && !tr[1].started);
        CHECK(near(tr[1].cpu_pct_of_one_core, 50.0) && near(tr[1].ctx_switches_per_s, 32.0)); /* wrap */
        CHECK(tr[2].thread->tid == 9 && !tr[2].known);                    /* old but unseen */
    }
    arena_free(&ar);

    /* a zero-length window: nothing is known */
    snap_init(&b, 0, T0 + SECOND);
    add_proc(&b, 50, T0 - SECOND, 10u * SECOND);
    add_thread(&b, 8, T0 - SECOND, SECOND, 0xFFFFFFF0u);
    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    CHECK(proc_thread_rates(&a.s, &b.s, &d, rate_for(&d, 50), &ar, &tr, &n) == WP_OK);
    CHECK(n == 1 && !tr[0].known);
    arena_free(&ar);
}

/*
 * Regression (owner's first real run, 2026-11-26): the Idle process has one thread per
 * processor, all with tid 0 and create time 0. Matching them by identity paired the wrong
 * threads, giving hottest_thread_pct 369850 and 3.4e10 context switches per second. Shared
 * identities must be left out, not guessed.
 */
static void test_shared_thread_identity(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;
    uint32_t i;

    snap_init(&a, 0, T0);
    add_proc(&a, 0, 0, 100u * SECOND);
    for (i = 0; i < 4; i++) {                 /* busy idle threads, small counters first */
        add_thread(&a, 0, 0, (i + 1u) * 10u * SECOND, i * 1000u);
    }
    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 0, 0, 100u * SECOND + 3u * SECOND);
    for (i = 0; i < 4; i++) {                 /* same threads, listed in reverse order */
        add_thread(&b, 0, 0, (4u - i) * 10u * SECOND + SECOND, (3u - i) * 1000u + 5u);
    }

    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    r = rate_for(&d, 0);
    CHECK(r != NULL && r->status == PROC_STEADY);
    CHECK(r != NULL && near(r->cpu_pct_of_one_core, 300.0));  /* process totals still right */
    CHECK(r != NULL && !r->has_hottest && r->hottest_thread_pct == 0.0);
    CHECK(r != NULL && r->context_switches == 0 && r->context_switches_per_s == 0.0);
    CHECK(r != NULL && r->threads_no_baseline == 4);
    CHECK(r != NULL && !r->counters_went_backwards);
    arena_free(&ar);
}

/* Same identity, smaller counter: impossible in theory, so flag it and use 0. */
static void test_counter_backwards(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;
    const proc_rate *r;

    snap_init(&a, 0, T0);
    add_proc(&a, 60, T0 - SECOND, 5u * SECOND);
    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 60, T0 - SECOND, 4u * SECOND);
    arena_init(&ar, 1u << 20);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_OK);
    r = rate_for(&d, 60);
    CHECK(r != NULL && r->counters_went_backwards && r->cpu_100ns == 0);
    CHECK(r != NULL && !r->has_hottest);
    arena_free(&ar);
}

/* Unsorted input is sorted, mismatched snapshots are refused, conversions do not overflow. */
static void test_sort_and_guards(void)
{
    fake_snap a, b;
    arena ar;
    proc_delta d;

    snap_init(&a, 0, T0);
    add_proc(&a, 900, T0 - SECOND, 0);
    add_thread(&a, 3, T0 - SECOND, 0, 0);
    add_thread(&a, 1, T0 - SECOND, 0, 0);
    add_proc(&a, 20, T0 - SECOND, 0);
    proc_snapshot_sort(&a.s);
    CHECK(a.s.procs[0].pid == 20 && a.s.procs[1].pid == 900);
    CHECK(a.threads[a.s.procs[1].first_thread].tid == 1);

    arena_init(&ar, 1u << 20);
    snap_init(&b, FREQ, T0 + SECOND);
    b.s.qpc_frequency = FREQ * 2u;
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_ERR_INVALID);
    b.s.qpc_frequency = FREQ;
    b.s.logical_processors = 0;
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_ERR_INVALID);
    arena_free(&ar);

    CHECK(proc_qpc_to_100ns(3u * FREQ + FREQ / 2u, FREQ) == 35000000u);
    /* 10 years of uptime on a 3 GHz counter: ticks * 10^7 would overflow 64 bits */
    CHECK(proc_qpc_to_100ns(3000000000ull * 315360000ull, 3000000000ull) ==
          315360000ull * SECOND);
    CHECK(proc_qpc_to_100ns(123, 0) == 0);

    /* An arena too small for the result is reported, not a crash. */
    snap_init(&b, FREQ, T0 + SECOND);
    add_proc(&b, 20, T0 - SECOND, 0);
    arena_init(&ar, 16);
    CHECK(proc_delta_compute(&a.s, &b.s, &ar, &d) == WP_ERR_NOMEM);
    arena_free(&ar);
}

/* Suspended: every thread waiting with reason Suspended (5) or WrSuspended (12). */
static void test_suspended(void)
{
    fake_snap f;
    proc_thread *t;
    snap_init(&f, 0, T0);

    (void)add_proc(&f, 10, T0 - SECOND, 0);           /* all threads suspended */
    t = add_thread(&f, 11, T0 - SECOND, 0, 0); t->state = PROC_THREAD_WAITING; t->wait_reason = PROC_WAIT_SUSPENDED;
    t = add_thread(&f, 12, T0 - SECOND, 0, 0); t->state = PROC_THREAD_WAITING; t->wait_reason = PROC_WAIT_WR_SUSPENDED;

    (void)add_proc(&f, 20, T0 - SECOND, 0);           /* one thread still running */
    t = add_thread(&f, 21, T0 - SECOND, 0, 0); t->state = PROC_THREAD_WAITING; t->wait_reason = PROC_WAIT_SUSPENDED;
    t = add_thread(&f, 22, T0 - SECOND, 0, 0); t->state = 2u; /* Running */

    (void)add_proc(&f, 30, T0 - SECOND, 0);           /* waiting, but for something else */
    t = add_thread(&f, 31, T0 - SECOND, 0, 0); t->state = PROC_THREAD_WAITING; t->wait_reason = 6u; /* UserRequest */

    (void)add_proc(&f, 40, T0 - SECOND, 0);           /* wait reason 5 but not waiting */
    t = add_thread(&f, 41, T0 - SECOND, 0, 0); t->state = 1u; t->wait_reason = PROC_WAIT_SUSPENDED;

    (void)add_proc(&f, 50, T0 - SECOND, 0);           /* no threads at all */

    CHECK(proc_is_suspended(&f.s, &f.procs[0]));
    CHECK(!proc_is_suspended(&f.s, &f.procs[1]));
    CHECK(!proc_is_suspended(&f.s, &f.procs[2]));
    CHECK(!proc_is_suspended(&f.s, &f.procs[3]));
    CHECK(!proc_is_suspended(&f.s, &f.procs[4]));
}

int main(void)
{
    test_spinner_shape();
    test_zero_length_window();
    test_pid_reuse();
    test_start_and_exit_mid_window();
    test_no_baseline();
    test_threads();
    test_shared_thread_identity();
    test_counter_backwards();
    test_sort_and_guards();
    test_suspended();
    test_thread_rates();
    return CHECK_DONE();
}
