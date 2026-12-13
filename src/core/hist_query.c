/*
 * hist_query.c - see hist_query.h.
 */
#include "core/hist_query.h"

#include <string.h>

bool hq_in_period(const hist_query *q, uint64_t qpc)
{
    return qpc + q->shift_qpc >= q->period_start_qpc && qpc + q->shift_qpc <= q->axis_now_qpc;
}

size_t hq_bucket_of(const hist_query *q, uint64_t qpc)
{
    uint64_t i = (qpc + q->shift_qpc - q->period_start_qpc) / q->bucket_qpc;
    return i < q->buckets ? (size_t)i : (size_t)q->buckets - 1u; /* `now` itself: the last */
}

/* ---- system readings ------------------------------------------------------------------- */

static void add_sys(hist_query *q, const hist_ring *r, size_t *rate_rows)
{
    size_t i;
    for (i = 0; i < r->sys.count; i++) {
        const hist_sys_row *row = hist_slots_at(&r->sys, i);
        hq_bucket *b;
        if (row == NULL || !hq_in_period(q, row->qpc)) {
            continue;
        }
        b = &q->bucket[hq_bucket_of(q, row->qpc)];
        if (b->mem_samples == 0 || row->available_bytes < b->available_min) {
            b->available_min = row->available_bytes;
        }
        b->mem_samples++;
        b->available_sum += (double)row->available_bytes;
        if (row->commit_bytes > b->commit_max) {
            b->commit_max = row->commit_bytes;
        }
        b->commit_limit = row->commit_limit_bytes;
        if (row->has_rates) {
            b->samples++;
            b->cpu_sum += (double)row->cpu_total_pct;
            b->kernel_sum += (double)row->cpu_kernel_pct;
            if ((double)row->cpu_total_pct > b->cpu_max) {
                b->cpu_max = (double)row->cpu_total_pct;
            }
            (*rate_rows)++;
        }
    }
}

/* ---- process snapshots ----------------------------------------------------------------- */

/* Add one top-list entry to the bucket's candidates (same pid and start time = same process). */
static void add_candidate(hq_top *c, size_t *n, size_t cap, const hist_top *t)
{
    size_t i;
    for (i = 0; i < *n; i++) {
        if (c[i].pid == t->pid && c[i].create_100ns == t->create_100ns) {
            break;
        }
    }
    if (i == *n) {
        if (*n == cap) {
            return; /* cannot happen: cap is every entry of every row */
        }
        memset(&c[i], 0, sizeof c[i]);
        c[i].pid = t->pid;
        c[i].create_100ns = t->create_100ns;
        memcpy(c[i].name, t->name, sizeof c[i].name);
        (*n)++;
    }
    c[i].a_sum += (double)t->a;
    c[i].b_sum += (double)t->b;
    if ((double)t->a > c[i].a_max) {
        c[i].a_max = (double)t->a;
    }
    c[i].samples++;
}

/* Move the top_n candidates by total into the bucket, largest first. */
static void finish_bucket(hq_bucket *b, hq_top *c, size_t n, uint32_t top_n, bool io)
{
    uint8_t k;
    for (k = 0; k < top_n && k < HQ_MAX_TOP && n > 0; k++) {
        size_t best = 0, i;
        double best_key = -1.0;
        for (i = 0; i < n; i++) {
            double key = io ? c[i].a_sum + c[i].b_sum : c[i].a_sum;
            if (key > best_key) {
                best_key = key;
                best = i;
            }
        }
        b->top[k] = c[best];
        c[best] = c[n - 1u]; /* remove it: the last candidate takes its place */
        n--;
    }
    b->top_count = k;
}

static wp_status add_procs(hist_query *q, const hist_ring *r, arena *a)
{
    size_t cap = (size_t)HIST_PROC_CAP * HQ_MAX_TOP, n = 0, i;
    size_t current = (size_t)-1; /* the bucket the candidates belong to */
    bool io = q->metric == HQ_IO;
    hq_top *c = arena_alloc(a, cap * sizeof *c);

    if (c == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < r->proc.count; i++) {
        const hist_proc_row *row = hist_slots_at(&r->proc, i);
        size_t bi, k;
        hq_bucket *b;
        if (row == NULL || !hq_in_period(q, row->qpc)) {
            continue;
        }
        if (row->interval_s > q->interval_max_s) {
            q->interval_max_s = row->interval_s;
        }
        if (!row->has_rates) {
            continue;
        }
        bi = hq_bucket_of(q, row->qpc);
        if (bi != current) { /* rows come oldest first, so buckets are filled in order */
            if (current != (size_t)-1) {
                finish_bucket(&q->bucket[current], c, n, q->top_n, io);
            }
            current = bi;
            n = 0;
        }
        b = &q->bucket[bi];
        b->process_samples++;
        if (row->interval_s > b->interval_max_s) {
            b->interval_max_s = row->interval_s;
        }
        if (q->metric == HQ_CPU) {
            for (k = 0; k < row->cpu_count && k < HIST_TOP_CPU; k++) add_candidate(c, &n, cap, &row->cpu[k]);
        } else if (io) {
            for (k = 0; k < row->io_count && k < HIST_TOP_IO; k++) add_candidate(c, &n, cap, &row->io[k]);
        }
    }
    if (current != (size_t)-1) {
        finish_bucket(&q->bucket[current], c, n, q->top_n, io);
    }
    return WP_OK;
}

