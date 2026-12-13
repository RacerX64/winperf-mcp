/*
 * svc_procev_win.c - the process-event session inside the service (svc_procev.h; D20).
 *
 * Two threads touch this module's data, and they share only the queue (D18):
 *   - the ETW thread runs `on_event` for every event: it reads the bytes (procev_parse), and
 *     pushes one item, counting drops in its own `svc_procev_feed.producer`;
 *   - the service thread does everything else: the switch, start and stop, draining, counting.
 * The producer's counts are read by the service thread only after procev_stop has waited for
 * the ETW thread to end.
 *
 * Steps of a start, for the failure report (and procev_ctl's `failed_step`):
 *   1 StartTrace  2 EnableTraceEx2  3 OpenTrace  4 the consumer thread
 *   5 ProcessTrace returned while running  6 the session's query failed (it is gone)
 */
#include "svc/svc_procev.h"

#include "svc/svc_win.h"
#include "svc/svc_procev_drain.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/atomic32.h"
#include "core/hist_etw.h"
#include "core/mem.h"
#include "core/platform.h"
#include "core/procev_parse.h"
#include "core/procev_win.h"
#include "core/sched.h"

#define STOP_WAIT_MS 5000u
#define TICK_US 1000000ull

/* The ETW thread's own state: written by it alone while it runs. */
typedef struct svc_procev_feed {
    procev_queue *queue;
    procev_producer producer;
} svc_procev_feed;

static uint8_t source_of(const EVENT_HEADER *h)
{
    if (IsEqualGUID(&h->ProviderId, &procev_provider_guid)) return PROCEV_SRC_KERNEL_PROCESS;
    if (IsEqualGUID(&h->ProviderId, &procev_lost_event_guid)) return PROCEV_SRC_LOST_EVENT;
    return PROCEV_SRC_OTHER;
}

/* ---- the ETW thread ------------------------------------------------------------------------- */

static void on_event(const EVENT_RECORD *rec, void *context)
{
    svc_procev_feed *f = context;
    procev_raw raw;
    procev_item it;
    procev_result r;
    raw.source = source_of(&rec->EventHeader);
    raw.id = rec->EventHeader.EventDescriptor.Id;
    raw.version = rec->EventHeader.EventDescriptor.Version;
    raw.opcode = rec->EventHeader.EventDescriptor.Opcode;
    raw.data = rec->UserData;
    raw.len = rec->UserDataLength;
    r = procev_parse(&raw, &it.ev); /* fills it.ev whatever the result */
    if (r == PROCEV_IGNORED) {
        return;
    }
    it.kind = r == PROCEV_PARSED ? (uint8_t)PQ_EVENT
              : r == PROCEV_LOST_MARKER ? (uint8_t)PQ_LOST_MARKER
              : r == PROCEV_UNSUPPORTED ? (uint8_t)PQ_UNSUPPORTED
                                        : (uint8_t)PQ_MALFORMED;
    it.id = raw.id;
    it.version = raw.version;
    it.ts_qpc = (uint64_t)rec->EventHeader.TimeStamp.QuadPart; /* QPC: ClientContext 1, raw timestamps */
    {
        LARGE_INTEGER now; /* when it reached us: ETW's delivery delay is enq - ts */
        QueryPerformanceCounter(&now);
        it.enq_qpc = (uint64_t)now.QuadPart;
    }
    it.dropped = 0;
    (void)procev_queue_push(f->queue, &f->producer, &it);
}

/* ---- the service thread --------------------------------------------------------------------- */

static bool read_switch(void)
{
    DWORD value = 0, size = sizeof value;
    return RegGetValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_PROCESS_EVENTS_VALUE, RRF_RT_REG_DWORD, NULL, &value,
                        &size) == ERROR_SUCCESS &&
           value == 1u;
}

static uint64_t now_ms(void)
{
    return GetTickCount64();
}

