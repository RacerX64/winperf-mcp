/*
 * recent_events_msgs.c - recent_events' page of messages and log_reach (recent_events_parts.h;
 * Phase 10 item 6, owner's B1 and C3, 2026-12-04; the page since Phase 12 item 1). Pure:
 * tests/test_recent_events.c.
 *
 * The messages were masked and cleaned when kept (core/eventlog_page.c); they are text written by
 * other software, which the tool's description says.
 */
#include <stdio.h>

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
