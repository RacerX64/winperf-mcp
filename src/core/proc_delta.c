#include "core/proc_delta.h"

#include <stdlib.h>
#include <string.h>

/* ---- sorting -------------------------------------------------------------------------- */

/*
 * qsort (from the C library) sorts any array. It does not know our types, so it hands our
 * comparison function two `const void *` pointers to elements, which we cast back. The
 * function returns <0, 0 or >0 like "a minus b".
 */
static int cmp_u64(uint64_t a, uint64_t b)
{
    return a < b ? -1 : (a > b ? 1 : 0);
}

static int cmp_proc(const void *pa, const void *pb)
{
    const proc_entry *a = pa;
    const proc_entry *b = pb;
    int c = cmp_u64(a->pid, b->pid);
    return c != 0 ? c : cmp_u64(a->create_time_100ns, b->create_time_100ns);
}

static int cmp_thread(const void *pa, const void *pb)
{
    const proc_thread *a = pa;
    const proc_thread *b = pb;
    int c = cmp_u64(a->tid, b->tid);
    return c != 0 ? c : cmp_u64(a->create_time_100ns, b->create_time_100ns);
}

void proc_snapshot_sort(proc_snapshot *s)
{
    size_t i;
    if (s->proc_count > 1) {
        qsort(s->procs, s->proc_count, sizeof s->procs[0], cmp_proc);
    }
    /* Each process owns a slice of the shared thread array; sort inside each slice. */
    for (i = 0; i < s->proc_count; i++) {
        const proc_entry *p = &s->procs[i];
        if (p->thread_count > 1 && p->first_thread + p->thread_count <= s->thread_count) {
            qsort(&s->threads[p->first_thread], p->thread_count, sizeof s->threads[0], cmp_thread);
        }
    }
}

/* ---- lookups (binary search over the sorted arrays) ------------------------------------ */

static const proc_entry *find_proc(const proc_snapshot *s, uint32_t pid, uint64_t created)
{
    proc_entry key;
    key.pid = pid;
    key.create_time_100ns = created;
    return bsearch(&key, s->procs, s->proc_count, sizeof s->procs[0], cmp_proc);
}

/*
 * True if the thread at `t` (inside the sorted slice [first, first+count)) shares its
 * (tid, create time) with a neighbour. After sorting, equal keys sit next to each other,
 * so looking one step either way is enough. Such a key names more than one thread and
 * cannot be matched across snapshots: the Idle process (pid 0) has one thread per
 * processor, all with tid 0 and create time 0.
 */
static bool thread_key_shared(const proc_thread *first, size_t count, const proc_thread *t)
{
    size_t i = (size_t)(t - first); /* the index of t inside the slice */
    return (i > 0 && cmp_thread(&first[i - 1], t) == 0) ||
           (i + 1 < count && cmp_thread(&first[i + 1], t) == 0);
}

/* The thread of process `p` with this identity, or NULL if absent or not unique. */
static const proc_thread *find_thread(const proc_snapshot *s, const proc_entry *p,
                                      uint32_t tid, uint64_t created)
{
    proc_thread key;
    const proc_thread *first;
    const proc_thread *found;
    if (p->thread_count == 0 || p->first_thread + p->thread_count > s->thread_count) {
        return NULL;
    }
    key.tid = tid;
    key.create_time_100ns = created;
    first = &s->threads[p->first_thread];
    found = bsearch(&key, first, p->thread_count, sizeof s->threads[0], cmp_thread);
    if (found != NULL && thread_key_shared(first, p->thread_count, found)) {
        return NULL;
    }
    return found;
}

/* True if some process in `s` has this pid (any create time). */
static bool pid_present(const proc_snapshot *s, uint32_t pid)
{
    size_t lo = 0;
    size_t hi = s->proc_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (s->procs[mid].pid < pid) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return lo < s->proc_count && s->procs[lo].pid == pid;
}

/* ---- arithmetic ----------------------------------------------------------------------- */

uint64_t proc_qpc_to_100ns(uint64_t qpc_ticks, uint64_t qpc_frequency)
{
    /* ticks * 10^7 / frequency could overflow 64 bits for long uptimes, so split the
     * ticks into whole seconds and a remainder first. */
    uint64_t whole;
    uint64_t rest;
    if (qpc_frequency == 0) {
        return 0;
    }
    whole = qpc_ticks / qpc_frequency;
    rest = qpc_ticks % qpc_frequency;
    return whole * TICKS_PER_SECOND + (rest * TICKS_PER_SECOND) / qpc_frequency;
}

