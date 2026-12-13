/*
 * cpu_core_activity.c - the `cpu_core_activity` tool (docs/TOOLS.md section 4).
 *
 * One window over the long-lived `cores` PDH set (\Processor Information(*), 16 counters;
 * core/cpu_cores.h, verified in Phase 2; % Performance Limit and its flags added in Phase 5),
 * opened before the window starts. GetSystemTimes
 * is read at both ends of the same window as a cross-check of the total. Each logical
 * processor is labelled with its physical core and efficiency class (core/cpu_topology.h).
 * Opens no process.
 *
 * detail=summary (the default since schema_version 3) returns the summary, one line per
 * core class, the unparked processors and at most six notable rows (cores_compact.c);
 * detail=full returns every row, as before.
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_cpu_core_activity.c uses the fake.
 */
#include <stdio.h>
#include <string.h>

#include "core/cpu_cores.h"
#include "core/cpu_topology.h"
#include "core/pdh_status.h"
#include "core/proc_delta.h" /* proc_qpc_to_100ns */
#include "core/sys_delta.h"
#include "tools/args.h"
#include "tools/cores_parts.h"
#include "tools/envelope.h"
#include "tools/proc_rows.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"window_seconds", "detail"};
static const char *const details[] = {"summary", "full"};

typedef struct window {
    sys_snapshot sys0, sys1;
    pdh_result pdh[CM_COUNT];
    wp_status pdh_status; /* WP_OK, or why there are no per-core figures */
} window;

/* The slot is acquired before the first sample (so a first call does not measure its own
 * setup); PDH and GetSystemTimes are then read back to back at each end. */
static wp_status take_window(tool_call *call, tool_ctx *ctx, uint32_t seconds, window *w)
{
    pdh_set *set = NULL;
    wp_status st;

    w->pdh_status = pdh_slot_acquire(ctx, &ctx->cores, cpu_core_paths, CM_COUNT, &set);
    if (set != NULL && (w->pdh_status = ctx->ops->pdh_collect(set, NULL, NULL)) != WP_OK) {
        pdh_slot_failed(ctx, &ctx->cores, w->pdh_status);
        set = NULL;
    }
    if ((st = ctx->ops->sys_snapshot(call->arena, &w->sys0)) != WP_OK) {
        return st;
    }
    ctx->ops->sleep_ms(seconds * 1000u);
    if (set != NULL && (w->pdh_status = ctx->ops->pdh_collect(set, NULL, NULL)) != WP_OK) {
        pdh_slot_failed(ctx, &ctx->cores, w->pdh_status);
        set = NULL;
    }
    if ((st = ctx->ops->sys_snapshot(call->arena, &w->sys1)) != WP_OK) {
        return st;
    }
    if (set != NULL && (w->pdh_status = ctx->ops->pdh_read(set, call->arena, w->pdh)) != WP_OK) {
        if (w->pdh_status == WP_ERR_NOMEM) {
            return w->pdh_status;
        }
        pdh_slot_failed(ctx, &ctx->cores, w->pdh_status);
    }
    return WP_OK;
}

/* {"group", "number", "pct"} for one picked core, or null. */
static yyjson_mut_val *pick(yyjson_mut_doc *doc, const core_table *t, int index, core_metric m)
{
    yyjson_mut_val *o;
    if (index < 0) {
        return yyjson_mut_null(doc);
    }
    o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "group", t->rows[index].group) ||
        !yyjson_mut_obj_add_uint(doc, o, "number", t->rows[index].number) ||
        !proc_rows_add_rate(doc, o, "pct", true, t->rows[index].value[m], 1)) {
        return NULL;
    }
    return o;
}

/* "PDH_CSTATUS_INVALID_DATA" or "status 0x...": a CStatus that PDH set on a refused value.
 * A refused value whose CStatus says "valid" cannot come from PDH (only from a test or a
 * row that a counter did not list at all), so it is reported as "no value". */
static void status_text(char *buf, size_t cap, uint32_t code)
{
    const char *name = pdh_status_name(code);
    if (code == WP_PDH_CSTATUS_VALID_DATA || code == WP_PDH_CSTATUS_NEW_DATA) {
        (void)snprintf(buf, cap, "no value");
    } else if (name != NULL) {
        (void)snprintf(buf, cap, "%s", name);
    } else {
        (void)snprintf(buf, cap, "status 0x%08X", (unsigned)code);
    }
}

