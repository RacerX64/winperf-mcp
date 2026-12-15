/*
 * args.h - reading tool arguments: closed inputs, types, defaults, clamping.
 *
 * Used by every tool (src/tools) and by --dump (src/cli/dump_args.c), so the rules in
 * docs/TOOLS.md ("Rules shared by the Phase 3 tools") have one implementation:
 *
 *   - an unknown key, or a value of the wrong type, is an error: the reader returns
 *     WP_ERR_INVALID and fills r->error with a sentence for the model to act on;
 *   - a whole number outside [min, max] is clamped, and {input, requested, used} is added
 *     to the `clamped` array (requested is the value exactly as the caller sent it);
 *   - a missing key takes its default. A key whose value is JSON null counts as missing
 *     (Phase 14: a client may send null for an input it leaves out), so an optional input
 *     takes its default and a required one is refused as missing. The key must still be a
 *     known one. Where a list needs at least one item, an empty list counts as missing too.
 */
#ifndef WP_TOOLS_ARGS_H
#define WP_TOOLS_ARGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/eventlog.h" /* ev_names: the masks for log lines (Phase 12a item 5) */
#include "core/status.h"
#include "mcp/json.h"

typedef struct arg_reader {
    yyjson_mut_doc *doc;      /* where clamped entries are built */
    yyjson_val *args;         /* the arguments object (never NULL) */
    yyjson_mut_val *clamped;  /* array receiving {input, requested, used} */
    char error[256];          /* why the last reader returned WP_ERR_INVALID */
} arg_reader;

void arg_reader_init(arg_reader *r, yyjson_mut_doc *doc, yyjson_val *args, yyjson_mut_val *clamped);

/* WP_ERR_INVALID if `args` has a key that is not one of `keys`, whatever its value. */
wp_status arg_check_keys(arg_reader *r, const char *const *keys, size_t key_count);

/* The value of input `name` in `args`, or NULL when it is not given: the key is absent, or
 * its value is JSON null. Every reader below asks this, so "given" means one thing. */
yyjson_val *arg_given(yyjson_val *args, const char *name);

/* The same for a list: an empty array counts as not given too. For a check that must agree
 * with what the list readers do, such as "do not give logs with messages_of". */
bool arg_list_given(yyjson_val *args, const char *name);

/* A whole number in [min, max] (clamped). Missing: `def`. */
wp_status arg_uint(arg_reader *r, const char *name, uint32_t def, uint32_t min, uint32_t max,
                   uint32_t *out);

/* A required identifier (a pid): missing, not a whole number, or outside [min, max] is
 * WP_ERR_INVALID. Never clamped, unlike arg_uint: a nearby value names something else. */
wp_status arg_uint_required(arg_reader *r, const char *name, uint32_t min, uint32_t max, uint32_t *out);

/* Phase 10 item 6c: an array of `min_items`-`max_items` whole numbers in [min, max], no repeats.
 * Identifiers (event ids): never clamped; anything else is a tool error. Missing: *count 0;
 * an empty array is missing when min_items is 1 or more. */
wp_status arg_uint_list(arg_reader *r, const char *name, size_t min_items, size_t max_items, uint32_t min,
                        uint32_t max, uint32_t *out, size_t *count);

/* true or false. Missing: `def`. */
wp_status arg_bool(arg_reader *r, const char *name, bool def, bool *out);

/* A string that must be one of `allowed` (exact match); *out is its index. Missing: `def`. */
wp_status arg_choice(arg_reader *r, const char *name, const char *const *allowed, size_t count,
                     size_t def, size_t *out);

/*
 * A JSON array of strings, min_items..max_items long, with no item repeated (exact
 * comparison). Missing: WP_OK with *count 0 and *items NULL (the caller applies its
 * default); an empty array is missing when min_items is 1 or more. Items point into the
 * arguments document, which lives as long as the request;
 * each is zero-terminated, and *lens gives each length (a JSON string may hold a zero
 * byte, so the length is the truth). `items` and `lens` need room for max_items entries.
 */
wp_status arg_string_list(arg_reader *r, const char *name, size_t min_items, size_t max_items,
                          const char **items, size_t *lens, size_t *count);

/*
 * One optional string, 1 to max_bytes bytes long. Missing: WP_OK with *out NULL and *len 0.
 * Like arg_string_list, *out points into the arguments document and *len is the truth
 * (the string may hold a zero byte). The caller cleans it before using or echoing it.
 */
wp_status arg_string(arg_reader *r, const char *name, size_t max_bytes, const char **out, size_t *len);

/* The arguments as " key=value" pairs for a log line (the front-end's "tools/call" line and
 * the service's "pipe: call" line, design 10): keys and strings masked as event text is, then
 * cleaned and cut to 64 bytes (Phase 12a item 5, L2), arrays and objects shown as [..] and {..};
 * a pair that does not fit is left out whole. "" when `args` is NULL or not an object. Tool
 * results never reach the log. `names` (this PC's names) may be NULL: A1 and A5 are skipped. */
void args_describe(yyjson_val *args, char *dst, size_t cap, const ev_names *names);

/* 0.14.1: the lists and objects among the arguments, written out, for a second log line that only
 * --log-level debug writes (args_full.c): ` logs=["System","Application"] messages_of={log="System"
 * provider="X" event_id=7045}`. Every text item, key and text value goes through args_echo, as a
 * text input does in args_describe; numbers, true, false and null as they are; a list or an object
 * inside one as [..] or {..}. A pair that does not fit whole is left out with all after it. "" when
 * `args` holds no list and no object, or is not an object. */
void args_describe_lists(yyjson_val *args, char *dst, size_t cap, const ev_names *names);

/* Text a client sent, for a log line (Phase 12a item 5, L2 and L3): the event-text masks
 * (ev_mask_text) on the first ARGS_MASK_MAX bytes, then cleaned and cut at `max_bytes`, so
 * nothing maskable is cut in half before it is masked, then masked again (a cut can make a name
 * position). Idempotent (fuzz_privacy). `names` may be NULL. */
#define ARGS_MASK_MAX 1024u
void args_echo(char *dst, size_t cap, const char *src, size_t len, size_t max_bytes, const ev_names *names);

/* This PC's names for log lines, from the server's tool context (collector_ops.pc_names); all
 * empty when there is no context (protocol tests, the fuzzer). */
struct tool_ctx;
void args_log_names(const struct tool_ctx *ctx, ev_names *out);

#endif