/* later - earlier, or 0 (and *backwards = true) if the counter went down. */
static uint64_t diff_u64(uint64_t later, uint64_t earlier, bool *backwards)
{
    if (later < earlier) {
        *backwards = true;
        return 0;
    }
    return later - earlier;
}

static double per_second(uint64_t amount, uint64_t window_100ns)
{
    return (double)amount * (double)TICKS_PER_SECOND / (double)window_100ns;
}

static double pct_of_one_core(uint64_t cpu_100ns, uint64_t window_100ns)
{
    return (double)cpu_100ns * 100.0 / (double)window_100ns;
}

/* ---- per process ---------------------------------------------------------------------- */

/*
 * Fill `r` for process `now` of `after`. `then` is the same process in `before`, or NULL
 * when it started during the window (all counters then start from zero).
 */
static void rate_one(proc_rate *r, const proc_snapshot *before, const proc_entry *then,
                     const proc_snapshot *after, const proc_entry *now, const proc_delta *d)
{
    size_t i;
    uint64_t hottest = 0;
    bool have_thread = false; /* thread id 0 is real (the Idle process), so no "0 = none" */
    bool back = false;

    r->cpu_100ns = diff_u64(now->kernel_100ns + now->user_100ns,
                            then != NULL ? then->kernel_100ns + then->user_100ns : 0u, &back);
    {
        uint64_t rd = diff_u64(now->io_read_bytes, then != NULL ? then->io_read_bytes : 0u, &back);
        uint64_t wr = diff_u64(now->io_write_bytes, then != NULL ? then->io_write_bytes : 0u, &back);
        if (d->rates_valid) {
            r->io_read_bytes_per_s = per_second(rd, d->window_100ns);
            r->io_write_bytes_per_s = per_second(wr, d->window_100ns);
        }
    }

    for (i = 0; i < now->thread_count && now->first_thread + i < after->thread_count; i++) {
        const proc_thread *t = &after->threads[now->first_thread + i];
        const proc_thread *t0 = NULL;
        uint64_t cpu;
        if (thread_key_shared(&after->threads[now->first_thread], now->thread_count, t)) {
            r->threads_no_baseline++; /* identity shared by several threads (Idle process) */
            continue;
        }
        if (then != NULL) {
            t0 = find_thread(before, then, t->tid, t->create_time_100ns);
            if (t0 == NULL && t->create_time_100ns < before->system_time_100ns) {
                r->threads_no_baseline++; /* old, but not (uniquely) in the first snapshot */
                continue;
            }
            /* t0 == NULL here means the thread started during the window: baseline 0. */
        }
        cpu = diff_u64(t->kernel_100ns + t->user_100ns,
                       t0 != NULL ? t0->kernel_100ns + t0->user_100ns : 0u, &back);
        /* The counter is 32 bits and may wrap; unsigned subtraction handles one wrap. */
        r->context_switches += (uint32_t)(t->context_switches - (t0 != NULL ? t0->context_switches : 0u));
        if (!have_thread || cpu > hottest) {
            have_thread = true;
            hottest = cpu;
            r->hottest_tid = t->tid;
        }
    }

    r->has_hottest = have_thread;
    r->counters_went_backwards = back;
    if (d->rates_valid) {
        r->cpu_pct_of_one_core = pct_of_one_core(r->cpu_100ns, d->window_100ns);
        r->cpu_pct_total = r->cpu_pct_of_one_core / (double)d->logical_processors;
        r->hottest_thread_pct = pct_of_one_core(hottest, d->window_100ns);
        r->context_switches_per_s = per_second(r->context_switches, d->window_100ns);
    }
}

