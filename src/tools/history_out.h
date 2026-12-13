/*
 * history_out.h - what the `history` tool's two output files share (history.c writes the
 * buckets, gaps and process-event block; history_events.c the process list, runs and counts).
 * Split in Phase 8, when schema 5's runs would have taken history.c past the 420-line limit.
 */
#ifndef WP_TOOLS_HISTORY_OUT_H
#define WP_TOOLS_HISTORY_OUT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/hist_query.h"
#include "mcp/json.h"
#include "tools/history_name.h"

typedef struct out_ctx {
    yyjson_mut_doc *doc;
    const hist_ring *ring;
    uint64_t shift_qpc;         /* the query's axis (hist_query.h) */
    uint64_t now_axis_qpc, now_wall; /* the moment of the call, on that axis and the wall clock */
    const history_name *name;
    bool ends_at_ct;            /* metric=processes: the period ends at complete_through (B1) */
} out_ctx;

/* `key`: the UTC time of a time on the query's axis, from the nearest system reading (C1,
 * core/hist_time.h). */
bool history_add_utc(const out_ctx *o, yyjson_mut_val *obj, const char *key, uint64_t axis_qpc);

/* `key`: a FILETIME as UTC (ETW's exact times). */
bool history_add_filetime(yyjson_mut_doc *doc, yyjson_mut_val *obj, const char *key, uint64_t ft);

/* `key`: a name from the ring, cleaned as untrusted text (DESIGN section 7). */
bool history_add_name(yyjson_mut_doc *doc, yyjson_mut_val *obj, const char *key, const char *name);

/* metric=processes: events, runs and their counts, after_complete_through (null unless the
 * period ends at complete_through, B1), name_filter (history_events.c). */
bool history_add_processes(const out_ctx *o, yyjson_mut_val *d, const hist_query *q, uint64_t events_dropped);

#endif
