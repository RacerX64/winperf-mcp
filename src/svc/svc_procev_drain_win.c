/*
 * svc_procev_drain_win.c - see svc_procev_drain.h. Runs on the service thread only (D18).
 */
#include "svc/svc_procev_drain.h"

#include "svc/svc_win.h"

#include <stdio.h>
#include <string.h>

#include "core/hist_etw.h"
#include "core/platform.h"
#include "tools/tool_ctx.h" /* tool_pev_status */

static void add_counts(svc_procev_counts *c, const procev_item *it)
{
    switch (it->kind) {
    case PQ_EVENT:
        if (it->ev.kind == PROCEV_KIND_START) c->starts++;
        else c->stops++;
        break;
    case PQ_LOST_MARKER:
        c->lost_markers++;
        break;
    case PQ_UNSUPPORTED:
        c->unsupported++;
        break;
    case PQ_MALFORMED:
        c->malformed++;
        break;
    case PQ_DROPPED:
        c->dropped += it->dropped;
        break;
    default:
        break;
    }
}

/* An unread (id, version) is logged once per change of state: the first time the pair is seen
 * since the service started, not again at each session restart (design 12.4). */
static void note_unsupported(svc_procev *p, wp_log *log, const procev_item *it)
{
    char what[64];
    bool overflow;
    if (!procev_unread_note(&p->unread, it->id, it->version, &overflow)) return;
    if (overflow) {
        log_msg(log, LOG_WARN, "process events: more than %u unread event versions; further ones are not logged",
                (unsigned)PROCEV_UNREAD_KEPT);
        return;
    }
    (void)procev_unread_text(what, sizeof what, it->id, it->version);
    log_msg(log, LOG_WARN, "process events: %s; history uses process snapshots while such events arrive", what);
}

/* Now, on the history ring's two clocks: QPC and the wall clock (FILETIME). */
static uint64_t qpc_now(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (uint64_t)c.QuadPart;
}

