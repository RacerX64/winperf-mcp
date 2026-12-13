/*
 * hist_query_events.c - the process list of a metric=processes query (hist_query.h; TOOLS.md
 * section 12): every process that started or exited in the listing period, merged by identity
 * (pid + create time), then runs of repeated short-lived processes (owner, 2026-12-03, A1;
 * schema 5) and the newest of the rest. Every start and exit is also counted in its bucket,
 * listed or not, matching `name` or not, so a cut list never reads as "that is all". Pure.
 *
 * C note: `qsort` (stdlib.h) sorts an array in place given the element size and a compare
 * function that returns <0, 0 or >0; it allocates nothing. The compare functions below get
 * `const void *` pointers to two elements and cast them back to the element type.
 */
#include "core/hist_query.h"
#include "core/hist_name.h"

#include <stdlib.h>
#include <string.h>

/* One process, merged from its rows (a start row, an exit row, or an ETW row with both). */
typedef struct proc_rec {
    uint32_t pid, parent_pid;
    uint64_t create_100ns;
    const char *name, *parent_name;
    bool name_cut;              /* hist_event_name_cut of the row the name came from */
    bool start_seen, start_exact, start_listed; /* listed: its start lies in the listing period */
    bool exited, exit_exact, has_exit_code, in_run;
    uint32_t exit_code;
    uint64_t exited_after_qpc, exited_before_qpc; /* on the query's axis */
    uint64_t exit_100ns;
    uint32_t start_seq, exit_seq;
} proc_rec;

typedef struct recs {
    proc_rec *v;
    size_t n;
    uint32_t *map;              /* (pid, create) -> index + 1, linear probing; 0 is empty */
    size_t cap;
} recs;

static size_t slot_of(const recs *rs, uint32_t pid, uint64_t create)
{
    size_t i = (size_t)((create ^ ((uint64_t)pid * 0x9E3779B97F4A7C15ull)) % rs->cap);
    while (rs->map[i] != 0u) {
        const proc_rec *p = &rs->v[rs->map[i] - 1u];
        if (p->pid == pid && p->create_100ns == create) break;
        i = (i + 1u) % rs->cap;
    }
    return i;
}

/* Listing period: the period's start to list_until (B1); the buckets end earlier, at axis_now. */
static bool in_list(const hist_query *q, uint64_t qpc, uint64_t until_axis)
{
    return qpc + q->shift_qpc >= q->period_start_qpc && qpc + q->shift_qpc <= until_axis;
}

/* Count every start and exit: in its bucket, or after the buckets' end (B1). */
static void count_row(hist_query *q, const hist_event *e, bool has_start, bool has_exit, uint64_t until_axis)
{
    if (has_start) {
        if (hq_in_period(q, e->seen_qpc)) q->bucket[hq_bucket_of(q, e->seen_qpc)].starts++;
        else if (in_list(q, e->seen_qpc, until_axis)) q->after_starts++;
    }
    if (has_exit) {
        if (hq_in_period(q, e->gone_qpc)) q->bucket[hq_bucket_of(q, e->gone_qpc)].exits++;
        else if (in_list(q, e->gone_qpc, until_axis)) q->after_exits++;
    }
}

static void merge_row(const hist_query *q, proc_rec *o, const hist_event *e, bool has_start, bool has_exit,
                      uint64_t until_axis)
{
    bool etw = e->source == (uint8_t)HIST_SRC_ETW;
    if (has_start) {
        o->start_seen = true;
        o->start_exact = etw;
        o->start_listed = in_list(q, e->seen_qpc, until_axis);
        o->start_seq = e->seq;
        if (e->parent_pid != 0u) o->parent_pid = e->parent_pid; /* known at its start */
        if (e->parent_name[0] != '\0') o->parent_name = e->parent_name;
        if (o->name_cut && !hist_event_name_cut(e)) { /* a start row names it in full */
            o->name = e->name;
            o->name_cut = false;
        }
    }
    if (has_exit) {
        o->exited = true;
        o->exit_exact = etw;
        /* ETW: the exact exit time; snapshots: after the last one with it, before the next. */
        o->exited_after_qpc = (etw ? e->gone_qpc : e->seen_qpc) + q->shift_qpc;
        o->exited_before_qpc = e->gone_qpc + q->shift_qpc;
        o->exit_100ns = etw ? e->gone_wall_100ns : 0u;
        o->has_exit_code = e->has_exit_code != 0u;
        o->exit_code = e->exit_code;
        o->exit_seq = e->kind == (uint8_t)HIST_EV_EXITED ? e->seq : e->exit_seq;
    }
}

