/*
 * hist_sampler.c - see hist_sampler.h.
 */
#include "core/hist_sampler.h"

#include "core/hist_etw.h"

#include <string.h>

#include "core/proc_delta.h"
#include "core/sys_delta.h"

void hist_sampler_init(hist_sampler *s, hist_ring *ring)
{
    memset(s, 0, sizeof *s);
    s->ring = ring;
}

/* ---- gaps ------------------------------------------------------------------------------ */

/* A gap longer than this may take the "sleep coming" mark (Issue #29). A gap opened by a notice
 * while the PC is awake is closed by the next reading, about 1 s later; the 1 Hz schedule calls
 * a reading late at over 2 s, so a gap over 2 s means time passed without readings. */
#define SLEEP_MIN_QPC(freq) (2u * (freq))

/* Open a gap at the last reading; the next reading closes it. Its reason is the notice's; the
 * "sleep coming" mark is left alone here and taken only by the resume notice or when the gap
 * closes longer than 2 s (hist_sampler_sys). Taking it at the open was the v0.7.0 rule, and a
 * time-zone refresh 4 ms after the suspend notice took the label from the real sleep. */
static void open_gap(hist_sampler *s, hist_gap_reason reason)
{
    const hist_sys_row *last = hist_slots_last(&s->ring->sys);
    s->have_sys = false;
    s->proc_rates_ok = false;
    if (s->gap_open || last == NULL) {
        return; /* already open (Fast Startup's later events), or nothing yet */
    }
    s->gap_open = true;
    memset(&s->pending, 0, sizeof s->pending);
    s->pending.from_qpc = last->qpc;
    s->pending.from_wall_100ns = last->wall_100ns;
    s->pending.reason = (uint8_t)reason;
}

void hist_sampler_break(hist_sampler *s, hist_gap_reason reason)
{
    open_gap(s, reason);
}

/*
 * The suspend notice comes before the sleep, and the PC may run on for seconds after it
 * (3 s on 2026-11-30: the gap opened at the notice was closed by the next reading, and the
 * real sleep was then labelled clock_changed by the wake's time-change notice). So the
 * notice opens nothing: it marks a sleep as coming, and the readings until the real sleep
 * stay valid.
 */
void hist_sampler_suspending(hist_sampler *s)
{
    s->sleep_coming = true;
}

/* The resume notice. A marked sleep not yet taken is this one: the open gap (the wake's clock
 * change, as in Fast Startup) becomes `sleep`; with no gap open (no clock change, no late reading
 * yet), the sleep starts at the last reading before it. */
void hist_sampler_resumed(hist_sampler *s)
{
    s->wake_wait = true;
    if (s->sleep_coming) {
        s->sleep_coming = false;
        if (s->gap_open) {
            s->pending.reason = (uint8_t)HIST_GAP_SLEEP;
        } else {
            open_gap(s, HIST_GAP_SLEEP);
        }
    }
}

/* Store a gap. A sleep, or readings late enough to be one, holds back the next cross-check
 * (wake_wait, hist_sampler.h). */
static void push_gap(hist_sampler *s, const hist_gap *g)
{
    hist_gap *slot = hist_slots_push(&s->ring->gaps);
    *slot = *g;
    if (g->reason == (uint8_t)HIST_GAP_SLEEP || g->reason == (uint8_t)HIST_GAP_LATE_TICKS) {
        s->wake_wait = true;
    }
}

/* ---- system rows (each second) ---------------------------------------------------------- */

/* sys_delta works on sys_snapshot; copy in the fields it reads. */
static void as_snapshot(const sampler_sys *in, sys_snapshot *out)
{
    memset(out, 0, sizeof *out);
    out->qpc = in->qpc;
    out->qpc_frequency = in->qpc_frequency;
    out->system_time_100ns = in->system_time_100ns;
    out->idle_100ns = in->idle_100ns;
    out->kernel_100ns = in->kernel_100ns;
    out->user_100ns = in->user_100ns;
    out->logical_processors = in->logical_processors;
}

