/*
 * dump_processes.c - `--dump processes`: two process snapshots, a window apart, as JSON.
 *
 * Arguments (docs/TOOLS.md "Developer mode"):
 *   window_ms  2000   100-10000  length of the sampling window
 *   top_n      0      0-100000   0 = every process
 *   sort_by    cpu    cpu | core_peg | memory | handles | io | pid
 *   pid        0      only this process (0 = all)
 */
#include <stdlib.h>
#include <string.h>

#include "cli/dump.h"
#include "core/desktop.h"
#include "core/platform.h"
#include "core/proc_delta.h"
#include "core/services.h"


static const char *status_name(proc_window_status s)
{
    switch (s) {
    case PROC_STEADY: return "steady";
    case PROC_STARTED: return "started";
    case PROC_NO_BASELINE: return "no_baseline";
    }
    return "?";
}

/* ---- sorting the output --------------------------------------------------------------- */

/* qsort's comparison function receives only the two elements, so each element carries its
 * own precomputed sort key (DESIGN.md section 9: no mutable globals to pass it in). */
typedef struct sort_item {
    double key;
    const proc_rate *rate;
} sort_item;

static double sort_value(const proc_rate *r, size_t sort_by)
{
    switch (sort_by) {
    case SORT_CORE_PEG: return r->hottest_thread_pct;
    case SORT_MEMORY: return (double)r->proc->private_ws_bytes;
    case SORT_HANDLES: return (double)r->proc->handle_count;
    case SORT_IO: return r->io_read_bytes_per_s + r->io_write_bytes_per_s;
    case SORT_PID: return -(double)r->proc->pid; /* ascending pid */
    default: return r->cpu_pct_of_one_core;
    }
}

static int cmp_item(const void *pa, const void *pb)
{
    const sort_item *a = pa;
    const sort_item *b = pb;
    if (a->key != b->key) {
        return a->key > b->key ? -1 : 1; /* largest first */
    }
    return a->rate->proc->pid < b->rate->proc->pid ? -1 : (a->rate->proc->pid > b->rate->proc->pid ? 1 : 0);
}

/* ---- JSON ----------------------------------------------------------------------------- */

/* A percentage or rate, or null when it cannot be known (no baseline, zero window). */
static bool add_rate(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool known,
                     double v, int decimals)
{
    return known ? yyjson_mut_obj_add_real(doc, o, key, dump_round(v, decimals))
                 : yyjson_mut_obj_add_null(doc, o, key);
}

/* What a row needs besides its rate: the snapshot it came from and the per-call facts. */
typedef struct row_ctx {
    const proc_snapshot *after;
    const svc_list *services;
    uint32_t foreground_pid;
    bool thread_detail;        /* --dump processes pid=N: list each thread's raw state */
} row_ctx;

static yyjson_mut_val *services_json(yyjson_mut_doc *doc, const svc_list *l, uint32_t pid)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t first, n = svc_find(l, pid, &first), i;
    for (i = 0; arr != NULL && i < n; i++) {
        if (!yyjson_mut_arr_add_str(doc, arr, l->items[first + i].name)) {
            return NULL;
        }
    }
    return arr;
}

/* Each thread's raw KTHREAD_STATE and KWAIT_REASON, for checking what Windows reports
 * (COLLECTOR_NOTES section 8). Only with a pid filter: 10 000 threads would drown the rest. */
static yyjson_mut_val *thread_states_json(yyjson_mut_doc *doc, const proc_snapshot *s, const proc_entry *p)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && i < p->thread_count; i++) {
        const proc_thread *t = &s->threads[p->first_thread + i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "tid", t->tid) ||
            !yyjson_mut_obj_add_uint(doc, o, "state", t->state) ||
            !yyjson_mut_obj_add_uint(doc, o, "wait_reason", t->wait_reason) ||
            !yyjson_mut_arr_append(arr, o)) {
            return NULL;
        }
    }
    return arr;
}

