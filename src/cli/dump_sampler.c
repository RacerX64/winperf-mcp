/*
 * dump_sampler.c - `--dump sampler`: what one history-sampler tick costs, measured before
 * the ring buffer is built on it (design section 8.3, STATUS "Phase 6 handoff" step 1).
 *
 * Each tick does what the service's sampler will do each second:
 *   sys_light  GetSystemTimes + GetPerformanceInfo (sampler_sys.h)
 *   free       release the snapshot from two ticks ago, and the delta's scratch memory
 *   proc_take  one process snapshot (NtQuerySystemInformation, copy, sort)
 *   delta      compare with the previous tick (proc_delta_compute) and pick the top 5 by
 *              CPU and the top 3 by I/O
 * `tick` is their sum. After the tick, and not counted in it, the full sys_snapshot_take is
 * timed too (`sys_full`), to show what the light read saves.
 *
 * Costs are counted in CPU cycles of this thread (QueryThreadCycleTime), which is not tied
 * to the 15.6 ms clock tick, and converted to microseconds at a rate measured here: a
 * 200 ms busy loop at the start and at the end, cycles divided by QPC microseconds. The
 * whole loop's process CPU time (GetProcessTimes) is reported as an independent check.
 *
 * Arguments:
 *   ticks        600   10-3600   how many ticks (600 at 1 s = 10 minutes)
 *   interval_ms  1000  100-5000  time between tick starts
 */
#include <string.h>

#include "cli/dump.h"
#include "core/cost_stats.h"
#include "core/platform.h"
#include "core/proc_delta.h"
#include "core/sampler_sys.h"
#include "core/sys_snapshot.h"

const char *const sampler_keys[] = {"ticks", "interval_ms"};
const size_t sampler_key_count = sizeof sampler_keys / sizeof sampler_keys[0];

#define SNAP_ARENA_CAP (32u * 1024u * 1024u)
#define SCRATCH_ARENA_CAP (16u * 1024u * 1024u)
#define CALIBRATE_US 200000u
#define TOP_CPU 5u
#define TOP_IO 3u

/* An `enum` gives names to the integers 0, 1, 2...; ST_COUNT is then the number of stages,
 * handy as an array size. */
enum { ST_SYS_LIGHT, ST_FREE, ST_PROC_TAKE, ST_DELTA, ST_TICK, ST_SYS_FULL, ST_COUNT };
static const char *const stage_names[ST_COUNT] = {"sys_light", "free", "proc_take", "delta",
                                                   "tick", "sys_full"};

/* Cycles counted per microsecond of a busy loop on this thread. */
static double calibrate(void)
{
    uint64_t s = platform_steady_us();
    uint64_t c = sampler_thread_cycles();
    uint64_t e;
    do {
        e = platform_steady_us();
    } while (e - s < CALIBRATE_US);
    return (double)(sampler_thread_cycles() - c) / (double)(e - s);
}

/* Keep the `n` largest values seen, in `top[0..n-1]` (largest first), as indices into the
 * delta's rates. `key` returns the value to rank by. */
static void top_insert(size_t *top, double *keys, size_t n, size_t *filled, size_t idx, double key)
{
    size_t pos = *filled < n ? *filled : n;
    if (pos == n && key <= keys[n - 1u]) {
        return;
    }
    if (pos == n) {
        pos = n - 1u;
    } else {
        (*filled)++;
    }
    while (pos > 0 && keys[pos - 1u] < key) {
        top[pos] = top[pos - 1u];
        keys[pos] = keys[pos - 1u];
        pos--;
    }
    top[pos] = idx;
    keys[pos] = key;
}

/* What the delta stage produces, kept so the work cannot be optimised away and so the
 * output can show one real result. */
typedef struct pick {
    size_t cpu[TOP_CPU];
    size_t cpu_n;
    size_t io[TOP_IO];
    size_t io_n;
} pick;

