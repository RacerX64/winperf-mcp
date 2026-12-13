/*
 * dump_procevents_out.c - the results part of `--dump procevents` (Phase 7 Step 0): the
 * events by (id, version) with their layouts, the FILETIME resolution, the delivery delay
 * and the consumer thread's cost. Read only after the consumer thread has ended.
 *
 * Cost (design 2.6): the consumer thread's cycles over the whole run, converted at the rate
 * measured on this machine, divided by the events.
 *   ceiling  everything the thread did, TDH parsing of every property included;
 *   floor    the same, less the TDH section, the first-event layout capture and the cost of
 *            the two cycle reads around each TDH section: what delivery alone costs.
 * The offset parser (design 2.2) adds a few field reads to the floor; the service measures it.
 */
#include "cli/dump_procevents.h"

#include <string.h>

#include "cli/dump.h"
#include "core/cost_stats.h"
#include "core/procev_parse.h" /* read_by_this_build */

static yyjson_mut_val *summary_json(dump_ctx *ctx, const uint64_t *v, size_t n, double div, int decimals)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    cost_summary s;
    if (o == NULL) {
        return NULL;
    }
    if (n == 0) {
        return yyjson_mut_obj_add_uint(doc, o, "count", 0) ? o : NULL;
    }
    if (cost_stats_summarize(v, n, ctx->arena, &s) != WP_OK ||
        !yyjson_mut_obj_add_uint(doc, o, "count", s.count) ||
        !yyjson_mut_obj_add_real(doc, o, "min", dump_round((double)s.min / div, decimals)) ||
        !yyjson_mut_obj_add_real(doc, o, "p50", dump_round((double)s.p50 / div, decimals)) ||
        !yyjson_mut_obj_add_real(doc, o, "p95", dump_round((double)s.p95 / div, decimals)) ||
        !yyjson_mut_obj_add_real(doc, o, "p99", dump_round((double)s.p99 / div, decimals)) ||
        !yyjson_mut_obj_add_real(doc, o, "max", dump_round((double)s.max / div, decimals)) ||
        !yyjson_mut_obj_add_real(doc, o, "mean", dump_round(s.mean / div, decimals))) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *layout_json(dump_ctx *ctx, const pev_key *k)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint32_t i;
    if (arr == NULL) {
        return NULL;
    }
    for (i = 0; i < k->prop_count && i < PEV_PROPS; i++) {
        const pev_prop *p = &k->props[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", p->name) ||
            !yyjson_mut_obj_add_uint(doc, o, "intype", p->intype) ||
            !yyjson_mut_obj_add_uint(doc, o, "outtype", p->outtype) ||
            !yyjson_mut_obj_add_uint(doc, o, "flags", p->flags) ||
            !yyjson_mut_obj_add_uint(doc, o, "size", p->size) ||
            !(p->offset >= 0 ? yyjson_mut_obj_add_int(doc, o, "offset", p->offset)
                             : yyjson_mut_obj_add_null(doc, o, "offset")) ||
            !yyjson_mut_arr_append(arr, o)) {
            return NULL;
        }
    }
    return arr;
}

/* Payloads as hex text, two characters a byte (no sprintf: DESIGN.md section 9). */
static yyjson_mut_val *payloads_json(dump_ctx *ctx, const pev_key *k)
{
    static const char hex[] = "0123456789abcdef";
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint32_t i;
    if (arr == NULL) {
        return NULL;
    }
    for (i = 0; i < PEV_PAYLOADS; i++) {
        const pev_payload *p = &k->payloads[i];
        size_t n = p->cut ? PEV_PAYLOAD_MAX : p->length, j;
        char *text;
        yyjson_mut_val *o;
        if (i < PEV_PAYLOADS - 1u && i >= k->payload_count) {
            continue; /* fewer than three events of this pair */
        }
        text = arena_alloc(ctx->arena, 2u * n + 1u);
        o = yyjson_mut_obj(doc);
        if (text == NULL || o == NULL) {
            return NULL;
        }
        for (j = 0; j < n; j++) {
            text[2u * j] = hex[p->bytes[j] >> 4];
            text[2u * j + 1u] = hex[p->bytes[j] & 15u];
        }
        text[2u * n] = '\0';
        if (!yyjson_mut_obj_add_str(doc, o, "which", i == PEV_PAYLOADS - 1u ? "longest" : "first") ||
            !yyjson_mut_obj_add_uint(doc, o, "header_flags", p->header_flags) ||
            !yyjson_mut_obj_add_uint(doc, o, "length", p->length) ||
            !yyjson_mut_obj_add_bool(doc, o, "cut", p->cut) ||
            !yyjson_mut_obj_add_strn(doc, o, "hex", text, 2u * n) ||
            !yyjson_mut_arr_append(arr, o)) {
            return NULL;
        }
    }
    return arr;
}

