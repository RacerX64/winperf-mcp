/*
 * cores_parts.h - the parts of the cpu_core_activity tool (docs/TOOLS.md section 4) that
 * build its rows and its compact default view, shared between cpu_core_activity.c and
 * cores_compact.c to keep each file small.
 */
#ifndef WP_TOOLS_CORES_PARTS_H
#define WP_TOOLS_CORES_PARTS_H

#include <stdbool.h>

#include "core/arena.h"
#include "core/cpu_cores.h"
#include "core/cpu_topology.h"
#include "mcp/json.h"
#include "core/status.h"

/* A processor whose % Performance Limit is below this is "throttled": Windows says it
 * cannot guarantee full nominal performance (power policy, power budget, heat). The
 * counter reads exactly 100 when nothing limits it (measured 2026-11-28); 99.5 leaves
 * room for rounding. */
#define CORES_THROTTLED_BELOW 99.5

/* At most this many rows in `notable` (summary mode). */
#define CORES_NOTABLE_MAX 6u

/* One row of `cores` / `notable`: position, topology labels and every counter. */
yyjson_mut_val *cores_row_json(yyjson_mut_doc *doc, const core_row *row, const cpu_topology *topo);

/* True when the row's performance limit is known and below CORES_THROTTLED_BELOW. */
bool cores_row_throttled(const core_row *row);

/* Summary mode: add `by_class`, `unparked`, `notable`, `notable_omitted` to `data`. */
wp_status cores_add_compact(yyjson_mut_doc *doc, yyjson_mut_val *data, const core_table *t,
                            const cpu_topology *topo, arena *a);

#endif
