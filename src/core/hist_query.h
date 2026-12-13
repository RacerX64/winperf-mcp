/*
 * hist_query.h - what the `history` tool reads from the ring (design 9). Pure: the ring and
 * "now" (a QPC value) go in; buckets, gaps and events come out, all in QPC time, which the
 * tool turns into UTC (now's wall clock minus the age). No interpolation, ever: a bucket
 * without readings has samples 0, and a gap says why.
 *
 * Process figures come from snapshots 10-30 s apart (decisions B1, B2). In a bucket, a
 * process's average is over the snapshots in which it was in the top list
 * (`samples_in_top` says how many); below fifth place its figure is not kept.
 */
#ifndef WP_CORE_HIST_QUERY_H
#define WP_CORE_HIST_QUERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/hist_ring.h"
#include "core/status.h"

#define HQ_MAX_BUCKETS 20u
#define HQ_MAX_TOP 5u
#define HQ_MAX_EVENTS 30u  /* the newest 30; counts in the buckets cover all (owner, 2026-11-29) */
#define HQ_MAX_GAPS 32u
#define HQ_MAX_PERIODS 8u  /* process-event periods listed (owner, 2026-12-02, P1-3); then "more" */
#define HQ_MAX_RUNS 8u     /* runs listed, largest first; the rest counted (owner, 2026-12-03, A1) */
#define HQ_RUN_MIN 3u      /* a run is at least this many processes */
#define HQ_RUN_LIFE_100NS (10ull * 10000000ull) /* each lived at most 10 s */
#define HQ_RUN_CODES 3u    /* exit codes listed per run, most common first; the rest counted */

typedef enum hist_metric { HQ_CPU = 0, HQ_IO, HQ_MEMORY, HQ_PROCESSES } hist_metric;

typedef struct hq_top {
    uint32_t pid;
    uint64_t create_100ns;
    char name[HIST_NAME_MAX];
    double a_sum, a_max;        /* cpu: % of one core; io: read bytes/s */
    double b_sum;               /* io: write bytes/s */
    uint32_t samples;           /* snapshots in which it was in the top list */
} hq_top;

typedef struct hq_bucket {
    uint64_t start_qpc, end_qpc;
    uint32_t samples;           /* system readings with rates */
    double cpu_sum, cpu_max, kernel_sum;
    uint32_t mem_samples;       /* system readings (memory needs no baseline) */
    uint64_t available_min;
    double available_sum;
    uint64_t commit_max, commit_limit;
    uint32_t process_samples;   /* process snapshots with rates */
    uint32_t interval_max_s;    /* the longest process interval among them */
    uint32_t starts;            /* metric=processes: every start seen in this bucket, listed or not */
    uint32_t exits;             /* ... and every exit, counted at the first snapshot without it */
    bool counts_exact;          /* metric=processes: starts and exits are exact here (P3-3):
                                 * no non-ETW period overlaps the bucket, it ends no later than
                                 * complete_through (or, with that null, the last passing
                                 * cross-check), and it lies after the service's start and
                                 * within the events' reach */
    hq_top top[HQ_MAX_TOP];
    uint8_t top_count;
} hq_bucket;

typedef struct hq_gap {
    uint64_t from_qpc, to_qpc;
    uint8_t reason;             /* hist_gap_reason */
} hq_gap;

typedef struct hq_event {
    uint32_t pid, parent_pid;   /* parent_pid 0: not known (reported as null) */
    uint64_t create_100ns;      /* exact start time, known for every event */
    char name[HIST_NAME_MAX];
    char parent_name[HIST_NAME_MAX];
    bool name_cut;              /* the name may be the kernel's 14-character short form (Issue #39) */
    bool start_seen;            /* the ring has its start (between two snapshots, or exact) */
    bool start_exact;           /* the start came from the process-event session (Phase 7) */
    bool exited;
    bool exit_exact;            /* ... and so did the exit: after == before, the exit time */
    bool has_exit_code;
    uint32_t exit_code;
    uint64_t exited_after_qpc;  /* the last snapshot with it (ETW: the exit time) */
    uint64_t exited_before_qpc; /* the first without it (ETW: the exit time) */
    uint64_t exit_100ns;        /* exit_exact: ExitTime from the event (FILETIME, UTC); 0 if absent */
    int32_t seen_samples;       /* snapshots it was in; -1 when its start is not in the ring */
} hq_event;

/* One process-event period overlapping the period asked about (hist_pev_period, on the query's
 * axis). */
typedef struct hq_period {
    uint64_t from_qpc, to_qpc;  /* to_qpc is axis_now_qpc while open */
    bool open;
    uint8_t kind;               /* hist_pev_kind */
    uint8_t why;                /* LOSS: HIST_LOSS_* bits */
    uint32_t error;             /* FAILED: the Windows error */
    uint32_t count;             /* LOSS: lost at least */
    uint8_t unread, unread_start_version, unread_stop_version;
} hq_period;

/* A run (owner, 2026-12-03, A1; schema 5): at least HQ_RUN_MIN processes in the listing period
 * with the same name and the same parent name, each with an exact start and exit from the
 * process-event session and a life of at most 10 s. It is listed once, in place of its members.
 * Never built from snapshot times. */
typedef struct hq_code_count {
    uint32_t code, count;
} hq_code_count;

typedef struct hq_run {
    const char *name;           /* into the ring: valid while the ring is not written (D18) */
    const char *parent_name;    /* "" when the parent was not named */
    uint32_t parent_pid;        /* the parent's pid when every member had the same one */
    uint32_t parent_pids;       /* distinct parent pids */
    uint32_t count;
    uint64_t first_100ns, last_100ns;  /* the first and the last start (FILETIME) */
    double every_s_median;      /* the median time between one start and the next */
    double life_ms_min, life_ms_median, life_ms_max;
    hq_code_count codes[HQ_RUN_CODES];
    uint8_t code_count;
    uint32_t codes_more;        /* members whose exit code is not among `codes` */
    uint32_t nonzero;           /* members that exited with a code other than 0 (owner, 2026-12-03) */
} hq_run;

