/*
 * recent_events_parts.h - parts of recent_events' answer added in Phase 10 item 6 (owner's B1 and
 * C3, 2026-12-04), in recent_events_msgs.c.
 */
#ifndef WP_TOOLS_RECENT_EVENTS_PARTS_H
#define WP_TOOLS_RECENT_EVENTS_PARTS_H

#include "core/eventlog.h"
#include "core/eventlog_page.h"
#include "tools/envelope.h"
#include "tools/tool.h"

/* "messages", "messages_total", "messages_shown", "messages_covered" and "next_cursor" in data
 * (Phase 12 item 1: one page, rows folded); all five null when `p` is NULL (messages_of not given).
 * `next_cursor` is NULL when the page reached the end. */
bool re_add_page(yyjson_mut_doc *doc, yyjson_mut_val *data, const ev_page *p, const char *next_cursor);

/* "log_reach": per log read, {"log", "oldest_utc"}; oldest_utc null for an empty log (no entry)
 * and for one whose oldest event could not be read (a degraded[] entry for log_reach.<log>
 * unless the log itself already has one for failing). */
wp_status re_add_log_reach(tool_call *call, envelope *env, const ev_log_result res[EV_LOG_COUNT]);

#endif
