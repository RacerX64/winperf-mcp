/*
 * hist_etw.c - see hist_etw.h.
 */
#include "core/hist_etw.h"
#include "core/hist_etw_index.h"

#include <string.h>

/* How far back an ETW event looks for a snapshot row of the same process, while both sources
 * may hold it (two snapshots hold at most 2 x HIST_EVENTS_PER_SNAPSHOT such rows). */
#define SNAPSHOT_LOOKBACK (2u * HIST_EVENTS_PER_SNAPSHOT)

/* ---- the periods -------------------------------------------------------------------------- */

/* The open period (to_qpc 0) is always the newest, if there is one. */
static hist_pev_period *open_period(const hist_sampler *s)
{
    hist_pev_period *p = hist_slots_last(&s->ring->pev);
    return p != NULL && p->to_qpc == 0u ? p : NULL;
}

static void close_period(hist_sampler *s, uint64_t qpc, uint64_t wall)
{
    hist_pev_period *p = open_period(s);
    if (p != NULL) {
        p->to_qpc = qpc != 0u ? qpc : 1u; /* 0 means open */
        p->to_wall_100ns = wall;
    }
}

static hist_pev_period *start_period(hist_sampler *s, hist_pev_kind kind, uint64_t qpc, uint64_t wall)
{
    hist_pev_period *p;
    close_period(s, qpc, wall);
    p = hist_slots_push(&s->ring->pev);
    p->kind = (uint8_t)kind;
    p->from_qpc = qpc;
    p->from_wall_100ns = wall;
    return p;
}

/* The session stops or starts being the complete source. */
static void set_on(hist_sampler *s, bool on, uint64_t qpc, uint64_t wall)
{
    if (s->etw_on != on) {
        s->etw_on = on;
        s->etw_transition = 2u;
        s->pending_n = 0;
        s->check_ok_qpc = 0u; /* a new stretch as the source needs its own passing cross-check */
        s->check_ok_wall = 0u;
        if (on) {
            s->etw_since_wall = wall;
            s->etw_since_qpc = qpc;
        }
    }
}

void hist_etw_set_state(hist_sampler *s, hist_etw_state state, uint32_t error, uint64_t qpc, uint64_t wall_100ns)
{
    hist_pev_period *p = open_period(s);
    if (state == HIST_ETW_RUNNING) {
        if (!s->etw_running) {
            s->etw_running = true;
            if (p != NULL && p->kind != (uint8_t)HIST_PEV_LOSS) {
                close_period(s, qpc, wall_100ns); /* switched on, or started after a failure */
            }
            set_on(s, open_period(s) == NULL, qpc, wall_100ns);
        }
        return;
    }
    s->etw_running = false;
    set_on(s, false, qpc, wall_100ns);
    if (p == NULL || p->kind != (uint8_t)(state == HIST_ETW_DISABLED ? HIST_PEV_DISABLED : HIST_PEV_FAILED) ||
        (state == HIST_ETW_FAILED && p->error != error)) {
        p = start_period(s, state == HIST_ETW_DISABLED ? HIST_PEV_DISABLED : HIST_PEV_FAILED, qpc, wall_100ns);
        p->error = state == HIST_ETW_FAILED ? error : 0u;
    }
}

/* A loss seen at `qpc`; a new LOSS period starts at `from_qpc` (earlier for a failed
 * cross-check: the whole stretch since the last passing one is unverified). */
static void loss_from(hist_sampler *s, uint8_t why, uint32_t count, uint64_t from_qpc, uint64_t from_wall,
                      uint64_t qpc, uint64_t wall_100ns)
{
    hist_pev_period *p = open_period(s);
    if (!s->etw_running) {
        return; /* a DISABLED or FAILED period already says snapshots cover this time */
    }
    if (p == NULL || p->kind != (uint8_t)HIST_PEV_LOSS) {
        p = start_period(s, HIST_PEV_LOSS, from_qpc, from_wall);
    }
    p->why = (uint8_t)(p->why | why);
    p->count = p->count + count >= p->count ? p->count + count : UINT32_MAX; /* saturate */
    s->loss_last_qpc = qpc;
    set_on(s, false, qpc, wall_100ns);
}

void hist_etw_loss(hist_sampler *s, uint8_t why, uint32_t count, uint64_t qpc, uint64_t wall_100ns)
{
    loss_from(s, why, count, qpc, wall_100ns, qpc, wall_100ns);
}

