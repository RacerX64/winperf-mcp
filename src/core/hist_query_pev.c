/*
 * hist_query_pev.c - the process-event part of a metric=processes query (hist_query.h; owner,
 * 2026-12-02, P1-3 and P3): the periods that overlap the period asked about, where its starts
 * and exits came from (etw, snapshots or mixed), how far back the events reach, how many were
 * lost at least, and which buckets' counts are exact. Pure.
 */
#include "core/hist_query.h"

#include <string.h>

/* `[a, b)` and `[c, d)` overlap by this much (0 if they do not). */
static uint64_t overlap(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    uint64_t lo = a > c ? a : c, hi = b < d ? b : d;
    return hi > lo ? hi - lo : 0u;
}

/* The query's axis for a ring QPC value. */
static uint64_t axis(const hist_query *q, uint64_t qpc) { return qpc + q->shift_qpc; }

static void periods(const hist_ring *r, hist_query *q, uint64_t *not_etw)
{
    size_t i;
    q->period_count = 0;
    q->periods_more = false;
    q->events_lost_at_least = 0;
    *not_etw = 0;
    for (i = 0; i < r->pev.count; i++) { /* oldest first */
        const hist_pev_period *p = hist_slots_at(&r->pev, i);
        hq_period *o;
        uint64_t from, to;
        if (p == NULL) continue;
        from = axis(q, p->from_qpc);
        to = p->to_qpc == 0u ? q->axis_now_qpc : axis(q, p->to_qpc);
        if (overlap(from, to, q->period_start_qpc, q->axis_now_qpc) == 0u && !(p->to_qpc == 0u && from <= q->axis_now_qpc)) {
            continue;
        }
        *not_etw += overlap(from, to, q->period_start_qpc, q->axis_now_qpc);
        if (p->kind == (uint8_t)HIST_PEV_LOSS) q->events_lost_at_least += p->count;
        if (q->period_count == HQ_MAX_PERIODS) { /* keep the newest: drop the oldest kept */
            memmove(&q->periods[0], &q->periods[1], (HQ_MAX_PERIODS - 1u) * sizeof q->periods[0]);
            q->period_count--;
            q->periods_more = true;
        }
        o = &q->periods[q->period_count++];
        memset(o, 0, sizeof *o);
        o->from_qpc = from;
        o->to_qpc = to;
        o->open = p->to_qpc == 0u;
        o->kind = p->kind;
        o->why = p->why;
        o->error = p->error;
        o->count = p->count;
        o->unread = p->unread;
        o->unread_start_version = p->unread_start_version;
        o->unread_stop_version = p->unread_stop_version;
    }
}

static bool overlaps_a_period(const hist_query *q, uint64_t from, uint64_t to)
{
    size_t i;
    for (i = 0; i < q->period_count; i++) {
        if (overlap(from, to, q->periods[i].from_qpc, q->periods[i].to_qpc) > 0u) return true;
    }
    /* A period dropped from the list (more than HQ_MAX_PERIODS) is older than every kept one:
     * anything before the oldest kept period is not known to be clean. */
    return q->periods_more && q->period_count > 0 && from < q->periods[0].from_qpc;
}

void hist_query_pev(const hist_ring *r, hist_query *q)
{
    uint64_t not_etw, from, limit, reach = 0;
    size_t i;
    periods(r, q, &not_etw);

    /* The events' reach (C3): the oldest process-event row the ring still holds. */
    q->has_etw_event = false;
    for (i = 0; i < r->events.count; i++) {
        const hist_event *e = hist_slots_at(&r->events, i);
        if (e != NULL && e->source == (uint8_t)HIST_SRC_ETW) {
            q->has_etw_event = true;
            q->oldest_event_qpc = axis(q, e->kind == (uint8_t)HIST_EV_STARTED ? e->seen_qpc : e->gone_qpc);
            break;
        }
    }

    /* The source over the part of the period the service covered. */
    from = r->started ? axis(q, r->started_qpc) : q->axis_now_qpc;
    if (from < q->period_start_qpc) from = q->period_start_qpc;
    if (not_etw == 0u) {
        q->source = (uint8_t)HQ_SRC_ETW;
    } else if (from >= q->axis_now_qpc || not_etw >= q->axis_now_qpc - from) {
        q->source = (uint8_t)HQ_SRC_SNAPSHOTS;
    } else {
        q->source = (uint8_t)HQ_SRC_MIXED;
    }

    /* Exact counts (P3-3): before the limit, after the service's start, within the reach when
     * the ring has dropped event rows, and clear of every non-ETW period. */
    limit = q->complete_through_qpc != 0u ? axis(q, q->complete_through_qpc)
            : q->last_check_qpc != 0u     ? axis(q, q->last_check_qpc)
                                          : 0u;
    if (r->events.overwritten > 0u) reach = q->has_etw_event ? q->oldest_event_qpc : q->axis_now_qpc;
    for (i = 0; i < q->buckets && i < HQ_MAX_BUCKETS; i++) {
        hq_bucket *b = &q->bucket[i];
        b->counts_exact = limit != 0u && b->end_qpc <= limit && r->started && b->start_qpc >= axis(q, r->started_qpc) &&
                          b->start_qpc >= reach && !overlaps_a_period(q, b->start_qpc, b->end_qpc);
    }
}
