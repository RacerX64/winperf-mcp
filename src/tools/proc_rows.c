/* proc_rows.c - see proc_rows.h. */
#include "tools/proc_rows.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "core/text.h"

static double round_to(double v, int decimals)
{
    double scale = pow(10.0, decimals);
    return round(v * scale) / scale;
}

/* ASCII case-insensitive equality: Windows compares image names without case. */
static bool same_name(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y - 'A' + 'a');
        if (x != y) return false;
        if (x == 0) return true;
    }
}

static bool rate_known(const proc_delta *d, const proc_rate *r)
{
    return d->rates_valid && r->status != PROC_NO_BASELINE;
}

/* GPU figures of `pid`: one gpu_summary entry per adapter it used. A pid reused inside
 * the window would mix two processes; the counters name processes by pid only. */
static void add_gpu(proc_row *row, const gpu_summary *s, uint32_t pid)
{
    size_t i;
    row->gpu_known = true;
    for (i = 0; i < s->proc_count; i++) {
        const gpu_proc_sum *g = &s->procs[i];
        if (g->pid != pid) {
            continue;
        }
        if (g->has_engines && g->gpu_pct > row->gpu_pct) {
            row->gpu_pct = g->gpu_pct;
        }
        if (g->mem_ok) {
            row->gpu_dedicated_bytes += g->dedicated;
        }
    }
}

/* Add process `r` to row `row` (which may be empty). */
static void add_member(proc_row *row, const proc_delta *d, const proc_rate *r, const row_facts *f)
{
    const proc_entry *p = r->proc;
    bool known = rate_known(d, r);
    bool suspended = proc_is_suspended(f->after, p);

    if (row->members == 0) {
        row->lead = r;
        row->suspended = suspended;
    } else {
        row->suspended = row->suspended && suspended;
        /* The busiest member names the row; an unknown rate never beats a known one. */
        if (known && (!rate_known(d, row->lead) || r->cpu_pct_of_one_core > row->lead->cpu_pct_of_one_core)) {
            row->lead = r;
        }
    }
    if (row->pid_count < ROW_MAX_PIDS) {
        row->pids[row->pid_count++] = p->pid;
    }
    row->members++;
    row->is_foreground = row->is_foreground || (p->pid != 0 && p->pid == f->foreground_pid);
    row->is_self = row->is_self || p->pid == f->self_pid;
    row->private_ws_bytes += p->private_ws_bytes;
    row->commit_bytes += p->commit_bytes;
    row->handles += p->handle_count;
    row->threads += p->thread_count;
    if (f->gpu != NULL) {
        add_gpu(row, f->gpu, p->pid);
    }
    if (known) {
        row->rates_known = true;
        row->cpu_pct_total += r->cpu_pct_total;
        row->cpu_pct_of_one_core += r->cpu_pct_of_one_core;
        row->ctx_switches_per_s += r->context_switches_per_s;
        row->io_read_bytes_per_s += r->io_read_bytes_per_s;
        row->io_write_bytes_per_s += r->io_write_bytes_per_s;
        if (r->has_hottest && (!row->has_hottest || r->hottest_thread_pct > row->hottest_thread_pct)) {
            row->hottest_thread_pct = r->hottest_thread_pct;
            row->has_hottest = true;
        }
    }
}

wp_status proc_rows_build(const proc_delta *d, const row_facts *f, bool group_by_name, arena *a,
                          proc_row **rows, size_t *count)
{
    proc_row *out = arena_alloc(a, (d->rate_count > 0 ? d->rate_count : 1u) * sizeof out[0]);
    size_t n = 0, i, k;

    *rows = out;
    *count = 0;
    if (out == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < d->rate_count; i++) {
        const proc_rate *r = &d->rates[i];
        proc_row *row = NULL;
        /* The System Idle Process's "CPU" is the machine's idle time: ranked, it would top
         * every CPU list. That time is already in system_snapshot's total_pct. */
        if (r->proc->pid == 0) {
            continue;
        }
        if (group_by_name) {
            /* A linear search over the rows so far: a few hundred names, a few hundred rows. */
            for (k = 0; k < n; k++) {
                if (same_name(out[k].lead->proc->name, r->proc->name)) {
                    row = &out[k];
                    break;
                }
            }
        }
        if (row == NULL) {
            row = &out[n++];
            memset(row, 0, sizeof *row);
        }
        add_member(row, d, r, f);
    }
    *count = n;
    return WP_OK;
}

double proc_row_value(const proc_row *r, row_sort by)
{
    switch (by) {
    case ROW_SORT_CORE_PEG: return r->has_hottest ? r->hottest_thread_pct : -1.0;
    case ROW_SORT_MEMORY: return (double)r->private_ws_bytes;
    case ROW_SORT_IO: return r->rates_known ? r->io_read_bytes_per_s + r->io_write_bytes_per_s : -1.0;
    case ROW_SORT_CONTEXT_SWITCHES: return r->rates_known ? r->ctx_switches_per_s : -1.0;
    case ROW_SORT_GPU: return r->gpu_known ? r->gpu_pct : -1.0;
    case ROW_SORT_CPU:
    default: return r->rates_known ? r->cpu_pct_of_one_core : -1.0;
    }
}

/* qsort cannot be handed the sort field, so each item carries its own key (DESIGN.md §9:
 * no mutable globals). */
typedef struct keyed_row {
    double key;
    proc_row row;
} keyed_row;

static int cmp_keyed(const void *pa, const void *pb)
{
    const keyed_row *a = pa;
    const keyed_row *b = pb;
    uint32_t pa_pid = a->row.lead->proc->pid, pb_pid = b->row.lead->proc->pid;
    if (a->key != b->key) {
        return a->key > b->key ? -1 : 1;
    }
    return pa_pid < pb_pid ? -1 : (pa_pid > pb_pid ? 1 : 0);
}