static uint64_t wall_now(void)
{
    FILETIME f;
    GetSystemTimePreciseAsFileTime(&f);
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

/* Evidence of loss into the ring (hist_etw.h): opens or extends a LOSS period. */
void svc_procev_note_loss(svc_procev *p, uint8_t why, uint64_t count)
{
    if (p->sampler != NULL && count > 0u) {
        hist_etw_loss(p->sampler, why, count > UINT32_MAX ? UINT32_MAX : (uint32_t)count, qpc_now(), wall_now());
    }
}

/* This thread's cycles so far (QueryThreadCycleTime), 0 if Windows refuses. */
static uint64_t own_cycles(void)
{
    ULONG64 c = 0;
    return QueryThreadCycleTime(GetCurrentThread(), &c) ? (uint64_t)c : 0u;
}

static void ensure_frequency(svc_procev *p)
{
    if (p->qpc_frequency == 0u) {
        LARGE_INTEGER f;
        p->qpc_frequency = QueryPerformanceFrequency(&f) ? (uint64_t)f.QuadPart : 0u;
    }
}

static void watch_sleep_at(svc_procev *p, wp_log *log, uint64_t now_qpc)
{
    ULONGLONG unbiased = 0;
    ensure_frequency(p);
    /* QueryUnbiasedInterruptTime leaves sleep and hibernate out; QPC does not (Learn). */
    if (p->qpc_frequency == 0u || !QueryUnbiasedInterruptTime(&unbiased)) return;
    if (procev_sleep_check(&p->sleep, now_qpc, p->qpc_frequency, (uint64_t)unbiased)) {
        log_msg(log, LOG_INFO, "process events: a sleep or hibernate of %.1f s seen (QPC minus unbiased interrupt "
                "time); event delays across it are counted apart, not as late", (double)p->sleep.asleep_us / 1e6);
    }
}

void svc_procev_watch_sleep(svc_procev *p, wp_log *log)
{
    watch_sleep_at(p, log, qpc_now());
}

/* An event whose delay spans a sleep (owner, 2026-12-03): counted apart, logged once a window. */
static void note_across_sleep(svc_procev *p, wp_log *log, uint64_t us)
{
    bool first = p->window.across_sleep == 0u;
    p->total.across_sleep++;
    p->window.across_sleep++;
    if (us > p->total.across_sleep_max_us) p->total.across_sleep_max_us = us;
    if (us > p->window.across_sleep_max_us) p->window.across_sleep_max_us = us;
    if (first) {
        log_msg(log, LOG_INFO, "process events: an event arrived %.2f s after it happened, across a sleep or "
                "hibernate (counted apart: not late, not in the delay figures)", (double)us / 1e6);
    }
}

/* How late an event is (core/procev_delay.h): ETW's delivery delay (queue time minus event
 * time) decides "late"; the wait in our queue (drain time minus queue time) is kept beside it.
 * An ETW delay over 4 s, and a late event (over the 5 s margin of complete_through_utc), are each
 * logged once per 10-minute window: either one brings a proposed margin to the owner.
 * A part of the delay that spans a sleep or hibernate is kept out of both (core/procev_sleep.h):
 * the event is counted apart instead, so "late" keeps meaning "the margin is too small". */
static void note_delay(svc_procev *p, wp_log *log, const procev_item *it, uint64_t now)
{
    uint64_t late0 = p->window.etw_delay.late, warn0 = p->window.etw_delay.over_warn;
    uint64_t etw = procev_ticks_us(it->ts_qpc, it->enq_qpc, p->qpc_frequency);
    uint64_t wait = procev_ticks_us(it->enq_qpc, now, p->qpc_frequency);
    bool etw_slept = procev_sleep_spans(&p->sleep, it->ts_qpc, it->enq_qpc);
    bool wait_slept = procev_sleep_spans(&p->sleep, it->enq_qpc, now);
    if (etw_slept || wait_slept) note_across_sleep(p, log, procev_ticks_us(it->ts_qpc, now, p->qpc_frequency));
    if (!etw_slept) {
        (void)procev_delay_add(&p->total.etw_delay, etw);
        (void)procev_delay_add(&p->window.etw_delay, etw);
    }
    if (!wait_slept) {
        (void)procev_delay_add(&p->total.queue_wait, wait);
        (void)procev_delay_add(&p->window.queue_wait, wait);
    }
    if (p->window.etw_delay.late > 0u && late0 == 0u) {
        log_msg(log, LOG_WARN, "process events: ETW delivered an event %.2f s after it happened, past the 5 s margin of "
                "complete_through_utc (late; the margin needs a look)", (double)etw / 1e6);
    } else if (p->window.etw_delay.over_warn > 0u && warn0 == 0u) {
        log_msg(log, LOG_WARN, "process events: ETW delivered an event %.2f s after it happened (over 4 s; the margin "
                "is 5 s)", (double)etw / 1e6);
    }
}

typedef struct drain_ctx {
    svc_procev *p;
    wp_log *log;
    uint64_t now;
} drain_ctx;

/* One drained item: count it, write a start or stop into the ring, note any loss. */
static void take(void *ctx, const procev_item *it)
{
    drain_ctx *d = ctx;
    svc_procev *p = d->p;
    add_counts(&p->total, it);
    add_counts(&p->window, it);
    switch (it->kind) {
    case PQ_EVENT:
        if (p->sampler != NULL) hist_etw_event(p->sampler, &it->ev, it->ts_qpc);
        note_delay(p, d->log, it, d->now);
        break;
    case PQ_LOST_MARKER:
        svc_procev_note_loss(p, (uint8_t)HIST_LOSS_NOTICE, 1u);
        break;
    case PQ_DROPPED:
        svc_procev_note_loss(p, (uint8_t)HIST_LOSS_QUEUE, it->dropped);
        break;
    case PQ_UNSUPPORTED:
        note_unsupported(p, d->log, it);
        if (p->sampler != NULL) hist_etw_unread(p->sampler, it->id, it->version, qpc_now(), wall_now());
        break;
    case PQ_MALFORMED:
        svc_procev_note_loss(p, (uint8_t)HIST_LOSS_MALFORMED, 1u);
        break;
    default:
        break;
    }
}

/* Take what is queued (at most one queue's worth: procev_queue_drain): count it, and write each
 * start and stop into the history ring. Service loop thread only (D18): the tick, a stop, and
 * the start of a `history` call (svc_procev_refresh) all run there, so the queue keeps one
 * consumer. The thread's own cost goes into the budget too (B2), beside the ETW thread's. */
void svc_procev_drain(svc_procev *p, wp_log *log, hist_budget *budget)
{
    uint64_t c0 = own_cycles(), c1;
    drain_ctx d;
    ensure_frequency(p);
    d.p = p;
    d.log = log;
    d.now = qpc_now();
    watch_sleep_at(p, log, d.now); /* first: an event delivered after a wake must see that sleep */
    (void)procev_queue_drain(p->queue, p->drain, SVC_PROCEV_DRAIN, take, &d);
    c1 = own_cycles();
    if (p->cycles_per_us > 0.0 && c0 != 0u && c1 >= c0) {
        double us = (double)(c1 - c0) / p->cycles_per_us;
        p->total.drain_us += us;
        p->window.drain_us += us;
        if (budget != NULL) hist_budget_add_events(budget, platform_steady_us(), us);
    }
}

/* The ring's periods follow the session's state (hist_etw.h): DISABLED and FAILED periods, and
 * the session as the source of starts and exits while it runs. A no-op when nothing changed. */
void svc_procev_sync(svc_procev *p)
{
    if (p->sampler != NULL) {
        hist_etw_state st = p->ctl.state == PEV_STATE_RUNNING ? HIST_ETW_RUNNING
                            : p->ctl.state == PEV_STATE_FAILED ? HIST_ETW_FAILED
                                                               : HIST_ETW_DISABLED;
        hist_etw_set_state(p->sampler, st, p->ctl.error, qpc_now(), wall_now());
    }
}

static uint64_t age_us(uint64_t then_us, uint64_t now_us)
{
    if (then_us == 0u) return PROCEV_AGE_NEVER;
    return now_us > then_us ? now_us - then_us : 0u;
}

void svc_procev_live_now(svc_procev *p, svc_procev_live *out)
{
    procev_live_in in;
    uint64_t now_us = platform_steady_us(), now_qpc = qpc_now();
    const hist_sampler *s = p->sampler;
    uint32_t current = p->budget != NULL ? hist_budget_interval_s(p->budget) : 10u;
    memset(out, 0, sizeof *out);
    memset(&in, 0, sizeof in);
    in.running = p->ready && p->ctl.state == PEV_STATE_RUNNING && s != NULL;
    in.complete = s != NULL && s->etw_on;
    in.query_age_us = age_us(p->query_ok_us, now_us);
    in.thread_age_us = age_us(p->thread_ok_us, now_us);
    in.check_age_us = s == NULL || s->check_ok_qpc == 0u ? PROCEV_AGE_NEVER
                                                         : procev_ticks_us(s->check_ok_qpc, now_qpc, p->qpc_frequency);
    in.interval_s = s != NULL && s->check_ok_interval_s > current ? s->check_ok_interval_s : current;
    out->reason = procev_live(&in);
    out->complete_through_100ns = procev_complete_through_100ns(out->reason, wall_now());
    out->last_cross_check_100ns = s != NULL ? s->check_ok_wall : 0u;
    out->last_cross_check_qpc = s != NULL ? s->check_ok_qpc : 0u;
    if (out->reason == PROCEV_LIVE_YES) {
        uint64_t margin = PROCEV_COMPLETE_MARGIN_US / 1000u * p->qpc_frequency / 1000u; /* 5 s in ticks */
        out->complete_through_qpc = now_qpc > margin ? now_qpc - margin : 0u;
    }
}

void svc_procev_tool_status(void *ctx, tool_pev_status *out)
{
    svc_procev *p = ctx;
    svc_procev_live l;
    memset(out, 0, sizeof *out);
    svc_procev_live_now(p, &l);
    out->live = l.reason == PROCEV_LIVE_YES && l.complete_through_qpc != 0u;
    out->reason = out->live ? NULL : procev_live_text(l.reason);
    out->complete_through_qpc = out->live ? l.complete_through_qpc : 0u;
    out->complete_through_100ns = out->live ? l.complete_through_100ns : 0u;
    out->last_check_qpc = l.last_cross_check_qpc;
    out->last_check_100ns = l.last_cross_check_100ns;
    out->late_since_start = p->total.etw_delay.late;
}

/* "live 598 s of 600 (not live: 2 s no snapshot cross-check yet)"; then the counts start again. */
static void live_clause(svc_procev *p, char *buf, size_t cap)
{
    uint32_t all = 0, r;
    size_t n;
    int k;
    bool first = true;
    for (r = 0; r < PROCEV_LIVE_REASONS; r++) all += p->not_live_s[r];
    k = snprintf(buf, cap, "live %u s of %u", (unsigned)p->not_live_s[PROCEV_LIVE_YES], (unsigned)all);
    n = k > 0 ? (size_t)k : 0u;
    for (r = 1; r < PROCEV_LIVE_REASONS && n + 1u < cap; r++) {
        if (p->not_live_s[r] == 0u) continue;
        k = snprintf(buf + n, cap - n, "%s%u s %s", first ? " (not live: " : "; ", (unsigned)p->not_live_s[r],
                     procev_live_text((procev_live_reason)r));
        first = false;
        n += k > 0 ? (size_t)k : 0u;
    }
    if (!first && n + 1u < cap) (void)snprintf(buf + n, cap - n, ")");
    memset(p->not_live_s, 0, sizeof p->not_live_s);
}

/* The 10-minute clause (svc_procev.h). */
void svc_procev_describe(svc_procev *p, double span_s, char *buf, size_t cap)
{
    const svc_procev_counts *w = &p->window;
    char live[256];
    if (!p->ready) {
        (void)snprintf(buf, cap, "process events: not available");
        return;
    }
    live_clause(p, live, sizeof live);
    (void)snprintf(buf, cap,
                   "process events %s: %llu starts, %llu stops, %llu lost notices, %llu dropped (queue), %llu unsupported, "
                   "%llu malformed; session lost %lu events in all; ETW thread %.4f %% of one core, "
                   "into the ring %.4f %%; ETW delivery p50 %.2f s, p99 %.2f s, max %.2f s (%llu over 4 s, %llu late "
                   "over 5 s; %llu late since start); queue wait p50 %.2f s, p99 %.2f s, max %.2f s; %llu delivered "
                   "across a sleep (max %.2f s; %llu since start; not in the figures above); %s",
                   procev_state_name(p->ctl.state), (unsigned long long)w->starts, (unsigned long long)w->stops,
                   (unsigned long long)w->lost_markers, (unsigned long long)w->dropped, (unsigned long long)w->unsupported,
                   (unsigned long long)w->malformed, (unsigned long)p->total.events_lost,
                   span_s > 0.0 ? w->consumer_us / span_s / 1e4 : 0.0, span_s > 0.0 ? w->drain_us / span_s / 1e4 : 0.0,
                   (double)procev_delay_pct(&w->etw_delay, 50) / 1e6, (double)procev_delay_pct(&w->etw_delay, 99) / 1e6,
                   (double)w->etw_delay.max_us / 1e6, (unsigned long long)w->etw_delay.over_warn,
                   (unsigned long long)w->etw_delay.late, (unsigned long long)p->total.etw_delay.late,
                   (double)procev_delay_pct(&w->queue_wait, 50) / 1e6, (double)procev_delay_pct(&w->queue_wait, 99) / 1e6,
                   (double)w->queue_wait.max_us / 1e6, (unsigned long long)w->across_sleep,
                   (double)w->across_sleep_max_us / 1e6, (unsigned long long)p->total.across_sleep, live);
    memset(&p->window, 0, sizeof p->window);
}

void svc_procev_refresh(void *ctx)
{
    svc_procev *p = ctx;
    if (p != NULL && p->ready && p->ctl.state == PEV_STATE_RUNNING) {
        svc_procev_drain(p, p->log, p->budget);
    }
}