static uint64_t wall_100ns(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

static void note_marker(svc_procev *p, wp_log *log, procev_marker m)
{
    switch (m) {
    case PEV_MARK_ENABLED:
        log_msg(log, LOG_INFO, "process events: running (session %ls, independent, 8 KiB x %lu-%lu buffers)",
                PROCEV_NAME_SERVICE, (unsigned long)(2u * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)),
                (unsigned long)(2u * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) + 16u));
        break;
    case PEV_MARK_DISABLED:
        log_msg(log, LOG_INFO, "process events: disabled (ProcessEvents is not 1); history uses process snapshots");
        break;
    case PEV_MARK_FAILED:
        log_msg(log, LOG_WARN,
                "process events: failed at %s, Windows error %lu; history uses process snapshots, next try in 10 minutes",
                procev_step_name(p->ctl.failed_step), (unsigned long)p->ctl.error);
        break;
    default:
        break;
    }
}

static void account_cost(svc_procev *p, hist_budget *budget, uint64_t now_us)
{
    uint64_t c = procev_consumer_cycles(p->session);
    double us;
    if (p->cycles_per_us <= 0.0 || c < p->last_cycles) {
        p->last_cycles = c;
        return;
    }
    us = (double)(c - p->last_cycles) / p->cycles_per_us;
    p->last_cycles = c;
    p->total.consumer_us += us;
    p->window.consumer_us += us;
    if (budget != NULL) hist_budget_add_events(budget, now_us, us);
}

static void start_session(svc_procev *p, wp_log *log)
{
    procev_config cfg;
    uint32_t cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    const procev_codes *k;
    uint32_t steps[4];
    uint8_t i, step = 0;
    if (p->hung) {
        return; /* an earlier consumer thread never ended: its memory cannot be reused */
    }
    memset(&cfg, 0, sizeof cfg);
    cfg.name = PROCEV_NAME_SERVICE;
    cfg.session_guid = &procev_session_guid;
    cfg.buffer_kb = 8u;
    cfg.min_buffers = 2u * cpus;
    cfg.max_buffers = 2u * cpus + 16u;
    cfg.flush_s = 1u;
    cfg.independent = true;
    cfg.stop_leftover = true; /* our own exact name, left by a crash (D20) */
    procev_queue_init(p->queue, 0);
    memset(&p->feed->producer, 0, sizeof p->feed->producer); /* no ETW thread runs now */
    if (procev_start(p->session, &cfg, on_event, p->feed) == WP_OK) {
        if (p->session->codes.leftover_found) {
            log_msg(log, LOG_WARN, "process events: a session of the same name was left running (a crash?): stopped (%lu)",
                    (unsigned long)p->session->codes.leftover_stop);
        }
        p->last_cycles = procev_consumer_cycles(p->session);
        p->total.events_lost = 0; /* a new session counts its losses from 0 */
        p->total.realtime_buffers_lost = 0;
        p->query_ok_us = 0;       /* a new session must be seen live afresh (procev_live.h) */
        p->thread_ok_us = 0;
        p->next_query_us = platform_steady_us(); /* query it at the next tick, then every 10 s */
        note_marker(p, log, procev_ctl_started(&p->ctl, true, 0, 0, now_ms()));
        return;
    }
    k = &p->session->codes;
    steps[0] = k->start;
    steps[1] = k->enable;
    steps[2] = k->open;
    steps[3] = k->thread;
    for (i = 0; i < 4u && step == 0; i++) {
        if (steps[i] != ERROR_SUCCESS && steps[i] != PROCEV_NOT_REACHED) step = (uint8_t)(i + 1u);
    }
    note_marker(p, log, procev_ctl_started(&p->ctl, false, step != 0 ? steps[step - 1u] : 0u, step, now_ms()));
}

/* Stop the session (D20's order is inside procev_stop), then take what the ETW thread left. */
static bool stop_session(svc_procev *p, wp_log *log, uint32_t wait_ms, hist_budget *budget)
{
    procev_stop(p->session, wait_ms);
    if (p->session->codes.thread_timed_out) {
        p->hung = true; /* the thread still holds session, feed and queue: never reuse or free them */
        log_msg(log, LOG_ERROR, "process events: the consumer thread did not end within %lu ms; no further starts",
                (unsigned long)wait_ms);
        return false;
    }
    account_cost(p, budget, platform_steady_us());
    svc_procev_drain(p, log, budget);
    if (p->feed->producer.pending_dropped > 0) { /* joined: its own counts are safe to read */
        svc_procev_note_loss(p, (uint8_t)HIST_LOSS_QUEUE, p->feed->producer.pending_dropped);
        p->total.dropped += p->feed->producer.pending_dropped;
        p->window.dropped += p->feed->producer.pending_dropped;
        p->feed->producer.pending_dropped = 0;
    }
    return true;
}

