/*
 * dump_events.c - `--dump events`: recent event log entries, grouped by log + provider +
 * event id. The raw material for `recent_events` (Phase 3).
 *
 * Arguments (docs/TOOLS.md "Developer mode"):
 *   minutes_back  30        1-43200 (30 days; the tool: 1-1440, or 30 days at error or critical or
 *                           with event_ids or messages_of)
 *   max_events    20000     1-1000000 events read per log (the tool: 20 000)
 *   messages      1         0: sample_message null (a measurement that must not print text)
 *   event_ids     (all)     up to 8 numbers 0-65535, in the query (the tool's event_ids)
 *   severity      warning   critical | error | warning | info (this level and worse)
 *   logs          System,Application   any of System, Application, Setup
 *   providers     (all)     up to 8 exact provider names
 *   top_n         20        1-50 groups
 */
#include "cli/dump.h"
#include "core/eventlog.h"
#include "core/timefmt.h"

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static yyjson_mut_val *group_json(yyjson_mut_doc *doc, const ev_group *e, bool show)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL ||
        !yyjson_mut_obj_add_str(doc, o, "log", ev_log_names[e->log]) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "provider", e->provider) ||
        !yyjson_mut_obj_add_uint(doc, o, "event_id", e->event_id) ||
        !yyjson_mut_obj_add_str(doc, o, "level", ev_severity_names[e->severity]) ||
        !yyjson_mut_obj_add_uint(doc, o, "count", e->count) ||
        !add_time(doc, o, "first_utc", e->first_filetime) ||
        !add_time(doc, o, "last_utc", e->last_filetime) ||
        !(show && e->message != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "sample_message", e->message)
                             : yyjson_mut_obj_add_null(doc, o, "sample_message")) ||
        !yyjson_mut_obj_add_bool(doc, o, "sample_message_truncated", e->message_truncated)) {
        return NULL;
    }
    return o;
}

wp_status dump_events(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    events_args args;
    ev_query q;
    ev_grouper g;
    ev_log_result res[EV_LOG_COUNT];
    uint64_t query_ft = 0, scanned = 0, unreadable = 0;
    bool any_limit = false;
    yyjson_mut_val *groups, *logs, *per_log, *providers;
    size_t i;
    wp_status st;

    if ((st = dump_read_events_args(ctx, &args)) != WP_OK) {
        return st;
    }
    memset(&q, 0, sizeof q);
    for (i = 0; i < EV_LOG_COUNT; i++) {
        q.logs[i] = args.logs[i];
    }
    q.minutes_back = args.minutes_back;
    q.severity = args.severity;
    q.max_events_per_log = args.max_events;
    memcpy(q.event_ids, args.event_ids, sizeof q.event_ids);
    q.event_id_count = args.event_id_count;

    if ((st = ev_grouper_init(&g, ctx->arena, (const char *const *)args.providers, args.provider_count)) != WP_OK ||
        (st = ev_read(&q, &g, res, &query_ft)) != WP_OK) {
        return st;
    }
    ev_grouper_sort(&g);

    groups = yyjson_mut_arr(doc);
    logs = yyjson_mut_arr(doc);
    per_log = yyjson_mut_arr(doc);
    providers = yyjson_mut_arr(doc);
    if (groups == NULL || logs == NULL || per_log == NULL || providers == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < EV_LOG_COUNT; i++) {
        yyjson_mut_val *o;
        if (!res[i].queried) {
            continue;
        }
        scanned += res[i].scanned;
        unreadable += res[i].unreadable;
        any_limit = any_limit || res[i].hit_limit;
        o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_arr_add_str(doc, logs, ev_log_names[i]) ||
            !yyjson_mut_obj_add_str(doc, o, "log", ev_log_names[i]) ||
            !yyjson_mut_obj_add_bool(doc, o, "ok", res[i].ok) ||
            !yyjson_mut_obj_add_uint(doc, o, "events_scanned", res[i].scanned) ||
            !yyjson_mut_obj_add_uint(doc, o, "events_unreadable", res[i].unreadable) ||
            !yyjson_mut_obj_add_bool(doc, o, "hit_limit", res[i].hit_limit) ||
            !yyjson_mut_arr_append(per_log, o)) {
            return WP_ERR_NOMEM;
        }
        if (!res[i].ok) {
            char field[48], reason[48];
            (void)snprintf(field, sizeof field, "logs.%s", ev_log_names[i]);
            (void)snprintf(reason, sizeof reason, "could not be read: Win32 error %u", (unsigned)res[i].error);
            if (!dump_degraded(ctx, field, reason)) {
                return WP_ERR_NOMEM;
            }
        }
    }
    for (i = 0; i < args.provider_count; i++) {
        if (!yyjson_mut_arr_add_strcpy(doc, providers, args.providers[i])) {
            return WP_ERR_NOMEM;
        }
    }
    for (i = 0; i < g.group_count && i < args.top_n; i++) {
        if (!yyjson_mut_arr_append(groups, group_json(doc, &g.groups[i], args.messages != 0u))) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, ctx->root, "minutes_back", args.minutes_back) ||
        !yyjson_mut_obj_add_str(doc, ctx->root, "severity", ev_severity_names[args.severity]) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "logs", logs) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "providers", providers) ||
        !add_time(doc, ctx->root, "query_utc", query_ft) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "query_filetime", query_ft) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "events_scanned", scanned) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "events_matched", g.matched) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "events_unreadable", unreadable) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "group_count", g.group_count) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "truncated",
                                 g.group_count > args.top_n || g.dropped > 0 || any_limit) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "per_log", per_log) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "groups", groups)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