static void pick_top(const proc_delta *d, pick *p)
{
    double kc[TOP_CPU] = {0}, ki[TOP_IO] = {0};
    size_t i;
    p->cpu_n = 0;
    p->io_n = 0;
    for (i = 0; i < d->rate_count; i++) {
        const proc_rate *r = &d->rates[i];
        if (r->status == PROC_NO_BASELINE || r->proc->pid == 0) {
            continue; /* no rate, or the Idle process (never ranked, Phase 3) */
        }
        top_insert(p->cpu, kc, TOP_CPU, &p->cpu_n, i, r->cpu_pct_of_one_core);
        top_insert(p->io, ki, TOP_IO, &p->io_n, i, r->io_read_bytes_per_s + r->io_write_bytes_per_s);
    }
}

/* ---- JSON ---------------------------------------------------------------------------- */

static yyjson_mut_val *summary_json(dump_ctx *ctx, const uint64_t *v, size_t n, double per_us)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    cost_summary s;
    if (o == NULL || cost_stats_summarize(v, n, ctx->arena, &s) != WP_OK) {
        return NULL;
    }
    /* per_us == 1.0 means the values are already microseconds */
    if (!yyjson_mut_obj_add_real(doc, o, "min", dump_round((double)s.min / per_us, 1)) ||
        !yyjson_mut_obj_add_real(doc, o, "p50", dump_round((double)s.p50 / per_us, 1)) ||
        !yyjson_mut_obj_add_real(doc, o, "p95", dump_round((double)s.p95 / per_us, 1)) ||
        !yyjson_mut_obj_add_real(doc, o, "p99", dump_round((double)s.p99 / per_us, 1)) ||
        !yyjson_mut_obj_add_real(doc, o, "max", dump_round((double)s.max / per_us, 1)) ||
        !yyjson_mut_obj_add_real(doc, o, "mean", dump_round(s.mean / per_us, 1))) {
        return NULL;
    }
    return o;
}

static double mean_of(const uint64_t *v, size_t n)
{
    double sum = 0.0;
    size_t i;
    for (i = 0; i < n; i++) {
        sum += (double)v[i];
    }
    return n > 0 ? sum / (double)n : 0.0;
}

/* Share of one core at a given sampling period: mean tick cost / period. */
static double pct_at(double tick_mean_us, double period_s)
{
    return dump_round(tick_mean_us / (period_s * 1e6) * 100.0, 4);
}

/* yyjson keeps a pointer to each key, not a copy, so keys must outlive the document: one
 * string literal per key (an earlier version reused one char buffer for all three keys,
 * and the output then showed the last key three times). */
static bool add_budget(dump_ctx *ctx, double tick_mean_us)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *b = yyjson_mut_obj(doc);
    return b != NULL &&
           yyjson_mut_obj_add_real(doc, b, "target_pct_of_one_core", 0.1) &&
           yyjson_mut_obj_add_real(doc, b, "tick_mean_us", dump_round(tick_mean_us, 1)) &&
           yyjson_mut_obj_add_real(doc, b, "pct_of_one_core_every_1s", pct_at(tick_mean_us, 1.0)) &&
           yyjson_mut_obj_add_real(doc, b, "pct_of_one_core_every_2s", pct_at(tick_mean_us, 2.0)) &&
           yyjson_mut_obj_add_real(doc, b, "pct_of_one_core_every_5s", pct_at(tick_mean_us, 5.0)) &&
           yyjson_mut_obj_add_real(doc, b, "pct_of_one_core_every_10s", pct_at(tick_mean_us, 10.0)) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "budget", b);
}

/* ---- the loop ------------------------------------------------------------------------ */

typedef struct run {
    uint32_t ticks;
    uint64_t interval_us;
    uint64_t *cyc[ST_COUNT];  /* per tick, per stage */
    uint64_t *call_us;        /* the NtQuerySystemInformation call itself, wall time (QPC) */
    uint64_t *gap_us;         /* time between tick starts */
    size_t late;
    size_t snap_bytes_max, scratch_bytes_max;
    size_t starts_seen, exits_seen;
    uint32_t process_count, thread_count;
    char top_name[PROC_NAME_MAX];
    double top_pct;
} run;