void hist_etw_unread(hist_sampler *s, uint16_t id, uint8_t version, uint64_t qpc, uint64_t wall_100ns)
{
    hist_pev_period *p;
    uint8_t bit;
    uint8_t *slot;
    if (id != 1u && id != 2u) {
        return;
    }
    hist_etw_loss(s, (uint8_t)HIST_LOSS_UNSUPPORTED, 1u, qpc, wall_100ns);
    p = open_period(s);
    if (p == NULL || p->kind != (uint8_t)HIST_PEV_LOSS) {
        return; /* not running: a DISABLED or FAILED period covers this time already */
    }
    bit = id == 1u ? (uint8_t)HIST_UNREAD_START : (uint8_t)HIST_UNREAD_STOP;
    slot = id == 1u ? &p->unread_start_version : &p->unread_stop_version; /* the field to fill */
    if ((p->unread & bit) == 0u) {
        p->unread = (uint8_t)(p->unread | bit);
        *slot = version;
    } else if (*slot != version) {
        p->unread = (uint8_t)(p->unread | HIST_UNREAD_MORE); /* keep the first; say there were more */
    }
}

/* ---- rows ----------------------------------------------------------------------------------- */

/* While both sources may hold a process: a snapshot row of this process and kind. */
static hist_event *find_snapshot_row(const hist_sampler *s, hist_event_kind kind, uint32_t pid, uint64_t create)
{
    const hist_slots *ev = &s->ring->events;
    size_t i, n = ev->count < SNAPSHOT_LOOKBACK ? ev->count : SNAPSHOT_LOOKBACK;
    for (i = 0; i < n; i++) {
        hist_event *e = hist_slots_at(ev, ev->count - 1u - i);
        if (e != NULL && e->source == HIST_SRC_SNAPSHOT && e->kind == (uint8_t)kind && e->pid == pid &&
            e->create_100ns == create) {
            return e;
        }
    }
    return NULL;
}

/* Snapshot rows may exist for processes the session also delivers: around a change of source,
 * and during a LOSS period (the snapshots write events then, and the session still delivers). */
static bool both_sources(const hist_sampler *s)
{
    return s->etw_transition > 0u || (s->etw_running && !s->etw_on);
}

/* The parent's name: in the last snapshot (older processes), else the newest recent ETW row of
 * that pid created no later than the child. "" if neither has it: never a guess by pid alone. */
static void name_parent(const hist_sampler *s, hist_event *e)
{
    uint32_t i, k = s->etw_recent_next;
    size_t lo = 0, hi;
    if (s->have_proc) {
        const proc_snapshot *snap = &s->last_proc;
        hi = snap->proc_count;
        while (lo < hi) { /* procs are sorted by pid, then create time */
            size_t mid = lo + (hi - lo) / 2u;
            if (snap->procs[mid].pid < e->parent_pid) lo = mid + 1u; else hi = mid;
        }
        for (; lo < snap->proc_count && snap->procs[lo].pid == e->parent_pid; lo++) {
            if (snap->procs[lo].create_time_100ns <= e->create_100ns) {
                hist_copy_name(e->parent_name, snap->procs[lo].name);
                return;
            }
        }
    }
    /* A parent started since the last snapshot: a short scan of the newest entries (a parent
     * usually starts just before its child). */
    for (i = 0; i < s->etw_recent_n && i < 256u; i++) {
        k = (k + HIST_ETW_RECENT - 1u) % HIST_ETW_RECENT;
        if (s->etw_recent_pid[k] == e->parent_pid && s->etw_recent_create[k] <= e->create_100ns) {
            const hist_event *p = hist_etw_row_at_abs(s->ring, s->etw_recent_abs[k]);
            if (p != NULL && p->pid == e->parent_pid) hist_copy_name(e->parent_name, p->name);
            return;
        }
    }
}

/* An exit-only row (owner's E1, Issue #39): the stop event names the process by the kernel's
 * short image name (at most 14 characters). When the last snapshot holds the process (pid and
 * create time), take its full name, its parent's pid and the parent's name from there. When it
 * does not (no snapshot yet, or a start lost), the short name stays and parent_pid stays 0,
 * which `history` reports as name_cut (14 characters) and a null parent_pid. */
static void name_from_snapshot(const hist_sampler *s, hist_event *e)
{
    const proc_snapshot *snap = &s->last_proc;
    size_t lo = 0, hi;
    if (!s->have_proc) return;
    hi = snap->proc_count;
    while (lo < hi) { /* procs are sorted by pid, then create time */
        size_t mid = lo + (hi - lo) / 2u;
        if (snap->procs[mid].pid < e->pid) lo = mid + 1u; else hi = mid;
    }
    for (; lo < snap->proc_count && snap->procs[lo].pid == e->pid; lo++) {
        if (snap->procs[lo].create_time_100ns == e->create_100ns) {
            hist_copy_name(e->name, snap->procs[lo].name);
            e->parent_pid = snap->procs[lo].parent_pid;
            if (e->parent_pid != 0u) name_parent(s, e);
            return;
        }
    }
}

