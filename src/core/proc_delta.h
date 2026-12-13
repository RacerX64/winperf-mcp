/*
 * proc_delta.h - turn two process snapshots into per-process rates over the window.
 *
 * Pure functions: no Windows calls, no clock reads, no global state. Everything they need
 * is in the two snapshots, which is what lets tests/test_proc_delta.c check them with
 * hand-made snapshots (PID reuse, processes starting and exiting mid-window, a zero-length
 * window) that would be hard to produce on purpose on a real machine.
 *
 * Identity rule: a process is (pid, create time), a thread is (tid, create time). Windows
 * reuses ids as soon as they are free, so a pid alone can name two different processes in
 * the two snapshots. Comparing their counters would produce nonsense ("bogus deltas").
 */
#ifndef WP_CORE_PROC_DELTA_H
#define WP_CORE_PROC_DELTA_H

#include <stdbool.h>

#include "core/proc_snapshot.h"

#define TICKS_PER_SECOND 10000000u /* 100-ns ticks in one second */

typedef enum proc_window_status {
    PROC_STEADY,      /* present in both snapshots: rates are a plain difference */
    PROC_STARTED,     /* created after the first snapshot: its whole lifetime is in the window */
    PROC_NO_BASELINE  /* missing from the first snapshot but older than it: rates unknown */
} proc_window_status;

/* Rates for one process of the second snapshot. Percentages are 0 when !rates_valid. */
typedef struct proc_rate {
    const proc_entry *proc;       /* points into the second snapshot */
    proc_window_status status;
    bool counters_went_backwards; /* a counter decreased; that delta was taken as 0 */

    uint64_t cpu_100ns;           /* CPU time (user + kernel) used during the window */
    double cpu_pct_of_one_core;   /* 100 = one logical processor fully busy */
    double cpu_pct_total;         /* share of all logical processors, 0-100 */
    double hottest_thread_pct;    /* busiest thread, as a share of one logical processor */
    uint32_t hottest_tid;         /* meaningful only if hottest_thread_pct came from a thread */
    bool has_hottest;             /* false if no thread had a baseline */
    uint32_t threads_no_baseline; /* threads left out of hottest/context switches: their
                                   * identity was shared (Idle process) or unseen before */

    uint64_t context_switches;    /* summed over threads that have a baseline */
    double context_switches_per_s;
    double io_read_bytes_per_s;
    double io_write_bytes_per_s;
} proc_rate;

typedef struct proc_delta {
    uint64_t window_100ns;        /* measured with QueryPerformanceCounter */
    bool rates_valid;             /* false when the window has zero (or negative) length */
    uint32_t logical_processors;

    proc_rate *rates;             /* one per process in the second snapshot, same order */
    size_t rate_count;

    const proc_entry **exited;    /* processes of the first snapshot that are gone */
    size_t exited_count;

    size_t started_count;         /* PROC_STARTED entries in `rates` */
    size_t no_baseline_count;     /* PROC_NO_BASELINE entries in `rates` */
    size_t pid_reused_count;      /* pids that exited and were reused within the window */
} proc_delta;

/* One thread's rates over the window (proc_thread_rates). */
typedef struct thread_rate {
    const proc_thread *thread;    /* in the second snapshot */
    bool known;                   /* matched (or started in the window) and the window is valid */
    bool started;                 /* created during the window: its whole lifetime counted */
    double cpu_pct_of_one_core;
    double ctx_switches_per_s;
} thread_rate;

/*
 * Per-thread rates for the process of `r` (a rate from proc_delta_compute on the same two
 * snapshots), one entry per thread of the second snapshot, in its order. Threads are matched
 * by tid + create time exactly as for the process figures: a shared identity, or a thread
 * older than the first snapshot but missing from it, is not `known`.
 */
wp_status proc_thread_rates(const proc_snapshot *before, const proc_snapshot *after,
                            const proc_delta *d, const proc_rate *r, arena *a,
                            thread_rate **out, size_t *count);

/* Thread states and wait reasons (COLLECTOR_NOTES section 8). */
#define PROC_THREAD_WAITING 5u     /* KTHREAD_STATE Waiting; .NET ThreadState.Wait = 5 */
#define PROC_WAIT_SUSPENDED 5u     /* KWAIT_REASON Suspended; .NET ThreadWaitReason.Suspended = 5 */
#define PROC_WAIT_WR_SUSPENDED 12u /* KWAIT_REASON WrSuspended (public kernel symbols) */

/*
 * True when the process has at least one thread and every thread is waiting because it
 * is suspended (wait reason Suspended or WrSuspended). `p` must belong to `s`.
 */
bool proc_is_suspended(const proc_snapshot *s, const proc_entry *p);

/*
 * Sort a snapshot's processes by (pid, create time) and each process's threads by
 * (tid, create time), which proc_delta_compute relies on. Snapshot code calls it after
 * reading from Windows; tests call it after building a snapshot by hand.
 */
void proc_snapshot_sort(proc_snapshot *s);

/* Convert QueryPerformanceCounter ticks to 100-ns ticks without overflowing. */
uint64_t proc_qpc_to_100ns(uint64_t qpc_ticks, uint64_t qpc_frequency);

/*
 * Compare `before` and `after` (both sorted). Memory for the result comes from `a`.
 * Returns WP_ERR_INVALID if the snapshots use different QPC frequencies or processor
 * counts, WP_ERR_NOMEM if the arena is full.
 */
wp_status proc_delta_compute(const proc_snapshot *before, const proc_snapshot *after,
                             arena *a, proc_delta *out);

#endif