wp_status proc_delta_compute(const proc_snapshot *before, const proc_snapshot *after,
                             arena *a, proc_delta *out)
{
    size_t i;

    memset(out, 0, sizeof *out);
    if (before->qpc_frequency == 0 || before->qpc_frequency != after->qpc_frequency ||
        after->logical_processors == 0 || before->logical_processors != after->logical_processors) {
        return WP_ERR_INVALID;
    }
    out->logical_processors = after->logical_processors;
    if (after->qpc > before->qpc) {
        out->window_100ns = proc_qpc_to_100ns(after->qpc - before->qpc, after->qpc_frequency);
    }
    /* A window of zero length (two snapshots in the same QPC tick, or a caller bug) has no
     * meaningful rate: we report counts but no percentages, instead of dividing by zero. */
    out->rates_valid = out->window_100ns > 0;

    if (after->proc_count > 0) {
        out->rates = arena_alloc(a, after->proc_count * sizeof out->rates[0]);
        if (out->rates == NULL) {
            return WP_ERR_NOMEM;
        }
    }
    out->rate_count = after->proc_count;

    for (i = 0; i < after->proc_count; i++) {
        const proc_entry *now = &after->procs[i];
        const proc_entry *then = find_proc(before, now->pid, now->create_time_100ns);
        proc_rate *r = &out->rates[i]; /* arena memory is already zero-filled */
        r->proc = now;
        if (then != NULL) {
            r->status = PROC_STEADY;
            rate_one(r, before, then, after, now, out);
        } else if (now->create_time_100ns >= before->system_time_100ns) {
            r->status = PROC_STARTED;
            out->started_count++;
            rate_one(r, before, NULL, after, now, out);
        } else {
            /* Older than the first snapshot, yet not in it (a race inside Windows'
             * enumeration). Without a baseline any number would be a guess. */
            r->status = PROC_NO_BASELINE;
            out->no_baseline_count++;
        }
    }

    /* Processes that exited: in `before`, not in `after` (same pid AND create time). */
    if (before->proc_count > 0) {
        out->exited = arena_alloc(a, before->proc_count * sizeof out->exited[0]);
        if (out->exited == NULL) {
            return WP_ERR_NOMEM;
        }
    }
    for (i = 0; i < before->proc_count; i++) {
        const proc_entry *then = &before->procs[i];
        if (find_proc(after, then->pid, then->create_time_100ns) == NULL) {
            out->exited[out->exited_count++] = then;
            if (pid_present(after, then->pid)) {
                out->pid_reused_count++; /* same pid, different process */
            }
        }
    }
    return WP_OK;
}

bool proc_is_suspended(const proc_snapshot *s, const proc_entry *p)
{
    size_t i;
    if (p->thread_count == 0 || p->first_thread + p->thread_count > s->thread_count) {
        return false;
    }
    for (i = 0; i < p->thread_count; i++) {
        const proc_thread *t = &s->threads[p->first_thread + i];
        if (t->state != PROC_THREAD_WAITING ||
            (t->wait_reason != PROC_WAIT_SUSPENDED && t->wait_reason != PROC_WAIT_WR_SUSPENDED)) {
            return false;
        }
    }
    return true;
}

wp_status proc_thread_rates(const proc_snapshot *before, const proc_snapshot *after,
                            const proc_delta *d, const proc_rate *r, arena *a,
                            thread_rate **out, size_t *count)
{
    const proc_entry *now = r->proc;
    const proc_entry *then = r->status == PROC_STEADY ? find_proc(before, now->pid, now->create_time_100ns) : NULL;
    thread_rate *rates;
    size_t i;

    *out = NULL;
    *count = 0;
    if (now->first_thread + now->thread_count > after->thread_count) {
        return WP_ERR_INVALID;
    }
    rates = arena_alloc(a, (now->thread_count > 0 ? now->thread_count : 1u) * sizeof rates[0]);
    if (rates == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < now->thread_count; i++) {
        const proc_thread *t = &after->threads[now->first_thread + i];
        const proc_thread *t0 = NULL;
        thread_rate *tr = &rates[i];
        bool back = false;
        uint64_t cpu;
        uint32_t switches;
        tr->thread = t;
        if (r->status == PROC_NO_BASELINE ||
            thread_key_shared(&after->threads[now->first_thread], now->thread_count, t)) {
            continue; /* not known */
        }
        if (then != NULL) {
            t0 = find_thread(before, then, t->tid, t->create_time_100ns);
            if (t0 == NULL && t->create_time_100ns < before->system_time_100ns) {
                continue; /* old, but not (uniquely) in the first snapshot */
            }
        }
        tr->started = t0 == NULL;
        cpu = diff_u64(t->kernel_100ns + t->user_100ns, t0 != NULL ? t0->kernel_100ns + t0->user_100ns : 0u, &back);
        switches = (uint32_t)(t->context_switches - (t0 != NULL ? t0->context_switches : 0u));
        if (d->rates_valid) {
            tr->known = true;
            tr->cpu_pct_of_one_core = pct_of_one_core(cpu, d->window_100ns);
            tr->ctx_switches_per_s = per_second(switches, d->window_100ns);
        }
    }
    *out = rates;
    *count = now->thread_count;
    return WP_OK;
}