/* The start of a process whose stop came first (hist_etw_reorder in hist_sampler.h): the
 * exit-only row becomes a start row with its exit. Which snapshots saw it is not known here, so
 * it counts as seen by none (seen_samples 0): `seq` one past the last snapshot before the exit. */
static void join_late_start(hist_sampler *s, hist_event *e, const procev_event *ev, uint64_t ts_qpc)
{
    e->kind = (uint8_t)HIST_EV_STARTED;
    e->exited = 1u;
    e->exit_seq = e->seq;          /* the exit-only row's seq: the last snapshot before the exit */
    e->seq = e->exit_seq + 1u;
    e->parent_pid = ev->parent_pid;
    e->seen_qpc = ts_qpc;
    e->seen_wall_100ns = ev->create_100ns;
    hist_copy_name(e->name, ev->name);
    if (e->parent_name[0] == '\0') name_parent(s, e);
    s->reorder.count++;
    s->reorder.pid = ev->pid;
    hist_copy_name(s->reorder.name, ev->name);
}

static void on_start(hist_sampler *s, const procev_event *ev, uint64_t ts_qpc)
{
    hist_event *e = hist_etw_find_recent(s, ev->pid, ev->create_100ns);
    if (e != NULL) {
        if (e->kind == (uint8_t)HIST_EV_EXITED) {
            join_late_start(s, e, ev, ts_qpc); /* its stop was delivered first */
        }
        return; /* otherwise already recorded (the same event twice) */
    }
    if (both_sources(s)) {
        /* The snapshot may have written this start already: make that row exact. */
        e = find_snapshot_row(s, HIST_EV_STARTED, ev->pid, ev->create_100ns);
        if (e != NULL) e->source = (uint8_t)HIST_SRC_ETW;
    }
    if (e == NULL) {
        e = hist_etw_push_row(s, ev->pid, ev->create_100ns);
        e->kind = (uint8_t)HIST_EV_STARTED;
        e->seq = s->seq + 1u; /* the first snapshot that can include it */
    }
    e->parent_pid = ev->parent_pid;
    e->seen_qpc = ts_qpc;
    e->seen_wall_100ns = ev->create_100ns;
    hist_copy_name(e->name, ev->name);
    if (e->parent_name[0] == '\0') name_parent(s, e);
}

static void on_stop(hist_sampler *s, const procev_event *ev, uint64_t ts_qpc)
{
    hist_event *e = hist_etw_find_recent(s, ev->pid, ev->create_100ns);
    if (e == NULL && both_sources(s)) {
        e = find_snapshot_row(s, HIST_EV_EXITED, ev->pid, ev->create_100ns);
        if (e != NULL) {
            e->source = (uint8_t)HIST_SRC_ETW; /* the snapshot's exit row, made exact */
            e->seen_qpc = ts_qpc;
            e->seen_wall_100ns = ev->exit_100ns;
        }
    }
    if (e == NULL) {
        e = hist_etw_push_row(s, ev->pid, ev->create_100ns); /* its start is not among the recent rows */
        e->kind = (uint8_t)HIST_EV_EXITED;
        e->seq = s->seq;
        e->seen_qpc = ts_qpc;
        e->seen_wall_100ns = ev->exit_100ns;
        hist_copy_name(e->name, ev->name);
        name_from_snapshot(s, e);
    } else if (e->kind == (uint8_t)HIST_EV_STARTED) {
        e->exited = 1u;
        e->exit_seq = s->seq; /* the last snapshot before the exit */
    }
    e->gone_qpc = ts_qpc;
    e->gone_wall_100ns = ev->exit_100ns;
    e->exit_code = ev->exit_code;
    e->has_exit_code = 1u;
}

void hist_etw_event(hist_sampler *s, const procev_event *ev, uint64_t ts_qpc)
{
    if (ev->kind == (uint8_t)PROCEV_KIND_START || ev->kind == (uint8_t)PROCEV_KIND_STOP) {
        s->wake_wait = false; /* the session delivers again after a wake: check as usual */
    }
    if (ev->kind == (uint8_t)PROCEV_KIND_START) {
        hist_etw_miss *m = &s->miss;
        if (m->seq != 0u && m->arrived_seq != m->seq && m->pid == ev->pid && m->create_100ns == ev->create_100ns) {
            m->arrived_seq = m->seq; /* the start a check missed came after all: late, not lost */
            m->arrived_ts_qpc = ts_qpc;
        }
        on_start(s, ev, ts_qpc);
    } else if (ev->kind == (uint8_t)PROCEV_KIND_STOP) {
        on_stop(s, ev, ts_qpc);
    }
}