/* The reason for a counter valid on only some processors (Issue #14): how many, which ones
 * (at most four, then "+N more"), PDH's status for each, and what the first status means.
 * The usual case, one processor over a 1 s window, then reads:
 *   "PDH marked % Processor Time invalid on 1 of 24 processors: 0,7 PDH_CSTATUS_INVALID_DATA
 *    (the raw value was lower than the previous one, or the system timer was off; seen with
 *    1 s windows, not yet with the default 5 s)"
 * Processors are separated by ";" because their ids ("0,7") already hold a comma. Each
 * snprintf writes at most the room left (cap - used), so the text is cut, never overrun. */
static void partial_reason(char *reason, size_t cap, const core_table *t, core_metric m, size_t invalid)
{
    const char *counter = cpu_core_paths[m] + sizeof "\\Processor Information(*)\\" - 1u;
    const char *first = NULL; /* the meaning of the first PDH status listed */
    bool short_window = false;
    uint32_t code;
    size_t used, i, listed = 0;
    int n = snprintf(reason, cap, "PDH marked %s invalid on %u of %u processors:", counter,
                     (unsigned)invalid, (unsigned)t->count);
    used = n > 0 && (size_t)n < cap ? (size_t)n : cap - 1u;
    for (i = 0; i < t->count && listed < 4u; i++) {
        char st[48];
        if (t->rows[i].valid[m]) {
            continue;
        }
        code = t->rows[i].cstatus[m];
        status_text(st, sizeof st, code);
        if (first == NULL && code != WP_PDH_CSTATUS_VALID_DATA && code != WP_PDH_CSTATUS_NEW_DATA) {
            first = pdh_status_meaning(code);
            short_window = code == WP_PDH_CSTATUS_INVALID_DATA || code == WP_PDH_CALC_NEGATIVE_DENOMINATOR ||
                           code == WP_PDH_CALC_NEGATIVE_TIMEBASE || code == WP_PDH_CALC_NEGATIVE_VALUE;
        }
        n = snprintf(reason + used, cap - used, "%s %s %s", listed > 0 ? ";" : "", t->rows[i].id, st);
        used = n > 0 && (size_t)n < cap - used ? used + (size_t)n : cap - 1u;
        listed++;
    }
    if (invalid > listed) {
        n = snprintf(reason + used, cap - used, "; +%u more", (unsigned)(invalid - listed));
        used = n > 0 && (size_t)n < cap - used ? used + (size_t)n : cap - 1u;
    }
    if (first != NULL) {
        (void)snprintf(reason + used, cap - used, " (%s%s)", first,
                       short_window ? "; seen with 1 s windows, not yet with the default 5 s" : "");
    }
}