/* Newest row first, so the records come out in order of latest activity (the list's order). */
static void gather(const hist_ring *r, hist_query *q, recs *rs, uint64_t until_axis)
{
    size_t i;
    for (i = r->events.count; i-- > 0;) {
        const hist_event *e = hist_slots_at(&r->events, i);
        bool has_start, has_exit;
        size_t slot;
        if (e == NULL) continue;
        has_start = e->kind == (uint8_t)HIST_EV_STARTED;
        has_exit = e->kind == (uint8_t)HIST_EV_EXITED || e->exited != 0u;
        count_row(q, e, has_start, has_exit, until_axis);
        /* `name`: only matching processes are listed (owner, 2026-12-03). */
        slot = slot_of(rs, e->pid, e->create_100ns);
        /* A possibly cut exit-only name matches on its 14 characters (owner's E3, Issue #39); a
         * process it selected takes its older rows too, so a start row can name it in full. */
        if (q->name[0] != '\0' && rs->map[slot] == 0u && !hist_name_selects(e, q->name)) continue;
        if (rs->map[slot] == 0u) {
            proc_rec *o;
            if (!((has_start && in_list(q, e->seen_qpc, until_axis)) || (has_exit && in_list(q, e->gone_qpc, until_axis)))) {
                continue;
            }
            o = &rs->v[rs->n];
            memset(o, 0, sizeof *o);
            o->pid = e->pid;
            o->parent_pid = e->parent_pid;
            o->create_100ns = e->create_100ns;
            o->name = e->name;
            o->name_cut = hist_event_name_cut(e);
            o->parent_name = e->parent_name;
            rs->map[slot] = (uint32_t)++rs->n;
        }
        merge_row(q, &rs->v[rs->map[slot] - 1u], e, has_start, has_exit, until_axis);
    }
}

/* ---- runs (A1) ------------------------------------------------------------------------------ */

/* A run candidate, sorted by name, parent name and start; it carries what the compare needs,
 * because qsort's compare function gets only the two elements (no context argument in C17). */
typedef struct member {
    const char *name, *parent_name;
    uint64_t create_100ns;
    uint32_t rec;               /* index into recs.v */
} member;

static int by_group(const void *pa, const void *pb)
{
    const member *a = pa, *b = pb;
    int c = strcmp(a->name, b->name);
    if (c == 0) c = strcmp(a->parent_name, b->parent_name);
    if (c == 0) c = a->create_100ns < b->create_100ns ? -1 : a->create_100ns > b->create_100ns ? 1 : 0;
    return c;
}

static int by_double(const void *pa, const void *pb)
{
    double a = *(const double *)pa, b = *(const double *)pb;
    return a < b ? -1 : a > b ? 1 : 0;
}

static int by_u32(const void *pa, const void *pb)
{
    uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
    return a < b ? -1 : a > b ? 1 : 0;
}

/* Largest count first; equal counts, the newest last start first. */
static int by_count(const void *pa, const void *pb)
{
    const hq_run *a = pa, *b = pb;
    if (a->count != b->count) return a->count > b->count ? -1 : 1;
    return a->last_100ns > b->last_100ns ? -1 : a->last_100ns < b->last_100ns ? 1 : 0;
}

static double median(double *v, size_t n)
{
    qsort(v, n, sizeof v[0], by_double);
    return n % 2u == 1u ? v[n / 2u] : (v[n / 2u - 1u] + v[n / 2u]) / 2.0;
}

static bool eligible(const proc_rec *p)
{
    return p->start_seen && p->start_exact && p->start_listed && p->exited && p->exit_exact && p->exit_100ns != 0u &&
           p->exit_100ns >= p->create_100ns && p->exit_100ns - p->create_100ns <= HQ_RUN_LIFE_100NS;
}