bool hist_etw_recorded(const hist_sampler *s, hist_event_kind kind, uint32_t pid, uint64_t create_100ns)
{
    const hist_event *e = hist_etw_find_recent(s, pid, create_100ns);
    if (e == NULL) {
        return false;
    }
    return kind == HIST_EV_STARTED ? e->kind == (uint8_t)HIST_EV_STARTED
                                   : (e->kind == (uint8_t)HIST_EV_EXITED || e->exited != 0u);
}

/* ---- at each snapshot ---------------------------------------------------------------------- */

/* The first missing start of a failed check, for the log (hist_etw_miss). Its name comes from
 * the snapshot if it still holds the process: a held-back start may have exited since. */
static void note_miss(hist_sampler *s, const proc_snapshot *now, uint32_t *missing, uint32_t pid, uint64_t create)
{
    hist_etw_miss *m = &s->miss;
    uint32_t i;
    if ((*missing)++ > 0u) return; /* the first only */
    m->seq++;
    m->pid = pid;
    m->create_100ns = create;
    m->check_wall_100ns = now->system_time_100ns;
    m->name[0] = '\0';
    for (i = 0; i < now->proc_count; i++) {
        if (now->procs[i].pid == pid && now->procs[i].create_time_100ns == create) {
            hist_copy_name(m->name, now->procs[i].name);
            break;
        }
    }
}

void hist_etw_snapshot(hist_sampler *s, const proc_snapshot *now, const proc_delta *d)
{
    uint64_t settled = now->system_time_100ns > HIST_ETW_SETTLE_100NS ? now->system_time_100ns - HIST_ETW_SETTLE_100NS : 0u;
    uint32_t missing = 0, i, keep = 0;
    size_t k;
    /* Just after a wake, before the session has delivered anything: hold this check back once
     * (wake_wait, hist_sampler.h). Every start it would check, the earlier held ones included,
     * waits for the next snapshot; nothing is checked, so nothing passes or fails here. */
    bool defer = s->wake_wait && s->etw_on && s->etw_transition <= 1u;
    s->wake_wait = false;
    if (defer) {
        keep = s->pending_n; /* the starts held back last time stay where they are */
        s->wake_deferred++;
    }

    /* The cross-check, while the session is the complete source: the starts held back last time,
     * then this snapshot's. Starts from before the session became the source are not its. */
    if (s->etw_on && s->etw_transition <= 1u) {
        for (i = 0; i < s->pending_n && !defer; i++) {
            if (!hist_etw_recorded(s, HIST_EV_STARTED, s->pending_pid[i], s->pending_create[i])) {
                note_miss(s, now, &missing, s->pending_pid[i], s->pending_create[i]);
            }
        }
        for (k = 0; d != NULL && k < d->rate_count; k++) {
            const proc_entry *p = d->rates[k].proc;
            if (d->rates[k].status != PROC_STARTED || p->create_time_100ns < s->etw_since_wall) continue;
            if (defer || p->create_time_100ns > settled) {
                if (keep < HIST_ETW_PENDING) {
                    s->pending_pid[keep] = p->pid;
                    s->pending_create[keep] = p->create_time_100ns;
                    keep++;
                }
            } else if (!hist_etw_recorded(s, HIST_EV_STARTED, p->pid, p->create_time_100ns)) {
                note_miss(s, now, &missing, p->pid, p->create_time_100ns);
            }
        }
    }
    s->pending_n = keep;
    if (missing > 0u) s->miss.missing = missing;
    if (missing > 0u) {
        /* Back-dated to the last passing cross-check (owner, 2026-12-02), or to when the session
         * became the source if none has passed since; never before that, so periods stay in
         * order (no period is open while etw_on). */
        bool have_ok = s->check_ok_qpc != 0u && s->check_ok_qpc >= s->etw_since_qpc;
        loss_from(s, (uint8_t)HIST_LOSS_SNAPSHOT, missing, have_ok ? s->check_ok_qpc : s->etw_since_qpc,
                  have_ok ? s->check_ok_wall : s->etw_since_wall, now->qpc, now->system_time_100ns);
    } else if (s->etw_on && s->etw_transition <= 1u && !defer) {
        s->check_ok_qpc = now->qpc; /* the cross-check ran and passed */
        s->check_ok_wall = now->system_time_100ns;
        s->check_ok_interval_s = s->proc_interval_s;
    } else if (s->etw_running && !s->etw_on && s->have_proc && s->loss_last_qpc < s->last_proc.qpc) {
        /* No sign of loss since the previous snapshot, a whole interval: complete again. (Called
         * before the sampler stores `now`, so last_proc is still the previous snapshot.) */
        close_period(s, now->qpc, now->system_time_100ns);
        set_on(s, true, now->qpc, now->system_time_100ns);
    }
}
