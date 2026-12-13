/*
 * svc_history.h - the history sampler inside the service (design 8, decisions B1 and B2).
 *
 * The service thread calls svc_history_tick() from its event loop, also while a tool's
 * window runs, so the sampler never misses a tick for a call (design 7). Each second it
 * reads the system totals; at the process interval in use it takes a process snapshot.
 * Both are timed with the thread's cycle counter and reported to the budget controller
 * (hist_budget.h), which may lengthen or shorten the process interval once a minute.
 *
 * Memory, allocated at start and never grown (design 8.3):
 *   the ring                       about 3.2 MB (hist_ring.h), in an arena capped at 4 MiB;
 *   two process-snapshot arenas    capped at 3 MiB each (1.6 MB measured); the older one is
 *                                  freed before each new snapshot;
 *   the delta's scratch            capped at 1 MiB (64 KiB measured), freed after each use.
 * Total cap 11 MiB, under design 8.3's 12 MiB.
 */
#ifndef WP_SVC_HISTORY_H
#define WP_SVC_HISTORY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/hist_budget.h"
#include "core/hist_ring.h"
#include "core/hist_sampler.h"
#include "core/log.h"
#include "core/mem_check.h"
#include "svc/svc_procev.h"
#include "tools/tool_ctx.h"

#define SVC_HIST_RING_CAP (4u * 1024u * 1024u)
#define SVC_HIST_SNAP_CAP (3u * 1024u * 1024u)
#define SVC_HIST_SCRATCH_CAP (1u * 1024u * 1024u)
#define SVC_HIST_CALIBRATE_US 100000u     /* the cycle-rate measurement: 100 ms, once */
#define SVC_HIST_LOG_US (600ull * 1000000ull) /* the budget log line: every 10 minutes */
/* The memory rules of DESIGN.md section 4 (the two alarms, growth only while no tool call
 * runs) are judged by core/mem_check.h at each 10-minute line. */

typedef struct svc_history {
    bool ready;                 /* false: start failed; `history` says it is unavailable */
    arena ring_arena;
    arena snaps[2];
    arena scratch;
    unsigned snap_next;         /* which of snaps[] the next snapshot goes into */
    hist_ring ring;
    hist_sampler sampler;
    hist_budget budget;         /* about 64 KiB: svc_history lives in the allocated runtime */
    double cycles_per_us;       /* measured at start (Learn: never assumed) */
    uint64_t next_sys_us;       /* steady clock (QPC, microseconds) */
    uint64_t next_proc_us;

    /* For the budget log line, since the last one. */
    uint64_t log_due_us;
    uint64_t log_from_us;
    uint64_t log_process_cpu_us; /* GetProcessTimes for the whole process, at log_from_us */
    double log_sampler_us;      /* the sampler's own cost, from cycles */
    uint32_t log_sys_ticks;
    uint32_t log_snapshots;
    uint32_t log_failures;

    /* The same since start, for the cross-check (see budget_line in svc_history_win.c). */
    uint64_t total_from_us;
    uint64_t total_process_cpu_us;
    double total_sampler_us;

    /* Memory: the rules (core/mem_check.h; a least-squares slope, not first-to-latest, since
     * 2026-11-30, when the heap's few levels gave four false warnings in a flat night), and
     * the lowest count of our own allocations seen at a reading this window (core/mem.h):
     * between calls it is what our code keeps, without a call's own arena. */
    mem_check mem;
    uint64_t own_low;
    /* Process-event LOSS periods (core/hist_etw.h), logged once when they open and once when
     * they close: the newest period seen at the last tick, by its absolute number, and whether
     * it was open then. */
    uint64_t pev_seen;
    bool pev_seen_open;
    uint32_t miss_logged;            /* the sampler's miss.seq last logged (hist_etw_miss) */
    uint32_t miss_arrival_logged;    /* ... and its late arrival */
    uint64_t reorder_logged;         /* the sampler's reorder.count last logged (Issue #29) */
    uint64_t wake_logged;            /* ... and its wake_deferred */

    tool_history_view view;          /* what the `history` tool reads (tools/tool_ctx.h) */
} svc_history;

/* Allocate, measure the cycle rate (100 ms of busy loop), and schedule the first readings.
 * Call after the service reports RUNNING. On failure `ready` stays false and the reason is
 * logged; the service runs on without history. */
void svc_history_start(svc_history *h, wp_log *log);

/* Do whatever is due now: the system reading, the process snapshot, the budget evaluation,
 * the 10-minute log line (with a clause from `pev`, the process-event session, Phase 7; may be
 * NULL). `calls` is the service's call count since start and `vendor_loaded` whether a GPU
 * vendor library is open (tool_ctx_vendor_loaded), for the memory rules. Cheap when nothing
 * is due. */
void svc_history_tick(svc_history *h, wp_log *log, svc_procev *pev, uint32_t calls, bool vendor_loaded);

/* The tool's view of the ring, or NULL when the sampler did not start. */
const tool_history_view *svc_history_view(svc_history *h);

/* When the next reading is due, in milliseconds from now (for the loop's wait), at most
 * `cap`; 0 if it is due already. */
uint32_t svc_history_wait_ms(const svc_history *h, uint32_t cap);

/* A change of the system time (from the SCM handler's flags). */
void svc_history_break(svc_history *h, hist_gap_reason reason);

/* A suspend notice (true) or the resume notice (false): hist_sampler_suspending/_resumed. */
void svc_history_power(svc_history *h, bool suspending);

void svc_history_close(svc_history *h);

#endif
