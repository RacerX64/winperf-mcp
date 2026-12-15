/*
 * recent_events_parts.h - parts of recent_events' answer added in Phase 10 item 6 (owner's B1 and
 * C3, 2026-12-04), in recent_events_msgs.c.
 */
#ifndef WP_TOOLS_RECENT_EVENTS_PARTS_H
#define WP_TOOLS_RECENT_EVENTS_PARTS_H

#include "core/eventlog.h"
#include "core/eventlog_page.h"
#include "tools/args.h"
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

/* The `logs` input: each item one of the three log names (else WP_ERR_INVALID with the sentence
 * in r->error). Sets logs[k] for each log named and *count to how many; *count 0 and nothing set
 * when logs is not given (absent, null or an empty list). */
wp_status re_read_logs(arg_reader *r, bool logs[EV_LOG_COUNT], size_t *count);

/* The logs read when `logs` is not given: System and Application. This is the one place the code
 * has that default; the test all_defaults fails unless the input schema's `default` is this set. */
void re_default_logs(bool logs[EV_LOG_COUNT]);

/* 0.14.1 (form C; the design reviewer, 2026-12-15): `logs` beside `messages_of`. WP_OK when logs
 * is not given, when it holds `own_log` (the log messages_of names), or when it is the default,
 * compared as a set, which is what a client sends that fills in every input's default.
 * Otherwise WP_ERR_INVALID: the call asks for one group and names logs that do not hold it. */
wp_status re_logs_beside_messages_of(arg_reader *r, size_t own_log);

#endif
