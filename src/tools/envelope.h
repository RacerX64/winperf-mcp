/*
 * envelope.h - the common wrapper every tool result carries (docs/TOOLS.md, "Envelope").
 *
 * Usage inside a handler:
 *
 *   envelope env;
 *   if (envelope_begin(&env, call, "server_info") != WP_OK) return WP_ERR_NOMEM;
 *   ... add fields to env.data ...
 *   return envelope_finish(&env, call);
 */
#ifndef WP_TOOLS_ENVELOPE_H
#define WP_TOOLS_ENVELOPE_H

#include <stdint.h>

#include "tools/tool.h"

typedef struct envelope {
    yyjson_mut_val *root;
    yyjson_mut_val *data;     /* tool-specific fields go here */
    yyjson_mut_val *clamped;  /* array of {input, requested, used} */
    yyjson_mut_val *degraded; /* array of {fields: [...], reason} */
    uint64_t cpu_start_us;
    uint64_t window_ms_actual;
    bool truncated;
} envelope;

wp_status envelope_begin(envelope *env, tool_call *call, const char *tool_name);

/* Record that `field` is missing or unreliable for `reason`. A reason is this program's own
 * wording with numbers, error codes and names from fixed tables (a call, a counter path, a disk
 * number, a drive letter). It never carries a name the user chose (a drive label, a network
 * connection's alias, a task's or service's name, an interface description): reasons are
 * copied into the diagnostics file, which is made to be posted (DESIGN.md D23). Entries are one per reason:
 * {"fields": [field, ...], "reason": reason}; a reason already listed gains the field.
 * So write reasons that do not name the field, or they will never merge. */
wp_status envelope_degraded(envelope *env, tool_call *call, const char *field, const char *reason);

/* The reason of the degraded[] entry that lists `field`, or NULL (Phase 9: a later field
 * refused for the same reason joins that entry with envelope_degraded). */
const char *envelope_reason_for(const envelope *env, const char *field);

/* Fill in cost_ms, window_ms_actual and truncated, and hand the result to `call`. */
wp_status envelope_finish(envelope *env, tool_call *call);

#endif
