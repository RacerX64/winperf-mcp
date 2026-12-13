/*
 * hist_sampler.h - what goes into the history ring (design 8.1, 8.2, 8.4). Pure: it is handed
 * readings already taken (a sampler_sys each second, a proc_snapshot each process interval)
 * and the power and clock events, and decides rows, events and gaps. The service's Windows
 * side takes the readings and times them; tests hand it made-up ones.
 *
 * The gap rules (STATUS "Phase 6 handoff"; COLLECTOR_NOTES 17.9, 17.10):
 *   - rates come from counters over a QPC interval, never from wall-clock time;
 *   - no rate across a gap: the first reading after one is a baseline (has_rates 0);
 *   - a gap starts at the last valid reading before it and ends at the first after it;
 *   - a clock change, the resume after a suspend notice, or an interval over twice the
 *     nominal one opens a gap. A suspend notice itself opens nothing (the PC may run on for
 *     seconds after it); it marks a sleep as coming. Only the resume notice, or a gap longer
 *     than 2 s, may take that mark and become `sleep` (Issue #29: on 2026-12-03 Windows changed
 *     the time zone 4 ms after the suspend notice, and that 1 s gap took the label from the
 *     real sleep). Fast Startup arrives as suspend, then a clock change, then resume: one
 *     `sleep` gap;
 *   - a new service process starts with an empty ring: `history` reports everything before
 *     its first reading as a service_started gap.
 * Starts and exits are still found across a gap (they compare identities, pid + create
 * time, not counters), with the exit time given as "after" one snapshot and "before" the
 * next, never a made-up single value.
 */
#ifndef WP_CORE_HIST_SAMPLER_H
#define WP_CORE_HIST_SAMPLER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/hist_ring.h"
#include "core/proc_snapshot.h"
#include "core/sampler_sys.h"

/* Process events (Phase 7, core/hist_etw.h). The newest ETW rows are indexed by identity so
 * that an exit finds its start, and a snapshot can ask whether the session delivered a start,
 * without searching the ring. 4 096 starts cover a snapshot interval of a full build (about 74
 * starts a second measured, FINDINGS 2c, so 55 s); older ones are found by `history` merging
 * rows by identity. */
#define HIST_ETW_RECENT 4096u
#define HIST_ETW_HASH 8192u     /* the index's hash table: a power of two, twice the entries */
#define HIST_ETW_PENDING 256u   /* starts a snapshot saw too recently to expect delivered yet */

/* A stop that arrived before its start (Issue #29 item 4). The session uses per-processor
 * buffers, and Learn (Logging Mode Constants, EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING) says events
 * logged on different processors "may appear out of order": a process that starts on one
 * processor and exits on another can have its stop delivered first. The start then completes the
 * exit-only row instead of being dropped. Counted, and the latest named, for the log. */
typedef struct hist_etw_reorder {
    uint64_t count;             /* since the service started */
    uint32_t pid;
    char name[HIST_NAME_MAX];
} hist_etw_reorder;

/* The first start a failed cross-check found missing (owner, 2026-12-03: an unexplained miss at
 * 13:56:36, with nothing lost by ETW, could not be traced). The service logs it, and logs again
 * if its start then arrives from ETW: late, not lost. */
typedef struct hist_etw_miss {
    uint32_t seq;               /* failed checks recorded so far; 0 none */
    uint32_t pid;
    uint64_t create_100ns;      /* its start (FILETIME) */
    uint64_t check_wall_100ns;  /* the snapshot that missed it */
    uint32_t missing;           /* starts that check found missing in all */
    char name[HIST_NAME_MAX];   /* "" if that snapshot no longer held it (an exited young start) */
    uint32_t arrived_seq;       /* == seq once its start has come from ETW after the check */
    uint64_t arrived_ts_qpc;    /* ... the event's own time (QPC) */
} hist_etw_miss;