/* The run of members m[0..n-1] (sorted by start). `d` and `u` are scratch of n entries. */
static void make_run(const recs *rs, const member *m, size_t n, double *d, uint32_t *u, hq_run *run)
{
    size_t i, distinct = 0;
    memset(run, 0, sizeof *run);
    run->name = rs->v[m[0].rec].name;
    run->parent_name = rs->v[m[0].rec].parent_name;
    run->count = (uint32_t)n;
    run->first_100ns = rs->v[m[0].rec].create_100ns;
    run->last_100ns = rs->v[m[n - 1u].rec].create_100ns;
    for (i = 0; i + 1u < n; i++) {
        d[i] = (double)(rs->v[m[i + 1u].rec].create_100ns - rs->v[m[i].rec].create_100ns) / 1e7;
    }
    run->every_s_median = median(d, n - 1u);
    for (i = 0; i < n; i++) d[i] = (double)(rs->v[m[i].rec].exit_100ns - rs->v[m[i].rec].create_100ns) / 1e4;
    run->life_ms_median = median(d, n);
    run->life_ms_min = d[0];
    run->life_ms_max = d[n - 1u];
    for (i = 0; i < n; i++) u[i] = rs->v[m[i].rec].parent_pid;
    qsort(u, n, sizeof u[0], by_u32);
    for (i = 0; i < n; i++) if (i == 0 || u[i] != u[i - 1u]) distinct++;
    run->parent_pids = (uint32_t)distinct;
    run->parent_pid = distinct == 1u ? u[0] : 0u;
    /* Exit codes: sorted, then each value's count; keep the HQ_RUN_CODES largest counts. */
    for (i = 0; i < n; i++) {
        u[i] = rs->v[m[i].rec].exit_code;
        if (u[i] != 0u) run->nonzero++;
    }
    qsort(u, n, sizeof u[0], by_u32);
    for (i = 0; i < n;) {
        size_t j = i, k;
        hq_code_count c;
        while (j < n && u[j] == u[i]) j++;
        c.code = u[i];
        c.count = (uint32_t)(j - i);
        /* insert into the top list, largest count first (equal counts: the smaller code first) */
        for (k = run->code_count; k > 0 && run->codes[k - 1u].count < c.count; k--) {
            if (k < HQ_RUN_CODES) run->codes[k] = run->codes[k - 1u];
        }
        if (k < HQ_RUN_CODES) {
            run->codes[k] = c;
            if (run->code_count < HQ_RUN_CODES) run->code_count++;
        }
        i = j;
    }
    run->codes_more = run->count;
    for (i = 0; i < run->code_count; i++) run->codes_more -= run->codes[i].count;
}

static wp_status find_runs(hist_query *q, recs *rs, arena *a)
{
    member *m = arena_alloc(a, (rs->n + 1u) * sizeof *m);
    uint32_t *u = arena_alloc(a, (rs->n + 1u) * sizeof *u);
    double *d = arena_alloc(a, (rs->n + 1u) * sizeof *d);
    hq_run *all = arena_alloc(a, (rs->n / HQ_RUN_MIN + 1u) * sizeof *all);
    size_t n = 0, i, runs = 0;
    if (m == NULL || u == NULL || d == NULL || all == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < rs->n; i++) {
        if (eligible(&rs->v[i])) {
            m[n].name = rs->v[i].name;
            m[n].parent_name = rs->v[i].parent_name;
            m[n].create_100ns = rs->v[i].create_100ns;
            m[n].rec = (uint32_t)i;
            n++;
        }
    }
    qsort(m, n, sizeof m[0], by_group);
    for (i = 0; i < n;) {
        size_t j = i + 1u, k;
        while (j < n && strcmp(m[j].name, m[i].name) == 0 && strcmp(m[j].parent_name, m[i].parent_name) == 0) {
            j++;
        }
        if (j - i >= HQ_RUN_MIN) {
            make_run(rs, &m[i], j - i, d, u, &all[runs++]);
            for (k = i; k < j; k++) rs->v[m[k].rec].in_run = true;
        }
        i = j;
    }
    qsort(all, runs, sizeof all[0], by_count);
    q->runs_total = runs;
    for (i = 0; i < runs; i++) {
        size_t limit = q->max_runs != 0u && q->max_runs < HQ_MAX_RUNS ? q->max_runs : HQ_MAX_RUNS;
        if (i < limit) q->runs[q->run_count++] = all[i];
        else q->runs_omitted_processes += all[i].count;
    }
    return WP_OK;
}