static wp_status one_tick(run *r, uint32_t k, arena *snaps, arena *scratch,
                          proc_snapshot *prev, proc_snapshot *cur)
{
    arena *mine = &snaps[k % 2u]; /* the previous snapshot lives in the other one */
    sampler_sys ss;
    sys_snapshot full;
    proc_delta d;
    pick p;
    uint64_t c[7];
    wp_status st;

    memset(&p, 0, sizeof p);
    c[0] = sampler_thread_cycles();
    if ((st = sampler_sys_take(&ss)) != WP_OK) {
        return st;
    }
    c[1] = sampler_thread_cycles();
    arena_free(mine); /* the snapshot from two ticks ago */
    c[2] = sampler_thread_cycles();
    if ((st = proc_snapshot_take(mine, cur)) != WP_OK) {
        return st;
    }
    c[3] = sampler_thread_cycles();
    if (k > 0) {
        if ((st = proc_delta_compute(prev, cur, scratch, &d)) != WP_OK) {
            return st;
        }
        pick_top(&d, &p);
        r->starts_seen += d.started_count;
        r->exits_seen += d.exited_count;
        if (p.cpu_n > 0) {
            const proc_rate *t = &d.rates[p.cpu[0]];
            memcpy(r->top_name, t->proc->name, sizeof r->top_name);
            r->top_pct = t->cpu_pct_of_one_core;
        }
    }
    c[4] = sampler_thread_cycles();
    if (scratch->total_bytes > r->scratch_bytes_max) {
        r->scratch_bytes_max = scratch->total_bytes;
    }
    arena_free(scratch);
    c[5] = sampler_thread_cycles();
    if ((st = sys_snapshot_take(scratch, &full)) != WP_OK) {
        return st;
    }
    arena_free(scratch);
    c[6] = sampler_thread_cycles();

    r->cyc[ST_SYS_LIGHT][k] = c[1] - c[0];
    r->cyc[ST_FREE][k] = (c[2] - c[1]) + (c[5] - c[4]);
    r->cyc[ST_PROC_TAKE][k] = c[3] - c[2];
    r->cyc[ST_DELTA][k] = c[4] - c[3];
    r->cyc[ST_TICK][k] = c[5] - c[0];
    r->cyc[ST_SYS_FULL][k] = c[6] - c[5];
    r->call_us[k] = proc_qpc_to_100ns(cur->qpc_call_ticks, cur->qpc_frequency) / 10u;
    if (mine->total_bytes > r->snap_bytes_max) {
        r->snap_bytes_max = mine->total_bytes;
    }
    r->process_count = (uint32_t)cur->proc_count;
    r->thread_count = (uint32_t)cur->thread_count;
    *prev = *cur;
    return WP_OK;
}

static wp_status run_loop(run *r)
{
    arena snaps[2], scratch;
    proc_snapshot prev, cur;
    uint64_t start = platform_steady_us(), last = 0;
    uint32_t k;
    wp_status st = WP_OK;

    arena_init(&snaps[0], SNAP_ARENA_CAP);
    arena_init(&snaps[1], SNAP_ARENA_CAP);
    arena_init(&scratch, SCRATCH_ARENA_CAP);
    memset(&prev, 0, sizeof prev);
    for (k = 0; k < r->ticks && st == WP_OK; k++) {
        uint64_t due = start + (uint64_t)k * r->interval_us;
        uint64_t now = platform_steady_us();
        if (due > now) {
            proc_window_sleep((uint32_t)((due - now) / 1000u));
        }
        now = platform_steady_us();
        if (k > 0) {
            r->gap_us[k - 1u] = now - last;
            if (now - last > 2u * r->interval_us) {
                r->late++;
            }
        }
        last = now;
        st = one_tick(r, k, snaps, &scratch, &prev, &cur);
    }
    arena_free(&snaps[0]);
    arena_free(&snaps[1]);
    arena_free(&scratch);
    return st;
}