/* Kernel-Process starts (id 1) and stops (id 2): does this build read that version? Asked of the
 * parser itself (an empty payload: a version it has no table for answers PROCEV_UNSUPPORTED
 * before reading anything), so the CI step that records the runner's versions never keeps its
 * own list (owner, 2026-12-02, P1-5). null for every other event. */
static bool add_read_by_build(yyjson_mut_doc *doc, yyjson_mut_val *o, const pev_key *k)
{
    procev_raw raw;
    procev_event ev;
    if (k->source != (uint8_t)PEV_KERNEL_PROCESS || (k->id != 1u && k->id != 2u)) {
        return yyjson_mut_obj_add_null(doc, o, "read_by_this_build");
    }
    memset(&raw, 0, sizeof raw);
    raw.source = (uint8_t)PROCEV_SRC_KERNEL_PROCESS;
    raw.id = k->id;
    raw.version = k->version;
    return yyjson_mut_obj_add_bool(doc, o, "read_by_this_build", procev_parse(&raw, &ev) != PROCEV_UNSUPPORTED);
}

static bool add_events(dump_ctx *ctx, const pev_agg *a)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint32_t i;
    if (arr == NULL) {
        return false;
    }
    for (i = 0; i < a->key_count; i++) {
        const pev_key *k = &a->keys[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        static const char *const sources[] = {"kernel_process", "lost_event", "other"};
        if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "provider", sources[k->source < 3u ? k->source : 2u]) ||
            !yyjson_mut_obj_add_uint(doc, o, "id", k->id) ||
            !yyjson_mut_obj_add_uint(doc, o, "version", k->version) ||
            !add_read_by_build(doc, o, k) ||
            !yyjson_mut_obj_add_uint(doc, o, "opcode", k->opcode) ||
            !yyjson_mut_obj_add_uint(doc, o, "keyword", k->keyword) ||
            !yyjson_mut_obj_add_uint(doc, o, "count", k->count) ||
            !yyjson_mut_obj_add_uint(doc, o, "user_data_bytes_first", k->user_bytes_first) ||
            !yyjson_mut_obj_add_uint(doc, o, "layout_status", k->layout_status) ||
            !yyjson_mut_obj_add_uint(doc, o, "property_count", k->prop_count) ||
            !yyjson_mut_obj_add_val(doc, o, "properties", layout_json(ctx, k)) ||
            !yyjson_mut_obj_add_val(doc, o, "payloads", payloads_json(ctx, k)) ||
            !yyjson_mut_arr_append(arr, o)) {
            return false;
        }
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "by_event", arr) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "events_total", a->events) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "events_of_other_pairs", a->key_overflow) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "lost_event_markers", a->lost_markers[0]) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "lost_buffer_markers", a->lost_markers[1]) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "lost_file_markers", a->lost_markers[2]) &&
           yyjson_mut_obj_add_uint(doc, ctx->root, "tdh_failed", a->tdh_failed);
}