void hist_sampler_sys(hist_sampler *s, const sampler_sys *now)
{
    hist_ring *r = s->ring;
    hist_sys_row *row;

    if (!r->started) {
        r->started = true;
        r->started_qpc = now->qpc;
        r->started_wall_100ns = now->system_time_100ns;
    }
    if (s->gap_open) {
        s->pending.to_qpc = now->qpc;
        s->pending.to_wall_100ns = now->system_time_100ns;
        if (s->sleep_coming && now->qpc - s->pending.from_qpc > SLEEP_MIN_QPC(now->qpc_frequency)) {
            s->pending.reason = (uint8_t)HIST_GAP_SLEEP; /* time passed without readings: the sleep */
            s->sleep_coming = false;
        }
        push_gap(s, &s->pending);
        s->gap_open = false;
    } else if (s->have_sys && now->qpc - s->last_sys.qpc > 2u * now->qpc_frequency) {
        /* Late: a freeze, or a sleep whose notice did not arrive. Either way no rate. */
        hist_gap g;
        memset(&g, 0, sizeof g);
        g.from_qpc = s->last_sys.qpc;
        g.from_wall_100ns = s->last_sys.system_time_100ns;
        g.to_qpc = now->qpc;
        g.to_wall_100ns = now->system_time_100ns;
        /* A late reading after a suspend notice is the sleep itself. */
        g.reason = (uint8_t)(s->sleep_coming ? HIST_GAP_SLEEP : HIST_GAP_LATE_TICKS);
        s->sleep_coming = false;
        push_gap(s, &g);
        s->have_sys = false;
        s->proc_rates_ok = false;
    }

    row = hist_slots_push(&r->sys);
    row->qpc = now->qpc;
    row->wall_100ns = now->system_time_100ns;
    row->available_bytes = now->available_bytes;
    row->commit_bytes = now->commit_bytes;
    row->commit_limit_bytes = now->commit_limit_bytes;
    if (s->have_sys) {
        sys_snapshot a, b;
        sys_delta d;
        as_snapshot(&s->last_sys, &a);
        as_snapshot(now, &b);
        if (sys_delta_compute(&a, &b, &d) == WP_OK && d.rates_valid && !d.counters_went_backwards) {
            row->has_rates = 1;
            row->cpu_total_pct = (float)d.cpu_total_pct;
            row->cpu_kernel_pct = (float)d.cpu_kernel_pct;
        }
    }
    s->last_sys = *now;
    s->have_sys = true;
}

/* ---- process rows (each process interval) -------------------------------------------------- */

/* Insert `r` into the list top[0..count-1] (largest key first, at most n entries), copying
 * its figures into the row itself, so no pointer outlives this snapshot. Returns the new
 * count. Each entry is a small struct, so moving entries down the list by plain assignment
 * (`top[pos] = top[pos - 1]` copies the whole struct) is cheap at 5 entries. */
static uint8_t top_insert(hist_top *top, double *keys, uint8_t count, uint8_t n,
                          const proc_rate *r, double key, double a, double b)
{
    uint8_t pos = count < n ? count : n;
    if (key <= 0.0 || (pos == n && key <= keys[n - 1u])) {
        return count; /* idle processes are not "top" of anything */
    }
    if (pos == n) {
        pos = (uint8_t)(n - 1u);
    } else {
        count++;
    }
    while (pos > 0 && keys[pos - 1u] < key) {
        top[pos] = top[pos - 1u];
        keys[pos] = keys[pos - 1u];
        pos--;
    }
    top[pos].pid = r->proc->pid;
    top[pos].create_100ns = r->proc->create_time_100ns;
    hist_copy_name(top[pos].name, r->proc->name);
    top[pos].a = (float)a;
    top[pos].b = (float)b;
    keys[pos] = key;
    return count;
}

static void pick_tops(hist_proc_row *row, const proc_delta *d)
{
    double kc[HIST_TOP_CPU] = {0}, ki[HIST_TOP_IO] = {0};
    uint8_t nc = 0, ni = 0;
    size_t k;
    for (k = 0; k < d->rate_count; k++) {
        const proc_rate *r = &d->rates[k];
        if (r->status == PROC_NO_BASELINE || r->proc->pid == 0) {
            continue; /* no rate, or the Idle process (never ranked, Phase 3) */
        }
        nc = top_insert(row->cpu, kc, nc, HIST_TOP_CPU, r, r->cpu_pct_of_one_core,
                        r->cpu_pct_of_one_core, r->has_hottest ? r->hottest_thread_pct : 0.0);
        ni = top_insert(row->io, ki, ni, HIST_TOP_IO, r, r->io_read_bytes_per_s + r->io_write_bytes_per_s,
                        r->io_read_bytes_per_s, r->io_write_bytes_per_s);
    }
    row->cpu_count = nc;
    row->io_count = ni;
}

/* The name of `child`'s parent in snapshot `s`, or "" if it is not there. A pid alone is not
 * enough: Windows reuses pids, so the parent must also be older than the child. */
