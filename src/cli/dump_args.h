/*
 * dump_args.h - --dump arguments: parsing both spellings into one JSON object, and the
 * typed readers (defaults, ranges, clamping) collectors use on that object.
 */
#ifndef WP_CLI_DUMP_ARGS_H
#define WP_CLI_DUMP_ARGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/eventlog.h"
#include "core/log.h"
#include "core/status.h"
#include "mcp/json.h"

/*
 * Parse a collector's arguments: argv[0..argc-1] is either one JSON object or key=value
 * pairs. Either way *out is an immutable JSON object allocated from `a`. Returns
 * WP_ERR_INVALID (after printing why on stderr) for malformed input.
 */
wp_status dump_parse_args(int argc, char **argv, arena *a, yyjson_val **out);

/* False (after printing which) if `args` has a key that is not in `keys`. */
bool dump_check_keys(yyjson_val *args, const char *const *keys, size_t key_count);

/* "error: " + a + b + newline on stderr. */
void dump_error_line(const char *a, const char *b);

/* What a collector receives (dump.c builds it). */
typedef struct dump_ctx {
    arena *arena;
    yyjson_mut_doc *doc;
    yyjson_val *args;          /* always an object */
    yyjson_mut_val *root;      /* the output object; collectors add their fields to it */
    yyjson_mut_val *clamped;   /* {input, requested, used} for each argument out of range */
    yyjson_mut_val *degraded;  /* {field, reason} objects */
    wp_log *log;
    char error[256];           /* why a reader returned WP_ERR_INVALID */
} dump_ctx;

/*
 * Read an unsigned integer argument. Missing: `def`. Outside [min, max]: clamped, and
 * {input, requested, used} is added to `clamped`. Wrong type: returns WP_ERR_INVALID with
 * ctx->error set. (Wraps arg_uint in tools/args.h.)
 */
wp_status dump_arg_uint(dump_ctx *ctx, const char *name, uint32_t def, uint32_t min,
                        uint32_t max, uint32_t *out);

/* Read a string argument that must be one of `allowed`; *out is its index. */
wp_status dump_arg_choice(dump_ctx *ctx, const char *name, const char *const *allowed,
                          size_t count, size_t def, size_t *out);

/* Add {"field": field, "reason": reason} to the degraded list. */
bool dump_degraded(dump_ctx *ctx, const char *field, const char *reason);

/* Add window_start_utc / window_end_utc (ISO-8601) and the same instants as raw FILETIME
 * integers (window_start_filetime / window_end_filetime). */
bool add_window_times(yyjson_mut_doc *doc, yyjson_mut_val *root, uint64_t start_100ns,
                      uint64_t end_100ns);

/* Round to `decimals` places, for readable output. */
double dump_round(double v, int decimals);

/* ---- --dump processes (docs/TOOLS.md, "Developer mode") ---------------------------- */

enum { SORT_CPU, SORT_CORE_PEG, SORT_MEMORY, SORT_HANDLES, SORT_IO, SORT_PID };

extern const char *const processes_keys[];       /* the arguments it accepts */
extern const size_t processes_key_count;
extern const char *const processes_sort_names[]; /* indexed by SORT_* */

typedef struct processes_args {
    uint32_t window_ms;
    uint32_t top_n;
    uint32_t pid;
    size_t sort_by; /* SORT_* */
} processes_args;

/* Read, default and clamp the processes collector's arguments from ctx->args. Kept here,
 * not in dump_processes.c, so the test can run it without taking real snapshots. */
wp_status dump_read_processes_args(dump_ctx *ctx, processes_args *out);

/* ---- --dump system ------------------------------------------------------------------ */

extern const char *const system_keys[];
extern const size_t system_key_count;

typedef struct system_args {
    uint32_t window_ms;
} system_args;

wp_status dump_read_system_args(dump_ctx *ctx, system_args *out);

/*
 * Read a list argument: either one string of comma-separated items ("System,Setup", the
 * key=value spelling) or a JSON array of strings. Items are trimmed; empty items are
 * refused. At most `max` items; *out points to arena copies.
 */
wp_status dump_arg_list(dump_ctx *ctx, const char *name, size_t max, char ***out, size_t *count);

/* The value of argument `name`, or NULL when it is not given: absent, or JSON null
 * (tools/args.h, arg_given: --dump reads arguments by the tools' rules). */
yyjson_val *dump_arg_given(dump_ctx *ctx, const char *name);

/* ---- --dump events ------------------------------------------------------------------ */

extern const char *const events_keys[];
extern const size_t events_key_count;

typedef struct events_args {
    uint32_t minutes_back;
    ev_severity severity;
    bool logs[EV_LOG_COUNT];
    char **providers;
    size_t provider_count;
    uint32_t top_n;
    uint32_t max_events;        /* per log (Phase 10 item 6c measurement) */
    uint32_t messages;          /* 0: sample_message left out (still formatted, so still timed) */
    uint32_t event_ids[EV_MAX_EVENT_IDS]; /* Phase 10 item 6c: in the query */
    size_t event_id_count;
} events_args;

wp_status dump_read_events_args(dump_ctx *ctx, events_args *out);

#endif
