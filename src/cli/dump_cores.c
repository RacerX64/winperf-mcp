/*
 * dump_cores.c - `--dump cores`: per-logical-processor activity over a window, from the
 * \Processor Information(*) PDH counters, plus a cross-check of the total against
 * GetSystemTimes measured over the same window.
 *
 * Arguments (docs/TOOLS.md "Developer mode"):
 *   window_ms  2000   100-10000
 */
#include "cli/dump.h"
#include "core/cpu_cores.h"
#include "core/pdh_status.h"   /* pdh_status_name */
#include "core/proc_delta.h"   /* proc_qpc_to_100ns */
#include "core/proc_snapshot.h" /* proc_window_sleep */
#include "core/sys_delta.h"

/* Milliseconds from QPC tick `a` to tick `b` (negative if b is earlier), for diagnostics. */
static double qpc_ms(uint64_t a, uint64_t b, uint64_t freq)
{
    if (freq == 0) {
        return 0.0;
    }
    return b >= a ? (double)proc_qpc_to_100ns(b - a, freq) / 10000.0
                  : -(double)proc_qpc_to_100ns(a - b, freq) / 10000.0;
}

static bool add_metric(yyjson_mut_doc *doc, yyjson_mut_val *o, const core_row *row, core_metric m)
{
    const char *key = cpu_core_names[m];
    if (!row->valid[m]) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    if (m == CM_PARKING) {
        return yyjson_mut_obj_add_bool(doc, o, key, row->value[m] != 0.0);
    }
    return yyjson_mut_obj_add_real(doc, o, key, dump_round(row->value[m], 2));
}

static yyjson_mut_val *row_json(yyjson_mut_doc *doc, const core_row *row, bool with_position)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    int m;
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "id", row->id)) {
        return NULL;
    }
    if (with_position &&
        (!yyjson_mut_obj_add_uint(doc, o, "group", row->group) ||
         !yyjson_mut_obj_add_uint(doc, o, "number", row->number))) {
        return NULL;
    }
    for (m = 0; m < CM_COUNT; m++) {
        if (!add_metric(doc, o, row, (core_metric)m)) {
            return NULL;
        }
    }
    return o;
}

/* {"group": 0, "number": 7, "pct": 99.2}, or null when no core had a valid value.
 * Two integers rather than PDH's "0,7" string, so a reader never has to parse it. */
static yyjson_mut_val *pick_json(yyjson_mut_doc *doc, const core_table *t, int index, core_metric m)
{
    yyjson_mut_val *o;
    if (index < 0) {
        return yyjson_mut_null(doc);
    }
    o = yyjson_mut_obj(doc);
    if (o == NULL ||
        !yyjson_mut_obj_add_uint(doc, o, "group", t->rows[index].group) ||
        !yyjson_mut_obj_add_uint(doc, o, "number", t->rows[index].number) ||
        !yyjson_mut_obj_add_real(doc, o, "pct", dump_round(t->rows[index].value[m], 2))) {
        return NULL;
    }
    return o;
}