static yyjson_mut_val *process_json(yyjson_mut_doc *doc, const proc_rate *r, bool rates_valid,
                                    const row_ctx *rc)
{
    const proc_entry *p = r->proc;
    bool known = rates_valid && r->status != PROC_NO_BASELINE;
    yyjson_mut_val *o = yyjson_mut_obj(doc);

    if (o == NULL ||
        !yyjson_mut_obj_add_uint(doc, o, "pid", p->pid) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "name", p->name) ||
        !yyjson_mut_obj_add_uint(doc, o, "parent_pid", p->parent_pid) ||
        !yyjson_mut_obj_add_uint(doc, o, "session", p->session_id) ||
        !yyjson_mut_obj_add_str(doc, o, "window_status", status_name(r->status)) ||
        !yyjson_mut_obj_add_bool(doc, o, "is_self", p->pid == platform_pid()) ||
        !add_rate(doc, o, "cpu_pct_total", known, r->cpu_pct_total, 3) ||
        !add_rate(doc, o, "cpu_pct_of_one_core", known, r->cpu_pct_of_one_core, 2) ||
        !add_rate(doc, o, "hottest_thread_pct", known && r->has_hottest, r->hottest_thread_pct, 2) ||
        !(known && r->has_hottest ? yyjson_mut_obj_add_uint(doc, o, "hottest_tid", r->hottest_tid)
                                  : yyjson_mut_obj_add_null(doc, o, "hottest_tid")) ||
        !yyjson_mut_obj_add_uint(doc, o, "threads", p->thread_count) ||
        !yyjson_mut_obj_add_uint(doc, o, "threads_without_baseline", r->threads_no_baseline) ||
        !add_rate(doc, o, "ctx_switches_per_s", known, r->context_switches_per_s, 1) ||
        !yyjson_mut_obj_add_uint(doc, o, "private_ws_bytes", p->private_ws_bytes) ||
        !yyjson_mut_obj_add_uint(doc, o, "commit_bytes", p->commit_bytes) ||
        !yyjson_mut_obj_add_uint(doc, o, "handles", p->handle_count) ||
        !add_rate(doc, o, "io_read_bytes_per_s", known, r->io_read_bytes_per_s, 0) ||
        !add_rate(doc, o, "io_write_bytes_per_s", known, r->io_write_bytes_per_s, 0) ||
        !yyjson_mut_obj_add_bool(doc, o, "counters_went_backwards", r->counters_went_backwards) ||
        !yyjson_mut_obj_add_bool(doc, o, "suspended", proc_is_suspended(rc->after, p)) ||
        !yyjson_mut_obj_add_bool(doc, o, "is_foreground", p->pid != 0 && p->pid == rc->foreground_pid) ||
        !yyjson_mut_obj_add_val(doc, o, "services", services_json(doc, rc->services, p->pid))) {
        return NULL;
    }
    if (rc->thread_detail &&
        !yyjson_mut_obj_add_val(doc, o, "thread_states", thread_states_json(doc, rc->after, p))) {
        return NULL;
    }
    return o;
}

static double ticks_to_ms(uint64_t qpc_ticks, uint64_t freq)
{
    return (double)proc_qpc_to_100ns(qpc_ticks, freq) / 10000.0;
}

