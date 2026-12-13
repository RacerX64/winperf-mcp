/*
 * svc_procev.h - the process-event session inside the service (Phase 7, D20). Windows-only:
 * svc_procev_win.c. What to do and when is decided by core/procev_ctl.c (pure); the events are
 * read by core/procev_parse.c (pure) on the ETW thread and handed over through
 * core/procev_queue.c (D18: the only state the two threads share).
 *
 * The service thread calls:
 *   svc_procev_init     once, after the history started: reads the switch and acts on it
 *   svc_procev_reload   when the SCM handler passed on a reload (code 200, COLLECTOR_NOTES 21)
 *   svc_procev_tick     from the loop: drains the queue, adds the ETW thread's cost to the budget,
 *                       checks the session is alive, retries after a failure
 *   svc_procev_resumed  after a resume from sleep: checks the session survived
 *   svc_procev_close    at stop, before STOPPED: stops the session in D20's order
 *
 * Drained events go into the history ring (core/hist_etw.h): while the session runs and nothing
 * is lost it is the source of starts and exits, and the snapshots fall silent. Every sign of
 * loss (ETW's notices, a full queue, an unread version, a malformed event, the session's own
 * lost counters) opens a LOSS period in the ring, and the switch and failures open DISABLED and
 * FAILED periods; the snapshots cover those. The draining half is svc_procev_drain_win.c.
 */
#ifndef WP_SVC_PROCEV_H
#define WP_SVC_PROCEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hist_budget.h"
#include "core/hist_sampler.h"
#include "core/log.h"
#include "core/procev_ctl.h"
#include "core/procev_sleep.h"
#include "core/procev_delay.h"
#include "core/procev_live.h"
#include "core/procev_parse.h"
#include "core/procev_queue.h"

#define SVC_PROCEV_DRAIN 256u           /* items taken per pop; the queue is emptied each tick */
#define SVC_PROCEV_QUERY_US 10000000ull /* the session's counters read every 10 s */

/* Counts kept by the service thread (from drained items and the session's counters). */
typedef struct svc_procev_counts {
    uint64_t starts, stops;
    uint64_t lost_markers;     /* ETW's RTLostEvent / RTLostBuffer / RTLostFile notices */
    uint64_t unsupported;      /* a start or stop at a version with no table */
    uint64_t malformed;
    uint64_t dropped;          /* did not fit in the queue */
    uint32_t events_lost;      /* the session's EventsLost at the last query */
    uint32_t realtime_buffers_lost;
    double consumer_us;        /* the ETW thread's own CPU, from its cycles */
    double drain_us;           /* the service thread's CPU draining them into the ring */
    procev_delay etw_delay;    /* ETW's delivery: queue time minus event time (decides "late") */
    procev_delay queue_wait;   /* our part: drain time minus queue time */
    uint64_t across_sleep;     /* events whose delay spans a sleep or hibernate (core/procev_sleep.h):
                                * kept out of the two above, so "late" still means the margin is short */
    uint64_t across_sleep_max_us; /* the longest of them, event time to drain */
} svc_procev_counts;

typedef struct svc_procev {
    bool ready;                  /* the queue and session memory were allocated */
    hist_sampler *sampler;       /* the history's: drained events are written there (NULL: counted only) */
    procev_ctl ctl;
    struct procev_session *session; /* allocated once; abandoned (never freed) if its thread hangs */
    procev_queue *queue;         /* 272 KiB, allocated once */
    struct svc_procev_feed *feed;/* the ETW thread's own state (its producer counts) */
    procev_item drain[SVC_PROCEV_DRAIN];
    double cycles_per_us;        /* the history's measured rate */
    uint64_t last_cycles;        /* the ETW thread's cycles at the last tick */
    uint64_t next_query_us;
    uint64_t next_tick_us;       /* due time of the 1 s tick, on a fixed grid (core/sched.h) */
    svc_procev_counts total;     /* since the service started */
    svc_procev_counts window;    /* since the last 10-minute log line */
    uint64_t query_ok_us;        /* steady clock: the last successful session query (0: none since start) */
    uint64_t thread_ok_us;       /* the last tick that saw the consumer thread inside ProcessTrace */
    uint32_t not_live_s[PROCEV_LIVE_REASONS]; /* this window's ticks by liveness, for the log line */
    procev_unread_set unread;    /* unread (id, version) pairs logged since the service started:
                                  * kept across session restarts, so each is logged once */
    bool hung;                   /* a consumer thread did not end in time: no more starts */
    uint64_t qpc_frequency;      /* for the delays */
    wp_log *log;                 /* for svc_procev_refresh, which has no log of its own */
    hist_budget *budget;         /* the last tick's, for svc_procev_refresh */
    procev_since_stamp since;    /* the state's start in wall-clock time, recorded once (P4-2) */
    procev_sleep_watch sleep;    /* the latest sleep or hibernate, checked before every drain */
} svc_procev;