static bool add_times(dump_ctx *ctx, const pev_agg *a)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint32_t i, j;
    if (arr == NULL) {
        return false;
    }
    for (i = 0; i < a->time_count; i++) {
        const pev_time *t = &a->times[i];
        yyjson_mut_val *o = yyjson_mut_obj(doc), *samples = yyjson_mut_arr(doc);
        if (o == NULL || samples == NULL) {
            return false;
        }
        for (j = 0; j < t->sample_count; j++) {
            if (!yyjson_mut_arr_add_uint(doc, samples, t->samples[j])) {
                return false;
            }
        }
        if (!yyjson_mut_obj_add_strcpy(doc, o, "name", t->name) ||
            !yyjson_mut_obj_add_uint(doc, o, "values", t->count) ||
            !yyjson_mut_obj_add_uint(doc, o, "zero", t->zero) ||
            !yyjson_mut_obj_add_uint(doc, o, "not_whole_us", t->not_whole_us) ||
            !yyjson_mut_obj_add_uint(doc, o, "not_whole_ms", t->not_whole_ms) ||
            !yyjson_mut_obj_add_uint(doc, o, "not_on_15_625_ms_tick", t->off_tick) ||
            !yyjson_mut_obj_add_val(doc, o, "samples_filetime_100ns", samples) ||
            !yyjson_mut_arr_append(arr, o)) {
            return false;
        }
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "time_resolution", arr);
}

static bool add_cost(dump_ctx *ctx, const pev_agg *a, uint32_t seconds, double per_us, double timer_cyc,
                     uint64_t consumer_cycles)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    double total_us = (double)consumer_cycles / per_us;
    double tdh_us = (double)a->tdh_cycles_total / per_us;
    double layout_us = (double)a->layout_cycles_total / per_us;
    double timers = a->tdh ? 2.0 * (double)a->events : 0.0;
    double floor_us = total_us - tdh_us - layout_us - timers * timer_cyc / per_us;
    double ev = a->events > 0 ? (double)a->events : 1.0;

    if (floor_us < 0.0) {
        floor_us = 0.0;
    }
    return o != NULL && yyjson_mut_obj_add_real(doc, o, "cycles_per_us", dump_round(per_us, 1)) &&
           yyjson_mut_obj_add_real(doc, o, "cycle_read_cycles", dump_round(timer_cyc, 1)) &&
           yyjson_mut_obj_add_real(doc, o, "consumer_thread_us", dump_round(total_us, 1)) &&
           yyjson_mut_obj_add_real(doc, o, "tdh_section_us", dump_round(tdh_us, 1)) &&
           yyjson_mut_obj_add_real(doc, o, "layout_capture_us", dump_round(layout_us, 1)) &&
           yyjson_mut_obj_add_real(doc, o, "events_per_s", dump_round((double)a->events / (double)seconds, 3)) &&
           yyjson_mut_obj_add_real(doc, o, "ceiling_us_per_event", dump_round(total_us / ev, 2)) &&
           yyjson_mut_obj_add_real(doc, o, "floor_us_per_event", dump_round(floor_us / ev, 2)) &&
           yyjson_mut_obj_add_real(doc, o, "ceiling_pct_of_one_core",
                                   dump_round(total_us / ((double)seconds * 1e6) * 100.0, 4)) &&
           yyjson_mut_obj_add_real(doc, o, "floor_pct_of_one_core",
                                   dump_round(floor_us / ((double)seconds * 1e6) * 100.0, 4)) &&
           yyjson_mut_obj_add_val(doc, o, "tdh_section_us_per_event",
                                  summary_json(ctx, a->tdh_cycles, a->tdh_n, per_us, 2)) &&
           yyjson_mut_obj_add_val(doc, ctx->root, "cost", o);
}

bool pev_add_results(dump_ctx *ctx, const pev_agg *a, uint32_t seconds, double per_us, double timer_cyc,
                     uint64_t consumer_cycles)
{
    return add_events(ctx, a) && add_times(ctx, a) &&
           yyjson_mut_obj_add_val(ctx->doc, ctx->root, "delivery_delay_ms",
                                  summary_json(ctx, a->delay_us, a->delay_n, 1000.0, 1)) &&
           add_cost(ctx, a, seconds, per_us, timer_cyc, consumer_cycles);
}