wp_status dump_processes(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    processes_args args;
    uint32_t window_ms, top_n, pid_filter;
    size_t sort_by, i, shown = 0;
    proc_snapshot before, after;
    proc_delta d;
    sort_item *order;
    yyjson_mut_val *list, *exited;
    svc_list services;
    uint32_t svc_error = 0;
    row_ctx rc;
    wp_status st;

    if ((st = dump_read_processes_args(ctx, &args)) != WP_OK) {
        return st;
    }
    window_ms = args.window_ms;
    top_n = args.top_n;
    pid_filter = args.pid;
    sort_by = args.sort_by;

    /* The sampling window. Nothing else happens in it: the program is single-threaded
     * (DESIGN.md section 7, "Sampling windows"). */
    if ((st = proc_snapshot_take(ctx->arena, &before)) != WP_OK) {
        return st;
    }
    proc_window_sleep(window_ms);
    if ((st = proc_snapshot_take(ctx->arena, &after)) != WP_OK) {
        return st;
    }
    if ((st = proc_delta_compute(&before, &after, ctx->arena, &d)) != WP_OK) {
        return st;
    }
    /* Read after the window, so the services match the second snapshot. A failure leaves
     * the rows without service names and says so. */
    st = services_read(ctx->arena, &services, &svc_error);
    if (st == WP_ERR_NOMEM) {
        return st;
    }
    if (st != WP_OK) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "service list unavailable (Win32 error %u)", (unsigned)svc_error);
        if (!dump_degraded(ctx, "services", reason)) {
            return WP_ERR_NOMEM;
        }
    }
    rc.after = &after;
    rc.services = &services;
    rc.foreground_pid = desktop_foreground_pid();
    rc.thread_detail = pid_filter != 0;

    order = arena_alloc(ctx->arena, (d.rate_count > 0 ? d.rate_count : 1u) * sizeof order[0]);
    list = yyjson_mut_arr(doc);
    exited = yyjson_mut_arr(doc);
    if (order == NULL || list == NULL || exited == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < d.rate_count; i++) {
        order[i].rate = &d.rates[i];
        order[i].key = sort_value(&d.rates[i], sort_by);
    }
    qsort(order, d.rate_count, sizeof order[0], cmp_item);

    for (i = 0; i < d.rate_count; i++) {
        if (pid_filter != 0 && order[i].rate->proc->pid != pid_filter) {
            continue;
        }
        if (top_n != 0 && shown >= top_n) {
            break;
        }
        if (!yyjson_mut_arr_append(list, process_json(doc, order[i].rate, d.rates_valid, &rc))) {
            return WP_ERR_NOMEM;
        }
        shown++;
    }
    for (i = 0; i < d.exited_count; i++) {
        yyjson_mut_val *e = yyjson_mut_obj(doc);
        if (e == NULL ||
            !yyjson_mut_obj_add_uint(doc, e, "pid", d.exited[i]->pid) ||
            !yyjson_mut_obj_add_strcpy(doc, e, "name", d.exited[i]->name) ||
            !yyjson_mut_arr_append(exited, e)) {
            return WP_ERR_NOMEM;
        }
    }

    /* Window start and end on the wall clock (FILETIME, UTC), read just before each
     * snapshot call. The raw numbers let oracle scripts line up PDH samples exactly. */
    if (!add_window_times(doc, ctx->root, before.system_time_100ns, after.system_time_100ns)) {
        return WP_ERR_NOMEM;
    }
    /* window_ms_actual comes from QueryPerformanceCounter, never from the requested value:
     * Sleep() can overshoot, and the snapshots themselves take time. */
    if (!yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_requested", window_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_actual", (d.window_100ns + 5000u) / 10000u) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_us_actual", d.window_100ns / 10u) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "rates_valid", d.rates_valid) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "snapshot_call_ms_first",
                                 dump_round(ticks_to_ms(before.qpc_call_ticks, before.qpc_frequency), 3)) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "snapshot_call_ms_second",
                                 dump_round(ticks_to_ms(after.qpc_call_ticks, after.qpc_frequency), 3)) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "logical_processors", d.logical_processors) ||
        !yyjson_mut_obj_add_str(doc, ctx->root, "sort_by", processes_sort_names[sort_by]) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "process_count", after.proc_count) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "thread_count", after.thread_count) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "started_in_window", d.started_count) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "no_baseline", d.no_baseline_count) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "pid_reused", d.pid_reused_count) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "exited_in_window", exited) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "truncated", shown < d.rate_count && pid_filter == 0) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "processes", list)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
