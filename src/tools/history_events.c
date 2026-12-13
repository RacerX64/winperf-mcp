/*
 * history_events.c - the process list of `history` metric=processes (TOOLS.md section 12): the
 * listed processes, the runs of repeated short-lived ones (schema 5, owner 2026-12-03, A1),
 * their counts, and the starts and exits after the buckets' end (B1). Also the helpers both
 * output files use (history_out.h). Pure, like history.c.
 */
#include <string.h>

#include "core/hist_time.h"
#include "core/text.h"
#include "core/timefmt.h"
#include "tools/history_out.h"
#include "tools/proc_rows.h"

bool history_add_utc(const out_ctx *o, yyjson_mut_val *obj, const char *key, uint64_t axis_qpc)
{
    char buf[32];
    wp_filetime_to_iso(hist_axis_to_wall(o->ring, o->shift_qpc, axis_qpc, o->now_axis_qpc, o->now_wall), buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(o->doc, obj, key, buf);
}

bool history_add_filetime(yyjson_mut_doc *doc, yyjson_mut_val *obj, const char *key, uint64_t ft)
{
    char buf[32];
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, obj, key, buf);
}

bool history_add_name(yyjson_mut_doc *doc, yyjson_mut_val *obj, const char *key, const char *name)
{
    char clean[HIST_NAME_MAX];
    (void)text_clean(clean, sizeof clean, name, strlen(name), HIST_NAME_MAX - 1u, 0u);
    return yyjson_mut_obj_add_strcpy(doc, obj, key, clean);
}

/* A start or an exit's source: "etw" or "snapshots" (P3-3); null when the ring does not hold
 * that half. */
static bool add_source(yyjson_mut_doc *doc, yyjson_mut_val *e, const char *key, bool have, bool etw)
{
    return have ? yyjson_mut_obj_add_str(doc, e, key, etw ? "etw" : "snapshots") : yyjson_mut_obj_add_null(doc, e, key);
}

/* Exactly one exit form per exited process (P3-4): from the session, the exact time and code;
 * from snapshots, the bracket between two of them; still running, neither. */
static bool add_exit(const out_ctx *o, yyjson_mut_val *e, const hq_event *v)
{
    yyjson_mut_doc *doc = o->doc;
    bool exact = v->exited && v->exit_exact, bracket = v->exited && !v->exit_exact;
    return (exact ? (v->exit_100ns != 0u ? history_add_filetime(doc, e, "exited_utc", v->exit_100ns)
                                         : history_add_utc(o, e, "exited_utc", v->exited_before_qpc))
                  : yyjson_mut_obj_add_null(doc, e, "exited_utc")) &&
           (exact && v->has_exit_code ? yyjson_mut_obj_add_uint(doc, e, "exit_code", v->exit_code)
                                      : yyjson_mut_obj_add_null(doc, e, "exit_code")) &&
           (bracket ? history_add_utc(o, e, "exited_after_utc", v->exited_after_qpc)
                    : yyjson_mut_obj_add_null(doc, e, "exited_after_utc")) &&
           (bracket ? history_add_utc(o, e, "exited_before_utc", v->exited_before_qpc)
                    : yyjson_mut_obj_add_null(doc, e, "exited_before_utc"));
}

static yyjson_mut_val *events_json(const out_ctx *o, const hist_query *q)
{
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && i < q->event_count && i < HQ_MAX_EVENTS; i++) {
        const hq_event *v = &q->events[i];
        yyjson_mut_val *e = yyjson_mut_obj(doc);
        /* name_cut only when true, the one key not in every row (owner's E2: the worst case is
         * near its limit); parent_pid null when the parent is not known (E4) */
        if (e == NULL || !history_add_name(doc, e, "name", v->name) ||
            (v->name_cut && !yyjson_mut_obj_add_bool(doc, e, "name_cut", true)) ||
            !yyjson_mut_obj_add_uint(doc, e, "pid", v->pid) ||
            !(v->parent_pid != 0u ? yyjson_mut_obj_add_uint(doc, e, "parent_pid", v->parent_pid)
                                  : yyjson_mut_obj_add_null(doc, e, "parent_pid")) ||
            !(v->parent_name[0] != '\0' ? history_add_name(doc, e, "parent_name", v->parent_name)
                                        : yyjson_mut_obj_add_null(doc, e, "parent_name")) ||
            !history_add_filetime(doc, e, "started_utc", v->create_100ns) ||
            !add_source(doc, e, "start_source", v->start_seen, v->start_exact) ||
            !add_source(doc, e, "exit_source", v->exited, v->exit_exact) || !add_exit(o, e, v) ||
            !(v->seen_samples >= 0 ? yyjson_mut_obj_add_uint(doc, e, "seen_samples", (uint64_t)v->seen_samples)
                                   : yyjson_mut_obj_add_null(doc, e, "seen_samples")) ||
            !yyjson_mut_arr_append(arr, e)) {
            return NULL;
        }
    }
    return arr;
}

