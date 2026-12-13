/*
 * dump_boot.c - `--dump boot`: every power-on in the System log with the kind the rule gives and the
 * raw events behind it, and the read system_snapshot would make (Phase 12 item 2, measurement M4;
 * build\p12-batch3.md and the engineering team's conditions).
 *
 * Arguments:
 *   days     30   1-30: how far back the list reads
 *   repeat   5    1-50: how many times the session read is timed
 *   jitter_s 0    0-600: also sample, every 50 ms for this many seconds, the time not running
 *                 (GetTickCount64 minus QueryUnbiasedInterruptTime) and report how far it moves while
 *                 the PC stays awake: the threshold of the cache's key (batch 4, C2)
 *
 * Read-only: it reads the System log's Kernel-General 12, Kernel-Power 42 and Power-Troubleshooter 1
 * events (times and power states only; no text) and two clocks.
 */
#include "cli/dump.h"

#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/platform.h"
#include "core/powerlog.h"
#include "core/timefmt.h"

const char *const boot_keys[] = {"days", "repeat", "jitter_s"};
const size_t boot_key_count = sizeof boot_keys / sizeof boot_keys[0];

static const char *const source_names[4] = {"", "Kernel-General 12", "Kernel-Power 42", "Power-Troubleshooter 1"};
static const char *const check_names[3] = {"ok", "log_short", "no_start"};

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    if (ft == 0u) return yyjson_mut_obj_add_null(doc, o, key);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static yyjson_mut_val *event_json(yyjson_mut_doc *doc, const pl_event *e)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "event", source_names[e->source]) ||
        !yyjson_mut_obj_add_uint(doc, o, "record", e->record_id) || !add_time(doc, o, "time_utc", e->time_ft) ||
        !add_time(doc, o, e->source == PL_OS_STARTED ? "start_time_utc" : "wake_time_utc", e->data_time_ft) ||
        !yyjson_mut_obj_add_int(doc, o, "target_state", e->target) ||
        !yyjson_mut_obj_add_int(doc, o, "effective_state", e->effective)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *power_on_json(yyjson_mut_doc *doc, const pl_power_on *p, const pl_event *ev)
{
    yyjson_mut_val *o;
    if (p == NULL) return yyjson_mut_null(doc);
    o = yyjson_mut_obj(doc);
    if (o == NULL || !add_time(doc, o, "utc", p->utc_ft) || !yyjson_mut_obj_add_str(doc, o, "kind", pl_kind_names[p->kind]) ||
        !yyjson_mut_obj_add_val(doc, o, "from", event_json(doc, &ev[p->event])) ||
        !yyjson_mut_obj_add_val(doc, o, "after", p->entry >= 0 ? event_json(doc, &ev[p->entry]) : yyjson_mut_null(doc))) {
        return NULL;
    }
    return o;
}

/* Sample tick minus unbiased (ms) every 50 ms for `seconds`; the spread and the largest step. */
static bool add_jitter(yyjson_mut_doc *doc, yyjson_mut_val *root, uint32_t seconds)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    uint64_t tick = 0, unb = 0, now = 0;
    double lo = 0, hi = 0, prev = 0, step = 0, d;
    uint32_t i, n = seconds * 20u;
    for (i = 0; i < n; i++) {
        pl_clocks(&tick, &unb, &now);
        d = (double)tick - (double)unb / 10000.0;
        if (i == 0) {
            lo = hi = d;
        } else {
            if (d < lo) lo = d;
            if (d > hi) hi = d;
            if (d - prev > step) step = d - prev;
            if (prev - d > step) step = prev - d;
        }
        prev = d;
        Sleep(50);
    }
    return o != NULL && yyjson_mut_obj_add_uint(doc, o, "samples", n) && yyjson_mut_obj_add_uint(doc, o, "interval_ms", 50) &&
           yyjson_mut_obj_add_real(doc, o, "not_running_min_ms", dump_round(lo, 3)) &&
           yyjson_mut_obj_add_real(doc, o, "not_running_max_ms", dump_round(hi, 3)) &&
           yyjson_mut_obj_add_real(doc, o, "spread_ms", dump_round(hi - lo, 3)) &&
           yyjson_mut_obj_add_real(doc, o, "largest_step_ms", dump_round(step, 3)) &&
           yyjson_mut_obj_add_val(doc, root, "jitter", o);
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