static bool add_counts(dump_ctx *ctx, const run *r, double first_tick_us, uint64_t loop_cpu_us)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *root = ctx->root;
    return yyjson_mut_obj_add_uint(doc, root, "ticks_measured", r->ticks - 1u) &&
           yyjson_mut_obj_add_real(doc, root, "first_tick_us", dump_round(first_tick_us, 1)) &&
           yyjson_mut_obj_add_uint(doc, root, "late_ticks", r->late) &&
           yyjson_mut_obj_add_uint(doc, root, "process_count", r->process_count) &&
           yyjson_mut_obj_add_uint(doc, root, "thread_count", r->thread_count) &&
           yyjson_mut_obj_add_uint(doc, root, "snapshot_arena_bytes_max", r->snap_bytes_max) &&
           yyjson_mut_obj_add_uint(doc, root, "scratch_arena_bytes_max", r->scratch_bytes_max) &&
           yyjson_mut_obj_add_uint(doc, root, "process_starts_seen", r->starts_seen) &&
           yyjson_mut_obj_add_uint(doc, root, "process_exits_seen", r->exits_seen) &&
           yyjson_mut_obj_add_strcpy(doc, root, "last_top_cpu_name", r->top_name) &&
           yyjson_mut_obj_add_real(doc, root, "last_top_cpu_pct_of_one_core", dump_round(r->top_pct, 2)) &&
           yyjson_mut_obj_add_uint(doc, root, "loop_process_cpu_us", loop_cpu_us) &&
           yyjson_mut_obj_add_real(doc, root, "loop_process_cpu_us_per_tick",
                                   dump_round((double)loop_cpu_us / (double)r->ticks, 1));
}

wp_status dump_sampler(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *stages, *cal;
    uint32_t ticks, interval_ms;
    run r;
    double per_us0, per_us1, per_us;
    uint64_t cpu0, cpu1;
    size_t i;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "ticks", 600, 10, 3600, &ticks)) != WP_OK ||
        (st = dump_arg_uint(ctx, "interval_ms", 1000, 100, 5000, &interval_ms)) != WP_OK) {
        return st;
    }
    memset(&r, 0, sizeof r);
    r.ticks = ticks;
    r.interval_us = (uint64_t)interval_ms * 1000u;
    for (i = 0; i < ST_COUNT; i++) {
        if ((r.cyc[i] = arena_alloc(ctx->arena, ticks * sizeof r.cyc[i][0])) == NULL) {
            return WP_ERR_NOMEM;
        }
    }
    r.call_us = arena_alloc(ctx->arena, ticks * sizeof r.call_us[0]);
    r.gap_us = arena_alloc(ctx->arena, ticks * sizeof r.gap_us[0]);
    if (r.call_us == NULL || r.gap_us == NULL) {
        return WP_ERR_NOMEM;
    }

    per_us0 = calibrate();
    cpu0 = platform_process_cpu_us();
    st = run_loop(&r);
    cpu1 = platform_process_cpu_us();
    per_us1 = calibrate();
    if (st != WP_OK) {
        return st;
    }
    if (per_us0 <= 0.0 || per_us1 <= 0.0) {
        return WP_ERR_IO; /* QueryThreadCycleTime gave nothing */
    }
    per_us = (per_us0 + per_us1) / 2.0;

    cal = yyjson_mut_obj(doc);
    stages = yyjson_mut_obj(doc);
    if (cal == NULL || stages == NULL ||
        !yyjson_mut_obj_add_real(doc, cal, "cycles_per_us_start", dump_round(per_us0, 1)) ||
        !yyjson_mut_obj_add_real(doc, cal, "cycles_per_us_end", dump_round(per_us1, 1)) ||
        !yyjson_mut_obj_add_real(doc, cal, "cycles_per_us_used", dump_round(per_us, 1)) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "ticks_requested", ticks) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "interval_ms", interval_ms) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "calibration", cal)) {
        return WP_ERR_NOMEM;
    }
    /* Tick 0 has no delta and pays first-use costs: the statistics start at tick 1. */
    for (i = 0; i < ST_COUNT; i++) {
        if (!yyjson_mut_obj_add_val(doc, stages, stage_names[i],
                                    summary_json(ctx, r.cyc[i] + 1, ticks - 1u, per_us))) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(doc, ctx->root, "stages_us", stages) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "proc_call_wall_us",
                                summary_json(ctx, r.call_us + 1, ticks - 1u, 1.0)) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "interval_us",
                                summary_json(ctx, r.gap_us, ticks - 1u, 1.0)) ||
        !add_counts(ctx, &r, (double)r.cyc[ST_TICK][0] / per_us, cpu1 - cpu0) ||
        !add_budget(ctx, mean_of(r.cyc[ST_TICK] + 1, ticks - 1u) / per_us)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