wp_status dump_cores(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    system_args args;
    pdh_set *set = NULL;
    pdh_result results[CM_COUNT];
    core_table table;
    sys_snapshot s0, s1;
    sys_delta sd;
    uint64_t qpc0 = 0, qpc1 = 0, ft0 = 0, ft1 = 0, window_100ns = 0;
    yyjson_mut_val *cores, *summary, *check;
    size_t i;
    wp_status st;

    if ((st = dump_read_system_args(ctx, &args)) != WP_OK) {
        return st;
    }
    if ((st = pdh_set_open(ctx->arena, cpu_core_paths, CM_COUNT, &set)) != WP_OK) {
        return st;
    }
    /* Both sources are sampled back to back at each end of the same window. */
    if ((st = pdh_set_collect(set, &qpc0, &ft0)) != WP_OK ||
        (st = sys_snapshot_take(ctx->arena, &s0)) != WP_OK) {
        pdh_set_close(set);
        return st;
    }
    proc_window_sleep(args.window_ms);
    if ((st = pdh_set_collect(set, &qpc1, &ft1)) != WP_OK ||
        (st = sys_snapshot_take(ctx->arena, &s1)) != WP_OK ||
        (st = pdh_set_read(set, ctx->arena, results)) != WP_OK) {
        pdh_set_close(set);
        return st;
    }
    pdh_set_close(set);
    if ((st = cpu_cores_build(results, ctx->arena, &table)) != WP_OK) {
        return st;
    }
    if (sys_delta_compute(&s0, &s1, &sd) != WP_OK) {
        sd.rates_valid = false;
    }
    if (qpc1 > qpc0) {
        window_100ns = proc_qpc_to_100ns(qpc1 - qpc0, s1.qpc_frequency);
    }

    /* A counter PDH refused (an older CPU without C3 states, a missing counter) is said
     * plainly rather than shown as zeros. */
    for (i = 0; i < CM_COUNT; i++) {
        if (!results[i].ok) {
            char reason[64];
            (void)snprintf(reason, sizeof reason, "PDH status 0x%08X", (unsigned)results[i].pdh_status);
            if (!dump_degraded(ctx, results[i].path, reason)) {
                return WP_ERR_NOMEM;
            }
        }
    }
    /* A counter PDH read but marked invalid on some processors (COLLECTOR_NOTES 11: now and
     * then on one processor over a short window): one entry per processor and counter, with
     * PDH's status, so a null value is always explained (stdio_e2e checks that). */
    for (i = 0; i < CM_COUNT; i++) {
        size_t r;
        if (!results[i].ok || i == CM_FREQ_MHZ) {
            continue;
        }
        for (r = 0; r < table.count; r++) {
            char field[64], reason[96];
            const char *name;
            if (table.rows[r].valid[i]) {
                continue;
            }
            name = pdh_status_name(table.rows[r].cstatus[i]);
            (void)snprintf(field, sizeof field, "cores[%s].%s", table.rows[r].id, cpu_core_names[i]);
            (void)snprintf(reason, sizeof reason, "PDH status 0x%08X%s%s", (unsigned)table.rows[r].cstatus[i],
                           name != NULL ? " " : "", name != NULL ? name : "");
            if (!dump_degraded(ctx, field, reason)) {
                return WP_ERR_NOMEM;
            }
        }
    }

    cores = yyjson_mut_arr(doc);
    summary = yyjson_mut_obj(doc);
    check = yyjson_mut_obj(doc);
    if (cores == NULL || summary == NULL || check == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < table.count; i++) {
        if (!yyjson_mut_arr_append(cores, row_json(doc, &table.rows[i], true))) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(doc, summary, "busiest", pick_json(doc, &table, table.busiest, CM_TOTAL_PCT)) ||
        !yyjson_mut_obj_add_val(doc, summary, "max_dpc", pick_json(doc, &table, table.max_dpc, CM_DPC_PCT)) ||
        !yyjson_mut_obj_add_val(doc, summary, "max_interrupt",
                                pick_json(doc, &table, table.max_interrupt, CM_INTERRUPT_PCT)) ||
        /* Two Windows paths, one window: PDH's _Total and GetSystemTimes. */
        !(table.has_total && table.total.valid[CM_TOTAL_PCT]
              ? yyjson_mut_obj_add_real(doc, check, "pdh_total_pct", dump_round(table.total.value[CM_TOTAL_PCT], 2))
              : yyjson_mut_obj_add_null(doc, check, "pdh_total_pct")) ||
        !(sd.rates_valid ? yyjson_mut_obj_add_real(doc, check, "get_system_times_total_pct", dump_round(sd.cpu_total_pct, 2))
                         : yyjson_mut_obj_add_null(doc, check, "get_system_times_total_pct")) ||
        /* How well the two windows line up: their lengths, and how far each source's
         * reading lagged the PDH one at the start and at the end (all from QPC). */
        !yyjson_mut_obj_add_real(doc, check, "pdh_window_ms", dump_round(qpc_ms(qpc0, qpc1, s1.qpc_frequency), 3)) ||
        !yyjson_mut_obj_add_real(doc, check, "get_system_times_window_ms",
                                 dump_round(qpc_ms(s0.qpc, s1.qpc, s1.qpc_frequency), 3)) ||
        !yyjson_mut_obj_add_real(doc, check, "start_offset_ms", dump_round(qpc_ms(qpc0, s0.qpc, s1.qpc_frequency), 3)) ||
        !yyjson_mut_obj_add_real(doc, check, "end_offset_ms", dump_round(qpc_ms(qpc1, s1.qpc, s1.qpc_frequency), 3)) ||

        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_requested", args.window_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_actual", (window_100ns + 5000u) / 10000u) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_us_actual", window_100ns / 10u) ||
        !add_window_times(doc, ctx->root, ft0, ft1) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "logical_processors", s1.logical_processors) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "core_count", table.count) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "total",
                                table.has_total ? row_json(doc, &table.total, false) : yyjson_mut_null(doc)) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "summary", summary) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "cross_check", check) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "cores", cores)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