wp_status proc_rows_sort(proc_row *rows, size_t count, row_sort by, arena *a)
{
    keyed_row *tmp;
    size_t i;
    if (count < 2) {
        return WP_OK;
    }
    /* Sort keyed copies (from the request arena), then copy back in order. */
    tmp = arena_alloc(a, count * sizeof tmp[0]);
    if (tmp == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < count; i++) {
        tmp[i].key = proc_row_value(&rows[i], by);
        tmp[i].row = rows[i];
    }
    qsort(tmp, count, sizeof tmp[0], cmp_keyed);
    for (i = 0; i < count; i++) {
        rows[i] = tmp[i].row;
    }
    return WP_OK;
}

void proc_row_name(const proc_row *r, char *dst, size_t cap)
{
    const char *n = r->lead->proc->name;
    (void)text_clean(dst, cap, n, strlen(n), PROC_NAME_MAX - 1u, 0u);
}

bool proc_row_capped(const proc_row *r, const svc_list *services, bool grouped)
{
    size_t p, first, total = 0;
    if (grouped && r->members > r->pid_count) {
        return true;
    }
    for (p = 0; services != NULL && p < r->pid_count; p++) {
        total += svc_find(services, r->pids[p], &first);
    }
    return total > ROW_MAX_SERVICES;
}

static const char *status_name(proc_window_status s)
{
    switch (s) {
    case PROC_STEADY: return "steady";
    case PROC_STARTED: return "started";
    case PROC_NO_BASELINE: return "no_baseline";
    }
    return "steady";
}

bool proc_rows_add_rate(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool known, double v,
                        int decimals)
{
    return known ? yyjson_mut_obj_add_real(doc, o, key, round_to(v, decimals))
                 : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *services_json(yyjson_mut_doc *doc, const proc_row *r, const svc_list *l)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t p, i, first, n, listed = 0;
    if (arr == NULL || l == NULL) {
        return arr;
    }
    for (p = 0; p < r->pid_count && listed < ROW_MAX_SERVICES; p++) {
        n = svc_find(l, r->pids[p], &first);
        for (i = 0; i < n && listed < ROW_MAX_SERVICES; i++, listed++) {
            if (!yyjson_mut_arr_add_str(doc, arr, l->items[first + i].name)) {
                return NULL;
            }
        }
    }
    return arr;
}

yyjson_mut_val *proc_row_json(yyjson_mut_doc *doc, const proc_row *r, const svc_list *services,
                              bool grouped)
{
    const proc_entry *p = r->lead->proc;
    bool known = r->rates_known;
    char name[PROC_NAME_MAX];
    yyjson_mut_val *o = yyjson_mut_obj(doc);

    proc_row_name(r, name, sizeof name);
    if (o == NULL ||
        !yyjson_mut_obj_add_uint(doc, o, "pid", p->pid) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "name", name) ||
        !yyjson_mut_obj_add_val(doc, o, "services", services_json(doc, r, services)) ||
        !yyjson_mut_obj_add_uint(doc, o, "session", p->session_id) ||
        !yyjson_mut_obj_add_bool(doc, o, "is_foreground", r->is_foreground) ||
        !yyjson_mut_obj_add_bool(doc, o, "suspended", r->suspended) ||
        !yyjson_mut_obj_add_bool(doc, o, "is_self", r->is_self) ||
        !yyjson_mut_obj_add_str(doc, o, "window_status", status_name(r->lead->status)) ||
        !proc_rows_add_rate(doc, o, "cpu_pct_total", known, r->cpu_pct_total, 3) ||
        !proc_rows_add_rate(doc, o, "cpu_pct_of_one_core", known, r->cpu_pct_of_one_core, 2) ||
        !proc_rows_add_rate(doc, o, "hottest_thread_pct", known && r->has_hottest, r->hottest_thread_pct, 2) ||
        !yyjson_mut_obj_add_uint(doc, o, "threads", r->threads) ||
        !proc_rows_add_rate(doc, o, "ctx_switches_per_s", known, r->ctx_switches_per_s, 1) ||
        !yyjson_mut_obj_add_uint(doc, o, "private_ws_bytes", r->private_ws_bytes) ||
        !yyjson_mut_obj_add_uint(doc, o, "commit_bytes", r->commit_bytes) ||
        !yyjson_mut_obj_add_uint(doc, o, "handles", r->handles) ||
        !proc_rows_add_rate(doc, o, "io_read_bytes_per_s", known, r->io_read_bytes_per_s, 0) ||
        !proc_rows_add_rate(doc, o, "io_write_bytes_per_s", known, r->io_write_bytes_per_s, 0) ||
        !proc_rows_add_rate(doc, o, "gpu_pct", r->gpu_known, r->gpu_pct, 1) ||
        !(r->gpu_known ? yyjson_mut_obj_add_uint(doc, o, "gpu_dedicated_bytes", r->gpu_dedicated_bytes)
                       : yyjson_mut_obj_add_null(doc, o, "gpu_dedicated_bytes"))) {
        return NULL;
    }
    if (grouped) {
        yyjson_mut_val *pids = yyjson_mut_arr(doc);
        size_t i;
        for (i = 0; pids != NULL && i < r->pid_count; i++) {
            if (!yyjson_mut_arr_add_uint(doc, pids, r->pids[i])) {
                return NULL;
            }
        }
        if (pids == NULL || !yyjson_mut_obj_add_uint(doc, o, "process_count", r->members) ||
            !yyjson_mut_obj_add_val(doc, o, "pids", pids)) {
            return NULL;
        }
    }
    return o;
}