static void act(svc_procev *p, wp_log *log, procev_action a)
{
    if (a == PEV_ACT_START) {
        start_session(p, log);
    } else if (a == PEV_ACT_STOP) {
        if (stop_session(p, log, STOP_WAIT_MS, NULL)) {
            note_marker(p, log, procev_ctl_stopped(&p->ctl, now_ms()));
        }
    }
}

void svc_procev_init(svc_procev *p, wp_log *log, double cycles_per_us, hist_sampler *sampler)
{
    procev_marker m;
    memset(p, 0, sizeof *p);
    procev_ctl_init(&p->ctl, now_ms());
    p->cycles_per_us = cycles_per_us;
    p->sampler = sampler;
    p->log = log;
    p->session = wp_mem_calloc(1, sizeof *p->session);
    p->feed = wp_mem_calloc(1, sizeof *p->feed);
    p->queue = wp_mem_calloc(1, sizeof *p->queue);
    if (p->session == NULL || p->feed == NULL || p->queue == NULL) {
        log_msg(log, LOG_ERROR, "process events: out of memory; history uses process snapshots");
        wp_mem_free(p->session);
        wp_mem_free(p->feed);
        wp_mem_free(p->queue);
        p->session = NULL;
        p->feed = NULL;
        p->queue = NULL;
        return;
    }
    p->feed->queue = p->queue;
    p->ready = true;
    p->next_tick_us = platform_steady_us(); /* the first tick at once, then every second on that grid */
    p->next_query_us = p->next_tick_us + SVC_PROCEV_QUERY_US;
    act(p, log, procev_ctl_reload(&p->ctl, read_switch(), now_ms(), &m));
    note_marker(p, log, m);
    if (p->ctl.state == PEV_STATE_DISABLED) {
        note_marker(p, log, PEV_MARK_DISABLED); /* say it once at start, too */
    }
    svc_procev_sync(p);
}

void svc_procev_reload(svc_procev *p, wp_log *log)
{
    procev_marker m;
    bool on;
    if (!p->ready) return;
    on = read_switch();
    log_msg(log, LOG_DEBUG, "process events: reload requested; ProcessEvents %s", on ? "1" : "not 1");
    act(p, log, procev_ctl_reload(&p->ctl, on, now_ms(), &m));
    note_marker(p, log, m);
    svc_procev_sync(p);
}

/* The session found gone: clean up after it and record the failure. */
static void lost(svc_procev *p, wp_log *log, uint32_t error, uint8_t step)
{
    (void)stop_session(p, log, STOP_WAIT_MS, NULL);
    note_marker(p, log, procev_ctl_lost(&p->ctl, error, step, now_ms()));
}

static void check_alive(svc_procev *p, wp_log *log, bool query_now)
{
    procev_counts q;
    if (p->ctl.state != PEV_STATE_RUNNING) return;
    if (p->session->thread != NULL && WaitForSingleObject(p->session->thread, 0) == WAIT_OBJECT_0) {
        lost(p, log, p->session->codes.process_trace, 5u);
        return;
    }
    if (query_now) {
        memset(&q, 0, sizeof q);
        if (!procev_query(p->session, &q)) {
            lost(p, log, p->session->codes.query, 6u);
            return;
        }
        p->query_ok_us = platform_steady_us(); /* liveness condition 1 */
        /* The session's own counts of what it lost: a rise is a loss (design 2.3). */
        if (q.events_lost > p->total.events_lost) {
            svc_procev_note_loss(p, (uint8_t)HIST_LOSS_COUNTER, (uint64_t)(q.events_lost - p->total.events_lost));
        }
        if (q.realtime_buffers_lost > p->total.realtime_buffers_lost) {
            svc_procev_note_loss(p, (uint8_t)HIST_LOSS_COUNTER, (uint64_t)(q.realtime_buffers_lost - p->total.realtime_buffers_lost));
        }
        p->total.events_lost = q.events_lost;
        p->total.realtime_buffers_lost = q.realtime_buffers_lost;
    }
}