/* ---- gaps ---------------------------------------------------------------------------------- */

static void add_gap(hist_query *q, uint64_t from, uint64_t to, uint8_t reason)
{
    if (from < q->period_start_qpc) from = q->period_start_qpc;
    if (to > q->axis_now_qpc) to = q->axis_now_qpc;
    if (to <= from) {
        return;
    }
    if (q->gap_count == HQ_MAX_GAPS) {
        q->gaps_cut = true;
        return;
    }
    q->gaps[q->gap_count].from_qpc = from;
    q->gaps[q->gap_count].to_qpc = to;
    q->gaps[q->gap_count].reason = reason;
    q->gap_count++;
}

static void add_gaps(hist_query *q, const hist_ring *r)
{
    uint64_t covered_from;
    size_t i;
    if (!r->started) {
        add_gap(q, q->period_start_qpc, q->axis_now_qpc, (uint8_t)HIST_GAP_SERVICE_STARTED);
        return;
    }
    /* Before this service process's first reading (a restart, or the delayed start). */
    add_gap(q, q->period_start_qpc, r->started_qpc + q->shift_qpc, (uint8_t)HIST_GAP_SERVICE_STARTED);
    /* Older than the ring still holds. */
    covered_from = r->started_qpc + q->shift_qpc;
    if (r->sys.overwritten > 0 && q->has_rows && q->oldest_qpc > covered_from) {
        add_gap(q, covered_from, q->oldest_qpc, (uint8_t)HIST_GAP_WRAPPED);
    }
    for (i = 0; i < r->gaps.count; i++) {
        const hist_gap *g = hist_slots_at(&r->gaps, i);
        if (g != NULL && g->to_qpc + q->shift_qpc > q->period_start_qpc && g->from_qpc + q->shift_qpc < q->axis_now_qpc) {
            add_gap(q, g->from_qpc + q->shift_qpc, g->to_qpc + q->shift_qpc, g->reason);
        }
    }
}

/* ---- the query ----------------------------------------------------------------------------- */

wp_status hist_query_run(const hist_ring *r, hist_query *q, arena *a)
{
    uint64_t span = (uint64_t)q->minutes_back * 60u * r->qpc_frequency;
    const hist_sys_row *first = hist_slots_at(&r->sys, 0), *newest = hist_slots_last(&r->sys);
    size_t rate_rows = 0, i;
    wp_status st;

    if (q->buckets == 0 || q->buckets > HQ_MAX_BUCKETS || q->minutes_back == 0 || q->top_n == 0 ||
        q->top_n > HQ_MAX_TOP || r->qpc_frequency == 0) {
        return WP_ERR_INVALID;
    }
    q->shift_qpc = q->now_qpc < span ? span - q->now_qpc : 0u;
    q->axis_now_qpc = q->now_qpc + q->shift_qpc;
    q->period_start_qpc = q->axis_now_qpc - span;
    q->bucket_qpc = span / q->buckets;
    if (q->bucket_qpc == 0) {
        q->bucket_qpc = 1;
    }
    memset(q->bucket, 0, sizeof q->bucket);
    for (i = 0; i < q->buckets; i++) {
        q->bucket[i].start_qpc = q->period_start_qpc + (uint64_t)i * q->bucket_qpc;
        q->bucket[i].end_qpc = i + 1u == q->buckets ? q->axis_now_qpc : q->bucket[i].start_qpc + q->bucket_qpc;
    }
    q->gap_count = 0;
    q->gaps_cut = false;
    q->event_count = 0;
    q->events_in_period = 0;
    q->matched = 0;
    q->run_count = 0;
    q->runs_total = 0;
    q->runs_omitted_processes = 0;
    q->after_starts = 0;
    q->after_exits = 0;
    q->interval_max_s = 0;
    q->has_rows = first != NULL && newest != NULL;
    q->oldest_qpc = first != NULL ? first->qpc + q->shift_qpc : 0u;
    q->newest_qpc = newest != NULL ? newest->qpc + q->shift_qpc : 0u;

    add_sys(q, r, &rate_rows);
    if ((st = add_procs(q, r, a)) != WP_OK) {
        return st;
    }
    add_gaps(q, r);
    if (q->metric == HQ_PROCESSES) {
        if ((st = hist_query_events(r, q, a)) != WP_OK) return st;
        hist_query_pev(r, q);
    }
    q->coverage_pct = span > 0 ? (double)rate_rows * (double)r->qpc_frequency / (double)span * 100.0 : 0.0;
    if (q->coverage_pct > 100.0) {
        q->coverage_pct = 100.0;
    }
    return WP_OK;
}