/* Allocate, read the switch, and start the session if it is on. `cycles_per_us` is the history's
 * measured rate (0 if the history did not start: then the ETW cost is not counted); `sampler` is
 * the history's sampler (NULL if the history did not start: events are counted, not kept). */
void svc_procev_init(svc_procev *p, wp_log *log, double cycles_per_us, hist_sampler *sampler);

/* Re-read ProcessEvents and act on it (control code 200). */
void svc_procev_reload(svc_procev *p, wp_log *log);

/* From the loop, about once a second: drain, cost, liveness, retry. `budget` may be NULL. */
void svc_procev_tick(svc_procev *p, wp_log *log, hist_budget *budget, uint64_t now_us);

/* How long the loop may wait before the next tick is due, at most `cap` ms. The loop's wait
 * takes the smallest of these, so the 1 s drain runs on time and is never skipped. */
uint32_t svc_procev_wait_ms(const svc_procev *p, uint32_t cap);

/* What `history` reports beside the events (owner, 2026-12-02, P1-1): whether the session is
 * live (procev_live.h), complete_through (FILETIME, 0 = null) and the time of the last passing
 * snapshot cross-check (FILETIME, 0 = none since the session became the source). */
typedef struct svc_procev_live {
    procev_live_reason reason;
    uint64_t complete_through_100ns;
    uint64_t last_cross_check_100ns;
    uint64_t complete_through_qpc;  /* the same two on the ring's QPC clock */
    uint64_t last_cross_check_qpc;
} svc_procev_live;

/* Service loop thread only (it reads the sampler, D18). */
void svc_procev_live_now(svc_procev *p, svc_procev_live *out);

/* tool_history_view.pev_status (`ctx` is the svc_procev): liveness and complete_through for
 * `history` metric=processes. Service loop thread only. */
struct tool_pev_status;
void svc_procev_tool_status(void *ctx, struct tool_pev_status *out);

/* The process-event state for the pipe hello (server_info, --process-events; P2-2). Not const:
 * the first report after a state change records its wall-clock start (P4-2). Loop thread only. */
void svc_procev_report_fill(svc_procev *p, procev_report *out);

/* At the start of a `history` call (tool_history_view.refresh; `ctx` is the svc_procev): drain
 * what the session has delivered, so the answer includes it. Service loop thread only, like the
 * tick (D18): the queue keeps a single consumer. */
void svc_procev_refresh(void *ctx);

/* After a resume: is the session still there? */
void svc_procev_resumed(svc_procev *p, wp_log *log);

/* For the 10-minute log line: one clause about process events over the last `span_s` seconds,
 * then reset the window counts. */
void svc_procev_describe(svc_procev *p, double span_s, char *buf, size_t cap);

/* At stop: stop the session (ControlTrace STOP, CloseTrace, wait for the thread), drain what is
 * left, free what can be freed. `wait_hint` is called before the wait, so the SCM gets a
 * checkpoint. */
void svc_procev_close(svc_procev *p, wp_log *log, void (*wait_hint)(void *ctx, uint32_t ms), void *ctx);

#endif