/* Where the period's starts and exits came from (P1-3). */
typedef enum hq_source { HQ_SRC_ETW = 0, HQ_SRC_SNAPSHOTS, HQ_SRC_MIXED } hq_source;

typedef struct hist_query {
    /* in */
    hist_metric metric;
    uint32_t minutes_back;      /* 1-60 (the tool clamps) */
    uint32_t buckets;           /* 1-20 */
    uint32_t top_n;             /* 1-5 */
    uint64_t now_qpc;
    /* in, metric=processes (P3-3): raw QPC values, 0 = none */
    uint64_t complete_through_qpc; /* now minus 5 s while the session is live (procev_live.h) */
    uint64_t last_check_qpc;       /* the last passing snapshot cross-check */
    /* in, metric=processes (owner, 2026-12-03): list only processes with this stored name
     * (core/hist_name.h, A-Z folded); "" = all. The buckets still count every process. */
    char name[HIST_NAME_MAX];
    /* in, metric=processes (schema 5): */
    bool coalesce;              /* group runs (A1); false lists every process */
    /* in, metric=processes (Phase 10 item 3, owner's H1 (a), 2026-12-04): the caller's limits;
     * 0 = the most (HQ_MAX_EVENTS, HQ_MAX_RUNS). Rows and runs together stay at most HQ_MAX_EVENTS
     * entries; only that cap is a server cut (out: events_server_cut). */
    size_t max_rows;
    size_t max_runs;
    uint64_t list_until_qpc;    /* list events up to here (raw QPC; 0 = now_qpc). The tool sets
                                 * now_qpc to complete_through while it is given (B1), so the
                                 * buckets end there and every one can be exact; events after it
                                 * are still listed, and counted in after_complete_through. */
    /* out */
    /* Every QPC value out of the query (buckets, gaps, events, oldest/newest) is on an axis
     * shifted by shift_qpc, so that the period's start is never below 0: QPC starts at 0 at
     * boot, and a period that reaches back before the boot (minutes_back 10, five minutes
     * after a restart) keeps its asked length; the part before the service's first reading,
     * boot included, is one service_started gap. shift_qpc is 0 unless the period reaches
     * back before the boot. axis_now_qpc = now_qpc + shift_qpc. (2026-11-30: the first
     * version cut the period at the boot: 5.9 minutes of 35.3 s buckets for minutes_back 10.) */
    uint64_t shift_qpc;
    uint64_t axis_now_qpc;
    uint64_t period_start_qpc;
    uint64_t bucket_qpc;        /* each bucket's length */
    hq_bucket bucket[HQ_MAX_BUCKETS];
    hq_gap gaps[HQ_MAX_GAPS];
    size_t gap_count;
    bool gaps_cut;
    hq_event events[HQ_MAX_EVENTS];
    size_t event_count;
    size_t events_in_period;    /* processes with a start or an exit in the listing period and not
                                 * in a run, before the cap; the list keeps the newest by latest
                                 * activity, HQ_MAX_EVENTS less the runs listed */
    size_t matched;             /* every process that matched `name` (listed, cut, or in a run) */
    hq_run runs[HQ_MAX_RUNS];   /* the largest runs, by count (schema 5) */
    size_t run_count;
    size_t runs_total;
    size_t runs_omitted_processes; /* processes in the runs not listed (past max_runs) */
    bool events_server_cut;     /* rows left out by the 30-entry cap, not by max_rows (H2) */
    uint32_t after_starts, after_exits; /* starts and exits after the buckets' end, up to
                                 * list_until (B1: after complete_through) */
    double coverage_pct;        /* share of the period with system readings that have rates */
    uint32_t interval_max_s;    /* the longest process interval in the period; 0 if none */
    bool has_rows;
    uint64_t oldest_qpc, newest_qpc; /* the ring's oldest and newest system readings */
    /* out, metric=processes (hist_query_pev.c) */
    uint8_t source;             /* hq_source */
    hq_period periods[HQ_MAX_PERIODS]; /* the newest that overlap the period, oldest first */
    size_t period_count;
    bool periods_more;          /* more overlapped than HQ_MAX_PERIODS */
    uint64_t events_lost_at_least; /* the LOSS periods' counts, summed */
    bool has_etw_event;
    uint64_t oldest_event_qpc;  /* the ring's oldest process-event row (C3: the events' reach) */
} hist_query;

/* For the hist_query_*.c files: whether a ring QPC value lies in the period (on the query's axis),
 * and its bucket (the last for `now` itself). */
bool hq_in_period(const hist_query *q, uint64_t qpc);
size_t hq_bucket_of(const hist_query *q, uint64_t qpc);

/* metric=processes: the processes that started or exited, merged by identity; runs (A1) and the
 * newest of the rest; every start and exit counted in its bucket (hist_query_events.c). */
wp_status hist_query_events(const hist_ring *r, hist_query *q, arena *a);

/* metric=processes: the periods, the source, the reach, and each bucket's counts_exact. Called
 * by hist_query_run after the buckets are counted (hist_query_pev.c). */
void hist_query_pev(const hist_ring *r, hist_query *q);

/* C note: hist_query is about 20 KiB (twenty buckets of five top entries), so the tool
 * allocates it from its arena, never as a local variable. Scratch memory comes from `a`. */
wp_status hist_query_run(const hist_ring *r, hist_query *q, arena *a);

#endif