/* One run (A1): every key always present, so all runs have the same shape. */
static yyjson_mut_val *run_json(const out_ctx *o, const hq_run *r)
{
    yyjson_mut_doc *doc = o->doc;
    yyjson_mut_val *e = yyjson_mut_obj(doc), *codes = yyjson_mut_arr(doc);
    uint8_t i;
    if (e == NULL || codes == NULL) return NULL;
    for (i = 0; i < r->code_count && i < HQ_RUN_CODES; i++) {
        yyjson_mut_val *c = yyjson_mut_obj(doc);
        if (c == NULL || !yyjson_mut_obj_add_uint(doc, c, "code", r->codes[i].code) ||
            !yyjson_mut_obj_add_uint(doc, c, "count", r->codes[i].count) || !yyjson_mut_arr_append(codes, c)) {
            return NULL;
        }
    }
    if (!history_add_name(doc, e, "name", r->name) ||
        !(r->parent_name[0] != '\0' ? history_add_name(doc, e, "parent_name", r->parent_name)
                                    : yyjson_mut_obj_add_null(doc, e, "parent_name")) ||
        !(r->parent_pids == 1u ? yyjson_mut_obj_add_uint(doc, e, "parent_pid", r->parent_pid)
                               : yyjson_mut_obj_add_null(doc, e, "parent_pid")) ||
        !yyjson_mut_obj_add_uint(doc, e, "parent_pids", r->parent_pids) ||
        !yyjson_mut_obj_add_uint(doc, e, "count", r->count) ||
        !history_add_filetime(doc, e, "first_started_utc", r->first_100ns) ||
        !history_add_filetime(doc, e, "last_started_utc", r->last_100ns) ||
        !proc_rows_add_rate(doc, e, "every_s_median", true, r->every_s_median, 2) ||
        !proc_rows_add_rate(doc, e, "lifetime_ms_min", true, r->life_ms_min, 0) ||
        !proc_rows_add_rate(doc, e, "lifetime_ms_median", true, r->life_ms_median, 0) ||
        !proc_rows_add_rate(doc, e, "lifetime_ms_max", true, r->life_ms_max, 0) ||
        !yyjson_mut_obj_add_val(doc, e, "exit_codes", codes) ||
        !yyjson_mut_obj_add_uint(doc, e, "exit_codes_more", r->codes_more) ||
        !yyjson_mut_obj_add_uint(doc, e, "exits_nonzero", r->nonzero)) {
        return NULL;
    }
    return e;
}

static yyjson_mut_val *runs_json(const out_ctx *o, const hist_query *q)
{
    yyjson_mut_val *arr = yyjson_mut_arr(o->doc);
    size_t i;
    for (i = 0; arr != NULL && i < q->run_count && i < HQ_MAX_RUNS; i++) {
        if (!yyjson_mut_arr_append(arr, run_json(o, &q->runs[i]))) return NULL;
    }
    return arr;
}

static yyjson_mut_val *after_json(yyjson_mut_doc *doc, const hist_query *q, bool ct_given)
{
    yyjson_mut_val *e;
    if (!ct_given) return yyjson_mut_null(doc);
    e = yyjson_mut_obj(doc);
    if (e == NULL || !yyjson_mut_obj_add_uint(doc, e, "starts", q->after_starts) ||
        !yyjson_mut_obj_add_uint(doc, e, "exits", q->after_exits)) {
        return NULL;
    }
    return e;
}

bool history_add_processes(const out_ctx *o, yyjson_mut_val *d, const hist_query *q, uint64_t events_dropped)
{
    yyjson_mut_doc *doc = o->doc;
    return yyjson_mut_obj_add_val(doc, d, "after_complete_through", after_json(doc, q, o->ends_at_ct)) &&
           yyjson_mut_obj_add_bool(doc, d, "coalesce", q->coalesce) &&
           yyjson_mut_obj_add_val(doc, d, "runs", runs_json(o, q)) &&
           yyjson_mut_obj_add_uint(doc, d, "runs_total", q->runs_total) &&
           yyjson_mut_obj_add_uint(doc, d, "runs_shown", q->run_count) &&
           yyjson_mut_obj_add_uint(doc, d, "runs_omitted", q->runs_total - q->run_count) &&
           yyjson_mut_obj_add_uint(doc, d, "runs_omitted_processes", q->runs_omitted_processes) &&
           yyjson_mut_obj_add_val(doc, d, "events", events_json(o, q)) &&
           yyjson_mut_obj_add_val(doc, d, "name_filter", history_name_json(doc, o->name, q->matched)) &&
           yyjson_mut_obj_add_uint(doc, d, "events_total", q->events_in_period) &&
           yyjson_mut_obj_add_uint(doc, d, "events_shown", q->event_count) &&
           yyjson_mut_obj_add_uint(doc, d, "events_dropped_at_capture", events_dropped);
}