void svc_procev_tick(svc_procev *p, wp_log *log, hist_budget *budget, uint64_t now_us)
{
    bool query;
    /* Both schedules count from their previous due time (core/sched.h): from "now", the drain
     * ran 2 s apart whenever a wake came just before its due time (2026-12-02). */
    if (!p->ready || !sched_take(&p->next_tick_us, TICK_US, now_us)) return;
    p->budget = budget;
    if (p->ctl.state == PEV_STATE_RUNNING) {
        account_cost(p, budget, now_us);
        svc_procev_drain(p, log, budget); /* checks for a sleep first */
    } else {
        svc_procev_watch_sleep(p, log); /* keeps the stretch a sleep is placed in short */
    }
    query = sched_take(&p->next_query_us, SVC_PROCEV_QUERY_US, now_us);
    check_alive(p, log, query);
    if (p->ctl.state == PEV_STATE_RUNNING && p->session->thread != NULL &&
        wp_load_acquire_u32(&p->session->in_process_trace) == 1u) {
        p->thread_ok_us = now_us; /* liveness condition 2 */
    }
    {
        svc_procev_live l;
        svc_procev_live_now(p, &l);
        p->not_live_s[l.reason]++; /* one tick a second: seconds by liveness, for the log line */
    }
    act(p, log, procev_ctl_tick(&p->ctl, now_ms()));
    (void)procev_since_utc(&p->since, &p->ctl, now_ms(), wall_100ns()); /* records a new state's start once */
    svc_procev_sync(p);
}

uint32_t svc_procev_wait_ms(const svc_procev *p, uint32_t cap)
{
    uint64_t now, ms;
    if (!p->ready) return cap;
    now = platform_steady_us();
    if (now >= p->next_tick_us) return 0;
    ms = (p->next_tick_us - now + 999u) / 1000u; /* rounded up: never wake before it is due */
    return ms < cap ? (uint32_t)ms : cap;
}

void svc_procev_resumed(svc_procev *p, wp_log *log)
{
    if (p->ready) {
        check_alive(p, log, true);
        svc_procev_sync(p);
    }
}

void svc_procev_close(svc_procev *p, wp_log *log, void (*wait_hint)(void *ctx, uint32_t ms), void *ctx)
{
    if (!p->ready) return;
    if (p->ctl.state == PEV_STATE_RUNNING) {
        if (wait_hint != NULL) wait_hint(ctx, STOP_WAIT_MS + 2000u);
        if (stop_session(p, log, STOP_WAIT_MS, NULL)) {
            (void)procev_ctl_stopped(&p->ctl, now_ms()); /* not "switched off": the service is stopping */
            log_msg(log, LOG_INFO, "process events: session stopped with the service (%llu starts, %llu stops since start)",
                    (unsigned long long)p->total.starts, (unsigned long long)p->total.stops);
        }
    }
    svc_procev_sync(p); /* the session is gone: snapshots again (the history closes next anyway) */
    p->ready = false;
    if (!p->hung) { /* a hung thread still holds them */
        wp_mem_free(p->session);
        wp_mem_free(p->feed);
        wp_mem_free(p->queue);
    }
    p->session = NULL;
    p->feed = NULL;
    p->queue = NULL;
}

void svc_procev_report_fill(svc_procev *p, procev_report *out)
{
    uint32_t i;
    memset(out, 0, sizeof *out);
    out->present = true;
    out->state = p->ctl.state;
    out->win_error = p->ctl.state == PEV_STATE_FAILED ? p->ctl.error : 0u;
    out->step = p->ctl.state == PEV_STATE_FAILED ? p->ctl.failed_step : 0u;
    /* Recorded once per state (P4-2): the same at every greeting, and unmoved by a later
     * correction of the wall clock (the Fast Startup run, 2026-12-03: ...53.234, then ...53.228). */
    out->since_100ns = procev_since_utc(&p->since, &p->ctl, now_ms(), wall_100ns());
    for (i = 0; i < p->unread.n && i < PROCEV_REPORT_UNREAD_MAX; i++) {
        out->unread_id[i] = p->unread.seen[i].id;
        out->unread_version[i] = p->unread.seen[i].version;
    }
    out->unread_n = (uint8_t)i;
    out->unread_more = p->unread.overflowed;
}
