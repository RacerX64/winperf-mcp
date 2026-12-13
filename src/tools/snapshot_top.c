/*
 * snapshot_top.c - system_snapshot's data.top: up to three processes per list, from the
 * window's two process snapshots (core/proc_delta.h, tools/proc_rows.h).
 */
#include <stdio.h>

#include "core/platform.h"
#include "core/proc_delta.h"
#include "tools/envelope.h"
#include "tools/proc_rows.h"
#include "tools/snapshot_parts.h"
#include "tools/tool.h"

#define TOP_PER_LIST 3u

/* ---- top lists ----------------------------------------------------------------------- */

/* `field` names the value with its unit, as top_processes names the same figure. */
static yyjson_mut_val *top_list(tool_call *call, proc_row *rows, size_t n, row_sort by, const char *field,
                                int decimals, wp_status *st)
{
    yyjson_mut_val *arr = yyjson_mut_arr(call->doc);
    size_t i, listed = 0;
    *st = WP_OK;
    if (arr == NULL || (*st = proc_rows_sort(rows, n, by, call->arena)) != WP_OK) {
        *st = WP_ERR_NOMEM; /* the only failure of either */
        return NULL;
    }
    for (i = 0; i < n && listed < TOP_PER_LIST; i++) {
        double v = by == ROW_SORT_CPU ? (rows[i].rates_known ? rows[i].cpu_pct_total : -1.0)
                                      : proc_row_value(&rows[i], by);
        char name[PROC_NAME_MAX];
        yyjson_mut_val *o;
        if (!(v > 0.0)) {
            break; /* sorted: the rest are zero or unknown, which says nothing */
        }
        proc_row_name(&rows[i], name, sizeof name);
        o = yyjson_mut_obj(call->doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(call->doc, o, "pid", rows[i].lead->proc->pid) ||
            !yyjson_mut_obj_add_strcpy(call->doc, o, "name", name) ||
            !(by == ROW_SORT_MEMORY ? yyjson_mut_obj_add_uint(call->doc, o, field, rows[i].private_ws_bytes)
                                    : proc_rows_add_rate(call->doc, o, field, true, v, decimals)) ||
            !yyjson_mut_arr_append(arr, o)) {
            *st = WP_ERR_NOMEM;
            return NULL;
        }
        listed++;
    }
    return arr;
}

wp_status snap_add_top(tool_call *call, envelope *env, const snap_sample *s)
{
    static const struct { const char *key; row_sort by; const char *field; int decimals; } lists[] = {
        {"cpu", ROW_SORT_CPU, "cpu_pct_total", 3},
        {"core_peg", ROW_SORT_CORE_PEG, "hottest_thread_pct", 2},
        {"memory", ROW_SORT_MEMORY, "private_ws_bytes", 0},
        {"io", ROW_SORT_IO, "io_bytes_per_s", 0},
        {"gpu", ROW_SORT_GPU, "gpu_pct", 1},   /* Phase 4: empty when the GPU counters fail */
    };
    yyjson_mut_val *top = yyjson_mut_obj(call->doc);
    proc_delta d;
    proc_row *rows = NULL;
    size_t n = 0, i;
    row_facts facts;
    wp_status st = s->proc_status;
    char reason[96];

    if (top == NULL) {
        return WP_ERR_NOMEM;
    }
    if (st == WP_OK) {
        st = proc_delta_compute(&s->proc0, &s->proc1, call->arena, &d);
    }
    if (st == WP_OK) {
        facts.after = &s->proc1;
        facts.self_pid = platform_pid();
        facts.foreground_pid = 0;
        facts.gpu = s->gpu.summary;
        st = proc_rows_build(&d, &facts, false, call->arena, &rows, &n);
    }
    if (st == WP_ERR_NOMEM) {
        return st;
    }
    if (st != WP_OK) {
        (void)snprintf(reason, sizeof reason, "the process list could not be read (%s)", wp_status_name(st));
        if ((st = envelope_degraded(env, call, "top", reason)) != WP_OK) {
            return st;
        }
        n = 0;
    }
    for (i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        yyjson_mut_val *arr = top_list(call, rows, n, lists[i].by, lists[i].field, lists[i].decimals, &st);
        if (arr == NULL) {
            return st;
        }
        if (!yyjson_mut_obj_add_val(call->doc, top, lists[i].key, arr)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(call->doc, env->data, "top", top) ? WP_OK : WP_ERR_NOMEM;
}