static const char *parent_name(const proc_snapshot *s, uint32_t ppid, uint64_t child_create)
{
    size_t lo = 0, hi = s->proc_count;
    /* binary search: procs are sorted by pid, then create time */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (s->procs[mid].pid < ppid) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    for (; lo < s->proc_count && s->procs[lo].pid == ppid; lo++) {
        if (s->procs[lo].create_time_100ns <= child_create) {
            return s->procs[lo].name;
        }
    }
    return "";
}

static void add_event(hist_sampler *s, hist_event_kind kind, const proc_entry *p, const proc_snapshot *named_in,
                      const proc_snapshot *now, uint32_t seq, size_t *budget)
{
    hist_event *e;
    if (*budget == 0) {
        s->events_dropped++;
        return;
    }
    (*budget)--;
    e = hist_slots_push(&s->ring->events);
    e->kind = (uint8_t)kind;
    e->seq = seq;
    e->pid = p->pid;
    e->parent_pid = p->parent_pid;
    e->create_100ns = p->create_time_100ns;
    hist_copy_name(e->name, p->name);
    hist_copy_name(e->parent_name, parent_name(named_in, p->parent_pid, p->create_time_100ns));
    if (kind == HIST_EV_STARTED) {
        e->seen_qpc = now->qpc;
        e->seen_wall_100ns = now->system_time_100ns;
    } else {
        e->seen_qpc = s->last_proc.qpc;
        e->seen_wall_100ns = s->last_proc.system_time_100ns;
        e->gone_qpc = now->qpc;
        e->gone_wall_100ns = now->system_time_100ns;
    }
}

wp_status hist_sampler_procs(hist_sampler *s, const proc_snapshot *now, uint32_t interval_s, arena *scratch)
{
    hist_proc_row *row;
    proc_delta d;
    bool have_delta = false, rates_ok = false;
    size_t k, budget = HIST_EVENTS_PER_SNAPSHOT;
    wp_status st;

    memset(&d, 0, sizeof d); /* only read when have_delta, but the compiler cannot see that */
    if (s->have_proc) {
        uint32_t nominal = interval_s > s->last_proc_interval_s ? interval_s : s->last_proc_interval_s;
        bool late = now->qpc - s->last_proc.qpc > 2u * (uint64_t)nominal * now->qpc_frequency;
        st = proc_delta_compute(&s->last_proc, now, scratch, &d);
        if (st == WP_ERR_NOMEM) {
            return st;
        }
        have_delta = st == WP_OK; /* WP_ERR_INVALID: the processor count changed; a baseline */
        rates_ok = have_delta && s->proc_rates_ok && d.rates_valid && !late;
    }

    s->seq++;
    row = hist_slots_push(&s->ring->proc);
    row->qpc = now->qpc;
    row->wall_100ns = now->system_time_100ns;
    row->seq = s->seq;
    row->interval_s = (uint16_t)interval_s;
    if (have_delta) {
        row->window_100ns = d.window_100ns;
        if (rates_ok) {
            row->has_rates = 1;
            pick_tops(row, &d);
        }
        /* Starts and exits from the snapshots, unless the process-event session covered the
         * whole interval (hist_etw.h; its cross-check may find a loss here and end that). A
         * process the session recorded is left to it whenever it runs. */
        bool covered, check;
        s->proc_interval_s = interval_s;
        hist_etw_snapshot(s, now, &d);
        covered = s->etw_on && s->etw_transition <= 1u;
        check = s->etw_running || s->etw_transition > 0u;
        for (k = 0; k < d.rate_count && !covered; k++) {
            const proc_entry *p = d.rates[k].proc;
            if (d.rates[k].status == PROC_STARTED &&
                !(check && hist_etw_recorded(s, HIST_EV_STARTED, p->pid, p->create_time_100ns))) {
                add_event(s, HIST_EV_STARTED, p, now, now, s->seq, &budget);
            }
        }
        for (k = 0; k < d.exited_count && !covered; k++) {
            const proc_entry *p = d.exited[k];
            if (!(check && hist_etw_recorded(s, HIST_EV_EXITED, p->pid, p->create_time_100ns))) {
                add_event(s, HIST_EV_EXITED, p, &s->last_proc, now, s->seq - 1u, &budget);
            }
        }
    }
    if (s->etw_transition > 0u) {
        s->etw_transition--;
    }
    s->last_proc = *now;
    s->last_proc_interval_s = interval_s;
    s->have_proc = true;
    s->proc_rates_ok = true; /* this snapshot is the baseline for the next */
    return WP_OK;
}
