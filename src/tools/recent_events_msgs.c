/*
 * recent_events_msgs.c - recent_events' page of messages and log_reach (recent_events_parts.h;
 * Phase 10 item 6, owner's B1 and C3, 2026-12-04; the page since Phase 12 item 1). Pure:
 * tests/test_recent_events.c.
 *
 * The messages were masked and cleaned when kept (core/eventlog_page.c); they are text written by
 * other software, which the tool's description says.
 */
#include <stdio.h>
#include <string.h>

#include "core/timefmt.h"
#include "tools/recent_events_parts.h"

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    if (ft == 0u) return yyjson_mut_obj_add_null(doc, o, key);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

/* One row. The key order is the one ev_page_row_chars counts: time_utc, first_utc (only when the
 * row holds more than one event), count, level, message, message_truncated. */
static yyjson_mut_val *row_json(yyjson_mut_doc *doc, const ev_page_row *r)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !add_time(doc, o, "time_utc", r->time_filetime) ||
        (r->count > 1u && !add_time(doc, o, "first_utc", r->first_filetime)) ||
        !yyjson_mut_obj_add_uint(doc, o, "count", r->count) ||
        !yyjson_mut_obj_add_str(doc, o, "level", ev_severity_names[r->severity]) ||
        !(r->text != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "message", r->text)
                          : yyjson_mut_obj_add_null(doc, o, "message")) ||
        !yyjson_mut_obj_add_bool(doc, o, "message_truncated", r->truncated)) {
        return NULL;
    }
    return o;
}

bool re_add_page(yyjson_mut_doc *doc, yyjson_mut_val *data, const ev_page *p, const char *next_cursor)
{
    yyjson_mut_val *arr;
    size_t i;
    if (p == NULL) {
        return yyjson_mut_obj_add_null(doc, data, "messages") && yyjson_mut_obj_add_null(doc, data, "messages_total") &&
               yyjson_mut_obj_add_null(doc, data, "messages_shown") &&
               yyjson_mut_obj_add_null(doc, data, "messages_covered") && yyjson_mut_obj_add_null(doc, data, "next_cursor");
    }
    arr = yyjson_mut_arr(doc);
    if (arr == NULL) return false;
    for (i = 0; i < p->shown && i < EV_PAGE_MAX_ROWS; i++) {
        if (!yyjson_mut_arr_append(arr, row_json(doc, &p->rows[i]))) return false;
    }
    return yyjson_mut_obj_add_val(doc, data, "messages", arr) &&
           yyjson_mut_obj_add_uint(doc, data, "messages_total", p->seen_before + p->total) &&
           yyjson_mut_obj_add_uint(doc, data, "messages_shown", p->shown) &&
           yyjson_mut_obj_add_uint(doc, data, "messages_covered", p->covered) &&
           (next_cursor != NULL ? yyjson_mut_obj_add_strcpy(doc, data, "next_cursor", next_cursor)
                                : yyjson_mut_obj_add_null(doc, data, "next_cursor"));
}

wp_status re_add_log_reach(tool_call *call, envelope *env, const ev_log_result res[EV_LOG_COUNT])
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    char field[48], reason[120];
    size_t i;
    wp_status st;
    if (arr == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < EV_LOG_COUNT; i++) {
        yyjson_mut_val *o;
        if (!res[i].queried) continue;
        o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "log", ev_log_names[i]) ||
            !add_time(doc, o, "oldest_utc", res[i].reach_read ? res[i].oldest_filetime : 0u) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
        if (!res[i].reach_read && res[i].ok) { /* a failed log is already reported (logs.<log>) */
            (void)snprintf(field, sizeof field, "log_reach.%s", ev_log_names[i]);
            (void)snprintf(reason, sizeof reason, "its oldest event could not be read (Win32 error %u)",
                           (unsigned)res[i].reach_error);
            if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) return st;
        }
    }
    return yyjson_mut_obj_add_val(doc, env->data, "log_reach", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- the logs input (0.14.1) ------------------------------------------------------------ */

wp_status re_read_logs(arg_reader *r, bool logs[EV_LOG_COUNT], size_t *count)
{
    const char *items[EV_LOG_COUNT];
    size_t lens[EV_LOG_COUNT];
    size_t i, k;
    wp_status st;
    *count = 0;
    if ((st = arg_string_list(r, "logs", 1, EV_LOG_COUNT, items, lens, count)) != WP_OK) {
        return st;
    }
    for (i = 0; i < *count; i++) {
        for (k = 0; k < EV_LOG_COUNT; k++) { /* exact names, as the schema lists them */
            if (strlen(ev_log_names[k]) == lens[i] && memcmp(ev_log_names[k], items[i], lens[i]) == 0) break;
        }
        if (k == EV_LOG_COUNT) {
            (void)snprintf(r->error, sizeof r->error,
                           "invalid input logs: items must be System, Application or Setup "
                           "(the Security log is not readable through this tool)");
            return WP_ERR_INVALID;
        }
        logs[k] = true;
    }
    return WP_OK;
}

void re_default_logs(bool logs[EV_LOG_COUNT])
{
    logs[EV_LOG_SYSTEM] = true;
    logs[EV_LOG_APPLICATION] = true;
}

/* C note: a `bool` array cannot be compared with == as a whole in C (that would compare two
 * addresses), so the two sets are compared item by item in a loop. */
wp_status re_logs_beside_messages_of(arg_reader *r, size_t own_log)
{
    bool given[EV_LOG_COUNT], def[EV_LOG_COUNT];
    size_t count = 0, k;
    bool is_default = true;
    wp_status st;
    memset(given, 0, sizeof given);
    memset(def, 0, sizeof def);
    if ((st = re_read_logs(r, given, &count)) != WP_OK || count == 0) {
        return st; /* a wrong logs is refused as it is without messages_of; not given is fine */
    }
    re_default_logs(def);
    for (k = 0; k < EV_LOG_COUNT; k++) {
        if (given[k] != def[k]) is_default = false;
    }
    if (given[own_log] || is_default) {
        return WP_OK;
    }
    (void)snprintf(r->error, sizeof r->error,
                   "invalid input logs: with messages_of, logs must include messages_of's log or be left out");
    return WP_ERR_INVALID;
}