/* Counters PDH refused, and counters valid on only some cores: one degraded[] entry each. */
static wp_status counter_problems(tool_call *call, envelope *env, const window *w, const core_table *t)
{
    size_t m, i;
    wp_status st;
    for (m = 0; m < CM_COUNT; m++) {
        char field[48], reason[400];
        size_t invalid = 0;
        for (i = 0; i < t->count; i++) {
            invalid += t->rows[i].valid[m] ? 0u : 1u;
        }
        if (invalid == 0 || m == CM_FREQ_MHZ) {
            continue;
        }
        (void)snprintf(field, sizeof field, "cores.%s", cpu_core_names[m]);
        if (!w->pdh[m].ok) {
            const char *name = pdh_status_name(w->pdh[m].pdh_status);
            (void)snprintf(reason, sizeof reason, "PDH refused %s (status 0x%08X%s%s)", cpu_core_paths[m],
                           (unsigned)w->pdh[m].pdh_status, name != NULL ? ", " : "", name != NULL ? name : "");
        } else {
            partial_reason(reason, sizeof reason, t, (core_metric)m, invalid);
        }
        if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

/* The topology labels (physical core, efficiency class); a refusal leaves every row
 * unlabelled and says why. *ok tells whether the labels are there. */
static wp_status read_topology(tool_call *call, envelope *env, tool_ctx *ctx, cpu_topology *topo, bool *ok)
{
    wp_status st = ctx->ops->cpu_topology_read(call->arena, topo);
    *ok = st == WP_OK;
    if (st == WP_ERR_NOMEM) {
        return st;
    }
    if (st != WP_OK) {
        char reason[96];
        (void)snprintf(reason, sizeof reason, "GetLogicalProcessorInformationEx failed (Win32 error %u)",
                       (unsigned)topo->error);
        memset(topo, 0, sizeof *topo); /* after the error is used: no rows to label */
        if ((st = envelope_degraded(env, call, "cores.physical_core", reason)) != WP_OK ||
            (st = envelope_degraded(env, call, "cores.efficiency_class", reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

/* Counts, then either every row (full) or the compact view with "cores": null (summary). */
static wp_status add_cores(tool_call *call, envelope *env, const core_table *t, const cpu_topology *topo,
                           bool topo_ok, bool full)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *data = env->data;
    size_t i;

    if (!yyjson_mut_obj_add_bool(doc, data, "hybrid", topo_ok && topo->max_class > 0) ||
        !yyjson_mut_obj_add_uint(doc, data, "logical_count", t->count) ||
        !(topo_ok ? yyjson_mut_obj_add_uint(doc, data, "physical_count", topo->core_count)
                  : yyjson_mut_obj_add_null(doc, data, "physical_count"))) {
        return WP_ERR_NOMEM;
    }
    if (!full) {
        return yyjson_mut_obj_add_null(doc, data, "cores") ? cores_add_compact(doc, data, t, topo, call->arena)
                                                           : WP_ERR_NOMEM;
    }
    {
        yyjson_mut_val *arr = yyjson_mut_arr(doc);
        if (arr == NULL) {
            return WP_ERR_NOMEM;
        }
        for (i = 0; i < t->count; i++) {
            if (!yyjson_mut_arr_append(arr, cores_row_json(doc, &t->rows[i], topo))) {
                return WP_ERR_NOMEM;
            }
        }
        return yyjson_mut_obj_add_val(doc, data, "cores", arr) ? WP_OK : WP_ERR_NOMEM;
    }
}

/* Mean over cores of c1 + c2 + c3; null unless all three are known on every core. */
static bool idle_residency(const core_table *t, double *out)
{
    double sum = 0.0;
    size_t i;
    for (i = 0; i < t->count; i++) {
        const core_row *r = &t->rows[i];
        if (!r->valid[CM_C1_PCT] || !r->valid[CM_C2_PCT] || !r->valid[CM_C3_PCT]) {
            return false;
        }
        sum += r->value[CM_C1_PCT] + r->value[CM_C2_PCT] + r->value[CM_C3_PCT];
    }
    *out = t->count > 0 ? sum / (double)t->count : 0.0;
    return t->count > 0;
}

static wp_status add_summary(tool_call *call, envelope *env, const window *w, const core_table *t)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *s = yyjson_mut_obj(doc);
    sys_delta d;
    double idle = 0.0, nominal = 0.0;
    bool idle_ok = idle_residency(t, &idle), nominal_ok = false;
    size_t i;

    for (i = 0; i < t->count && !nominal_ok; i++) {
        nominal_ok = t->rows[i].valid[CM_FREQ_MHZ];
        nominal = t->rows[i].value[CM_FREQ_MHZ];
    }
    if (sys_delta_compute(&w->sys0, &w->sys1, &d) != WP_OK) {
        d.rates_valid = false;
    }
    if (s == NULL || !yyjson_mut_obj_add_val(doc, s, "busiest", pick(doc, t, t->busiest, CM_TOTAL_PCT)) ||
        !yyjson_mut_obj_add_val(doc, s, "max_dpc", pick(doc, t, t->max_dpc, CM_DPC_PCT)) ||
        !yyjson_mut_obj_add_val(doc, s, "max_interrupt", pick(doc, t, t->max_interrupt, CM_INTERRUPT_PCT)) ||
        !proc_rows_add_rate(doc, s, "idle_residency_pct", idle_ok, idle, 1) ||
        !proc_rows_add_rate(doc, s, "nominal_mhz", nominal_ok, nominal, 0) ||
        !proc_rows_add_rate(doc, s, "total_pct", t->has_total && t->total.valid[CM_TOTAL_PCT],
                            t->total.value[CM_TOTAL_PCT], 2) ||
        !proc_rows_add_rate(doc, s, "get_system_times_total_pct", d.rates_valid, d.cpu_total_pct, 2) ||
        !yyjson_mut_obj_add_val(doc, env->data, "summary", s) ||
        !yyjson_mut_obj_add_null(doc, env->data, "driver_attribution")) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    envelope env;
    arg_reader r;
    uint32_t window_seconds = 5;
    size_t detail = 0;
    cpu_topology topo;
    bool topo_ok = false;
    window *w;
    core_table table;
    char reason[96];
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) {
        return tool_fail(call, "cpu_core_activity is not available in this server mode");
    }
    if ((st = envelope_begin(&env, call, "cpu_core_activity")) != WP_OK) {
        return st;
    }
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_uint(&r, "window_seconds", 5, 1, 10, &window_seconds);
    if (st == WP_OK) st = arg_choice(&r, "detail", details, sizeof details / sizeof details[0], 0, &detail);
    if (st == WP_ERR_INVALID) {
        return tool_fail(call, "%s", r.error);
    }
    if (st != WP_OK) {
        return st;
    }
    if ((w = arena_alloc(call->arena, sizeof *w)) == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = take_window(call, ctx, window_seconds, w)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the system CPU times could not be read (%s)", wp_status_name(st));
    }
    if (w->sys1.qpc > w->sys0.qpc) {
        env.window_ms_actual = (proc_qpc_to_100ns(w->sys1.qpc - w->sys0.qpc, w->sys1.qpc_frequency) + 5000u) / 10000u;
    }
    memset(&table, 0, sizeof table);
    table.busiest = table.max_dpc = table.max_interrupt = -1;
    if (w->pdh_status == WP_OK) {
        if ((st = cpu_cores_build(w->pdh, call->arena, &table)) != WP_OK) {
            return st;
        }
        if ((st = counter_problems(call, &env, w, &table)) != WP_OK) {
            return st;
        }
    } else {
        (void)snprintf(reason, sizeof reason, "processor counters unavailable (%s)", wp_status_name(w->pdh_status));
        if ((st = envelope_degraded(&env, call, "cores", reason)) != WP_OK) {
            return st;
        }
    }
    memset(&topo, 0, sizeof topo);
    if ((st = read_topology(call, &env, ctx, &topo, &topo_ok)) != WP_OK ||
        (st = add_cores(call, &env, &table, &topo, topo_ok, detail == 1)) != WP_OK ||
        (st = add_summary(call, &env, w, &table)) != WP_OK) {
        return st;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_cpu_core_activity = {
    "cpu_core_activity",
    "Per-core CPU: load, DPC and interrupt time, idle states, frequency",
    "Per-core CPU over a sampling window (window_seconds, default 5). By default "
    "(detail=summary) it returns the summary, one line per core class (by_class: mean and "
    "max load, frequency, parked and throttled counts), the unparked processor numbers, and "
    "at most 6 notable rows, each with why it is listed: busiest, busy (20% or more), "
    "max_dpc, max_interrupt (above 0.5%), throttled, invalid; cores is null. detail=full "
    "returns every logical processor instead. A row has busy, user and kernel time (kernel "
    "includes DPC and interrupt time), DPC and interrupt time and rates, C1/C2/C3 idle-state "
    "residency, perf_pct (100 = nominal frequency, above = turbo, not a fault), "
    "perf_limit_pct (below 100 = Windows says power policy, a power budget or heat limits "
    "this processor: throttled), parked. physical_core says which logical processors share "
    "a core; efficiency_class tells performance cores (higher) from efficiency cores on "
    "hybrid CPUs (hybrid: true). Use it for stutter, audio crackle or input lag (DPC and "
    "interrupt time), or when one core is suspected. Windows moves a busy thread between "
    "processors, so one thread at 100% may show as two or three rows at 40-80%: to find that "
    "thread's process, use top_processes with sort_by=core_peg. parked is the state at the "
    "end of the window, so a row can be busy and parked. Per-core figures over short windows "
    "are noisy (Windows counts CPU time in about 15.6 ms ticks): prefer the default window. "
    "Which driver causes DPC time needs a trace (not available: driver_attribution is null).",
    wp_schema_cpu_core_activity_input,
    wp_schema_cpu_core_activity_output,
    handler,
};
