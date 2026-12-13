/*
 * hist_budget.c - see hist_budget.h.
 */
#include "core/hist_budget.h"
#include "core/sched.h"

#include <string.h>

const uint32_t hist_budget_levels_s[HIST_BUDGET_LEVELS] = {10u, 15u, 20u, 30u};

void hist_budget_init(hist_budget *b, uint64_t now_us)
{
    memset(b, 0, sizeof *b);
    b->started_us = now_us;
    b->next_eval_us = now_us + HIST_BUDGET_WINDOW_US; /* nothing changes in the first 30 min */
    b->predicted_pct = -1.0;
}

/* Drop samples older than the window. */
static void expire(hist_budget *b, uint64_t now_us)
{
    while (b->count > 0 && now_us - b->samples[b->first].at_us > HIST_BUDGET_WINDOW_US) {
        b->first = (b->first + 1u) % HIST_BUDGET_CAP;
        b->count--;
    }
}

static void add(hist_budget *b, uint64_t now_us, uint8_t kind, double cost_us)
{
    size_t slot;
    expire(b, now_us);
    if (b->count == HIST_BUDGET_CAP) { /* full: the oldest goes, even inside the window */
        b->first = (b->first + 1u) % HIST_BUDGET_CAP;
        b->count--;
    }
    /* `%` (remainder) makes the index wrap around to 0 at the end of the array: a ring. */
    slot = (b->first + b->count) % HIST_BUDGET_CAP;
    b->samples[slot].at_us = now_us;
    b->samples[slot].cost_us = (float)(cost_us > 0.0 ? cost_us : 0.0);
    b->samples[slot].kind = kind;
    b->count++;
}

void hist_budget_add(hist_budget *b, uint64_t now_us, bool snapshot, double cost_us)
{
    add(b, now_us, snapshot ? (uint8_t)HIST_COST_SNAPSHOT : (uint8_t)HIST_COST_SYSTEM, cost_us);
}

void hist_budget_add_events(hist_budget *b, uint64_t now_us, double cost_us)
{
    add(b, now_us, (uint8_t)HIST_COST_EVENTS, cost_us);
}

/* The start of the window at `now_us`: 30 minutes back, or the start if younger. */
static uint64_t window_from(const hist_budget *b, uint64_t now_us)
{
    uint64_t from = now_us > HIST_BUDGET_WINDOW_US ? now_us - HIST_BUDGET_WINDOW_US : 0u;
    return from < b->started_us ? b->started_us : from;
}

double hist_budget_events_pct(const hist_budget *b, uint64_t now_us)
{
    uint64_t from = window_from(b, now_us);
    double us = 0.0, span_s = (double)(now_us - from) / 1e6;
    size_t i;
    for (i = 0; i < b->count; i++) {
        const hist_cost_sample *s = &b->samples[(b->first + i) % HIST_BUDGET_CAP];
        if (s->kind == HIST_COST_EVENTS && s->at_us >= from && s->at_us <= now_us) {
            us += (double)s->cost_us;
        }
    }
    return span_s > 0.0 ? us / span_s / 1e4 : 0.0;
}

double hist_budget_predict(const hist_budget *b, uint64_t now_us, uint32_t interval_s)
{
    double sys_us = 0.0, snap_us = 0.0, span_s;
    size_t i, snaps = 0;
    uint64_t from = window_from(b, now_us); /* a young service: as long as it has run */
    for (i = 0; i < b->count; i++) {
        const hist_cost_sample *s = &b->samples[(b->first + i) % HIST_BUDGET_CAP];
        if (s->at_us < from || s->at_us > now_us) {
            continue;
        }
        if (s->kind == HIST_COST_SNAPSHOT) {
            snap_us += (double)s->cost_us;
            snaps++;
        } else {
            sys_us += (double)s->cost_us; /* system reads and process events: per second */
        }
    }
    span_s = (double)(now_us - from) / 1e6;
    if (snaps == 0 || span_s <= 0.0 || interval_s == 0) {
        return -1.0;
    }
    /* microseconds per second -> percent of one core: divide by 1 000 000, times 100 */
    return (sys_us / span_s + (snap_us / (double)snaps) / (double)interval_s) / 1e4;
}

bool hist_budget_evaluate(hist_budget *b, uint64_t now_us)
{
    unsigned top = HIST_BUDGET_LEVELS - 1u;
    unsigned before = b->level;
    double cur, other;

    if (!sched_take(&b->next_eval_us, HIST_BUDGET_EVAL_US, now_us)) { /* every 60 s on a fixed grid */
        return false;
    }
    expire(b, now_us);
    cur = hist_budget_predict(b, now_us, hist_budget_levels_s[b->level]);
    if (cur < 0.0) {
        return false; /* no snapshot in the window yet */
    }
    if (cur > HIST_BUDGET_UP_PCT && b->level < top) {
        other = hist_budget_predict(b, now_us, hist_budget_levels_s[b->level + 1u]);
        if (other < cur) {
            b->level++;
        }
    } else if (cur <= HIST_BUDGET_UP_PCT && b->level > 0) {
        other = hist_budget_predict(b, now_us, hist_budget_levels_s[b->level - 1u]);
        if (other <= HIST_BUDGET_DOWN_PCT) {
            b->level--;
        }
    }
    b->predicted_pct = hist_budget_predict(b, now_us, hist_budget_levels_s[b->level]);
    b->over_budget = b->level == top && b->predicted_pct > HIST_BUDGET_UP_PCT;
    return b->level != before;
}

uint32_t hist_budget_interval_s(const hist_budget *b)
{
    return hist_budget_levels_s[b->level];
}