wp_status dump_boot(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    uint32_t days = 30, repeat = 5, jitter_s = 0, r;
    uint64_t tick_ms = 0, unbiased = 0, now_ft = 0, boot_ft;
    pl_event *ev = arena_alloc(ctx->arena, PL_MAX_EVENTS * sizeof *ev);
    pl_power_on *on = arena_alloc(ctx->arena, PL_MAX_EVENTS * sizeof *on);
    pl_read_result res;
    const pl_power_on *last = NULL, *off = NULL;
    yyjson_mut_val *list = yyjson_mut_arr(doc), *events = yyjson_mut_arr(doc), *times = yyjson_mut_arr(doc);
    yyjson_mut_val *session = yyjson_mut_obj(doc);
    double ms[50], oldest_ms = 0, ctx_ms = 0, query_ms = 0, next_ms = 0, nexts_ms = 0, render_ms = 0, close_ms = 0;
    size_t n_on, i, first = 0;
    pl_check_result chk = PL_CHECK_LOG_SHORT;
    uint64_t t0;
    wp_status st;

    if (ev == NULL || on == NULL || list == NULL || events == NULL || times == NULL || session == NULL) return WP_ERR_NOMEM;
    if ((st = dump_arg_uint(ctx, "days", 30, 1, 30, &days)) != WP_OK ||
        (st = dump_arg_uint(ctx, "repeat", 5, 1, 50, &repeat)) != WP_OK ||
        (st = dump_arg_uint(ctx, "jitter_s", 0, 0, 600, &jitter_s)) != WP_OK) {
        return st;
    }
    if (repeat > 50u) repeat = 50u; /* dump_arg_uint clamps already: said again for /analyze (ms[50]) */

    /* The list: every power-on of the period, with its raw events. */
    t0 = platform_steady_us();
    if ((st = pl_read((uint64_t)days * 86400000u, 0u, ev, PL_MAX_EVENTS, &res)) != WP_OK) return st;
    if (!yyjson_mut_obj_add_real(doc, ctx->root, "list_read_ms", dump_round((double)(platform_steady_us() - t0) / 1000.0, 2)) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "days", days) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "events_scanned", res.scanned) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "power_events", res.count) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "hit_cap", res.hit_cap) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "win_error", res.error) ||
        !add_time(doc, ctx->root, "log_oldest_utc", res.log_oldest_ft)) {
        return WP_ERR_NOMEM;
    }
    n_on = pl_classify(ev, res.count, on, PL_MAX_EVENTS);
    for (i = 0; i < n_on; i++) {
        if (!yyjson_mut_arr_append(list, power_on_json(doc, &on[i], ev))) return WP_ERR_NOMEM;
    }
    for (i = 0; i < res.count; i++) {
        if (!yyjson_mut_arr_append(events, event_json(doc, &ev[i]))) return WP_ERR_NOMEM;
    }

    /* The session read, as system_snapshot would make it: back to the last full start, timed. */
    for (r = 0; r < repeat; r++) {
        pl_clocks(&tick_ms, &unbiased, &now_ft);
        boot_ft = now_ft - tick_ms * 10000u;
        t0 = platform_steady_us();
        if ((st = pl_read(tick_ms + 120000u, boot_ft, ev, PL_MAX_EVENTS, &res)) != WP_OK) return st;
        chk = pl_check(ev, res.count, boot_ft, res.log_oldest_ft, &first);
        n_on = chk == PL_CHECK_OK ? pl_classify(ev + first, res.count - first, on, PL_MAX_EVENTS) : 0u;
        pl_latest(on, n_on, &last, &off);
        ms[r] = (double)(platform_steady_us() - t0) / 1000.0;
        if ((double)res.oldest_us / 1000.0 > oldest_ms) oldest_ms = (double)res.oldest_us / 1000.0;
        if ((double)res.context_us / 1000.0 > ctx_ms) ctx_ms = (double)res.context_us / 1000.0;
        if ((double)res.query_us / 1000.0 > query_ms) query_ms = (double)res.query_us / 1000.0;
        if ((double)res.first_next_us / 1000.0 > next_ms) next_ms = (double)res.first_next_us / 1000.0;
        if ((double)res.next_us / 1000.0 > nexts_ms) nexts_ms = (double)res.next_us / 1000.0;
        if ((double)res.render_us / 1000.0 > render_ms) render_ms = (double)res.render_us / 1000.0;
        if ((double)res.close_us / 1000.0 > close_ms) close_ms = (double)res.close_us / 1000.0;
        if (!yyjson_mut_arr_add_real(doc, times, dump_round(ms[r], 2))) return WP_ERR_NOMEM;
    }
    qsort(ms, repeat, sizeof ms[0], cmp_double);
    boot_ft = now_ft - tick_ms * 10000u;
    if (!yyjson_mut_obj_add_uint(doc, session, "uptime_s", tick_ms / 1000u) ||
        !yyjson_mut_obj_add_uint(doc, session, "running_s", unbiased / 10000000u) ||
        !add_time(doc, session, "boot_utc_by_tick", boot_ft) ||
        !yyjson_mut_obj_add_str(doc, session, "check", check_names[chk]) ||
        !yyjson_mut_obj_add_uint(doc, session, "power_events", res.count) ||
        !yyjson_mut_obj_add_uint(doc, session, "events_scanned", res.scanned) ||
        !yyjson_mut_obj_add_val(doc, session, "last_power_on", power_on_json(doc, last, ev + first)) ||
        !yyjson_mut_obj_add_val(doc, session, "last_start_from_off", power_on_json(doc, off, ev + first)) ||
        !yyjson_mut_obj_add_val(doc, session, "read_ms", times) ||
        !yyjson_mut_obj_add_real(doc, session, "read_ms_median", ms[repeat / 2u]) ||
        !yyjson_mut_obj_add_real(doc, session, "oldest_lookup_ms_max", dump_round(oldest_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "render_context_ms_max", dump_round(ctx_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "query_ms_max", dump_round(query_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "first_next_ms_max", dump_round(next_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "all_next_ms_max", dump_round(nexts_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "render_ms_max", dump_round(render_ms, 2)) ||
        !yyjson_mut_obj_add_real(doc, session, "close_ms_max", dump_round(close_ms, 2)) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "session", session) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "power_ons", list) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "events", events)) {
        return WP_ERR_NOMEM;
    }
    if (jitter_s > 0u && !add_jitter(doc, ctx->root, jitter_s)) return WP_ERR_NOMEM;
    return WP_OK;
}