typedef struct hist_sampler {
    hist_ring *ring;

    bool have_sys;              /* last_sys is a valid baseline */
    sampler_sys last_sys;

    bool have_proc;             /* last_proc exists (for starts and exits) */
    bool proc_rates_ok;         /* ... and no gap since it (for rates) */
    proc_snapshot last_proc;    /* a copy of the struct; its arrays stay with the caller */
    uint32_t last_proc_interval_s;
    uint32_t seq;

    bool gap_open;              /* a gap has started and no reading has closed it yet */
    bool sleep_coming;          /* a suspend notice came, and no gap has been opened since */
    hist_gap pending;
    uint64_t events_dropped;    /* events left out because one snapshot had too many */

    /* Process events (Phase 7, D20; core/hist_etw.h). While the session runs and nothing is
     * lost it is the source of starts and exits, and the snapshots write none; around a change
     * of source, for two snapshots, each side looks for the other's row first. */
    bool etw_running;           /* the session is delivering events */
    bool etw_on;                /* ... and is the complete source now: no period open */
    uint8_t etw_transition;     /* snapshots left in which both sources may hold a process */
    uint64_t etw_since_wall;    /* when etw_on last became true (FILETIME): later starts are ETW's */
    uint64_t etw_since_qpc;     /* ... the same moment on the QPC clock */
    uint64_t check_ok_qpc;      /* the last passing cross-check since etw_on became true; 0 none */
    uint64_t check_ok_wall;
    uint32_t check_ok_interval_s; /* the process interval in force at that check */
    uint32_t proc_interval_s;   /* the interval of the snapshot being processed (for the above) */
    uint64_t loss_last_qpc;     /* the latest evidence of loss */
    uint32_t etw_recent_pid[HIST_ETW_RECENT];
    uint64_t etw_recent_create[HIST_ETW_RECENT];
    uint64_t etw_recent_abs[HIST_ETW_RECENT]; /* the row's absolute number (rows pushed before it) */
    uint32_t etw_recent_next;
    uint32_t etw_recent_n;
    uint16_t etw_hash[HIST_ETW_HASH]; /* a recent entry's index + 1; 0 is empty */
    uint32_t pending_pid[HIST_ETW_PENDING];
    uint64_t pending_create[HIST_ETW_PENDING];
    uint32_t pending_n;
    hist_etw_miss miss;         /* the latest start a cross-check found missing, for the log */
    hist_etw_reorder reorder;   /* stops delivered before their starts (above) */
    /* After a sleep or hibernate (a `sleep` or `late_ticks` gap, or the resume notice), ETW
     * delivers the events it held only after the wake, and the first snapshot can run before
     * that (2026-12-03: 0.12 s before the delivery after a Fast Startup; 0.6 s after a sleep).
     * So the next snapshot's cross-check is held back once: its starts wait in `pending` for the
     * snapshot after, unless the session has delivered an event since the wake (Issue #29). */
    bool wake_wait;
    uint64_t wake_deferred;     /* cross-checks held back this way, since the service started */
} hist_sampler;

void hist_sampler_init(hist_sampler *s, hist_ring *ring);

/* A system reading (each second). */
void hist_sampler_sys(hist_sampler *s, const sampler_sys *now);

/*
 * A process snapshot, taken at `interval_s` (the interval in use). `now` must stay valid
 * until the next call: the caller keeps two snapshots' memory and frees the older one
 * after this returns. Delta scratch memory comes from `scratch`, which the caller frees.
 */
wp_status hist_sampler_procs(hist_sampler *s, const proc_snapshot *now, uint32_t interval_s, arena *scratch);

/* A change of the system time: open a gap at the last reading (its reason is sleep if a
 * suspend notice came before it, as in Fast Startup). */
void hist_sampler_break(hist_sampler *s, hist_gap_reason reason);

/* PBT_APMSUSPEND: a sleep is coming; nothing is opened yet. The resume notice, or the first gap
 * longer than 2 s after it (closed by a late reading), is labelled sleep. */
void hist_sampler_suspending(hist_sampler *s);

/* PBT_APMRESUMEAUTOMATIC: labels the open gap sleep, or opens one if none is open, if a sleep
 * was marked and not yet taken. Always holds back the next cross-check (wake_wait). */
void hist_sampler_resumed(hist_sampler *s);

/* At most this many start/exit events from one snapshot (a build starts hundreds). */
#define HIST_EVENTS_PER_SNAPSHOT 256u

#endif