/* ---- the list ------------------------------------------------------------------------------- */

static void list_rest(hist_query *q, const recs *rs, const hist_ring *r)
{
    const hist_proc_row *last = hist_slots_last(&r->proc);
    /* The caller's max_rows, within the 30 entries runs and rows share (owner's H1 and H2). */
    size_t room = HQ_MAX_EVENTS - q->run_count, i;
    size_t want = q->max_rows != 0u && q->max_rows < HQ_MAX_EVENTS ? q->max_rows : HQ_MAX_EVENTS;
    size_t cap = want < room ? want : room;
    for (i = 0; i < rs->n; i++) {
        const proc_rec *p = &rs->v[i];
        hq_event *o;
        if (p->in_run) continue;
        q->events_in_period++;
        if (q->event_count >= cap) continue;
        o = &q->events[q->event_count++];
        memset(o, 0, sizeof *o);
        o->pid = p->pid;
        o->parent_pid = p->parent_pid;
        o->create_100ns = p->create_100ns;
        memcpy(o->name, p->name, sizeof o->name);
        o->name_cut = p->name_cut;
        memcpy(o->parent_name, p->parent_name, sizeof o->parent_name);
        o->start_seen = p->start_seen;
        o->start_exact = p->start_exact;
        o->exited = p->exited;
        o->exit_exact = p->exit_exact;
        o->has_exit_code = p->has_exit_code;
        o->exit_code = p->exit_code;
        o->exited_after_qpc = p->exited_after_qpc;
        o->exited_before_qpc = p->exited_before_qpc;
        o->exit_100ns = p->exit_100ns;
        if (!p->start_seen) {
            o->seen_samples = -1;
        } else if (p->exited) {
            /* An ETW process can live between two snapshots: in none of them (0). */
            o->seen_samples = p->exit_seq + 1u >= p->start_seq ? (int32_t)(p->exit_seq + 1u - p->start_seq) : 0;
        } else {
            o->seen_samples = last != NULL && last->seq >= p->start_seq ? (int32_t)(last->seq - p->start_seq + 1u) : -1;
        }
    }
}

wp_status hist_query_events(const hist_ring *r, hist_query *q, arena *a)
{
    uint64_t until_axis = (q->list_until_qpc != 0u && q->list_until_qpc > q->now_qpc ? q->list_until_qpc : q->now_qpc) +
                          q->shift_qpc;
    recs rs;
    rs.n = 0;
    rs.cap = r->events.count * 2u + 1u;
    rs.v = arena_alloc(a, (r->events.count + 1u) * sizeof *rs.v);
    rs.map = arena_alloc(a, rs.cap * sizeof *rs.map);
    if (rs.v == NULL || rs.map == NULL) return WP_ERR_NOMEM;
    memset(rs.map, 0, rs.cap * sizeof *rs.map);
    gather(r, q, &rs, until_axis);
    if (q->name[0] != '\0') { /* a cut row matched on 14 characters, then named in full by its start */
        size_t i, k = 0;
        for (i = 0; i < rs.n; i++) {
            if (rs.v[i].name_cut || hist_name_equal(rs.v[i].name, q->name)) rs.v[k++] = rs.v[i];
        }
        rs.n = k;
    }
    q->matched = rs.n;
    if (q->coalesce) {
        wp_status st = find_runs(q, &rs, a);
        if (st != WP_OK) return st;
    }
    list_rest(q, &rs, r);
    /* A cut is the server's only when the shared 30 entries, not the caller's max_rows, stopped it. */
    q->events_server_cut = q->event_count < q->events_in_period && q->event_count < (q->max_rows != 0u ? q->max_rows : HQ_MAX_EVENTS);
    return WP_OK;
}
