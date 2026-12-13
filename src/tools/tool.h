/*
 * tool.h - what every MCP tool provides, and what it receives when called.
 *
 * Each tool lives in its own file (src/tools/<name>.c) and exposes one `const tool_def`.
 * The protocol layer (src/mcp) owns JSON-RPC; a tool only validates its arguments, calls
 * collectors in src/core, and builds its result object.
 */
#ifndef WP_TOOLS_TOOL_H
#define WP_TOOLS_TOOL_H

#include <stdbool.h>
#include <stddef.h>

#include "core/arena.h"
#include "core/log.h"
#include "core/status.h"
#include "mcp/json.h"

typedef struct tool_call {
    /* Inputs */
    arena *arena;              /* request arena: allocate anything you need from here */
    yyjson_mut_doc *doc;       /* build the result in this document */
    yyjson_val *args;          /* the "arguments" object; never NULL (empty if absent) */
    wp_log *log;
    const char *era;           /* "modern" or "legacy", for server_info */
    const char *protocol_version;
    struct tool_ctx *ctx;      /* long-lived server state (tools/tool_ctx.h); NULL in
                                * tests that only exercise the protocol */

    /* Outputs: set exactly one of `structured` or `error_text`. */
    yyjson_mut_val *structured; /* success: becomes structuredContent (and the text copy) */
    char error_text[512];       /* tool error: becomes isError:true with this text */
    bool is_error;
} tool_call;

/*
 * A tool handler. Return WP_OK when the call was handled - including when it ended in a
 * *tool* error (bad argument value, PID not found), which is reported via is_error.
 * Return anything else only for failures that are the server's fault (out of memory).
 */
typedef wp_status (*tool_handler_fn)(tool_call *call);

struct tool_ctx; /* tools/tool_ctx.h; only pointers to it are used in this header */

typedef struct tool_def {
    const char *name;
    const char *title;
    const char *description;
    const char *input_schema_json;  /* JSON Schema 2020-12, as a string literal */
    const char *output_schema_json; /* may be NULL */
    tool_handler_fn handler;
    /* Phase 11 (DESIGN D21): 0 for an ordinary tool. Otherwise a TOOL_GATE_* bit: the tool is
     * absent from tools/list, and refused like an unknown name, unless the server was started
     * with the flag that sets that bit in tool_ctx.gates. A definition that leaves this out
     * gets 0: in C, members missing from an initializer are zero. */
    unsigned gate;
} tool_def;

#define TOOL_GATE_PING 1u /* --enable-ping: network_latency */

/* Report a tool error with a formatted message. Always returns WP_OK so a handler can
 * write `return tool_fail(call, "...");`. */
wp_status tool_fail(tool_call *call, WP_FORMAT_STRING const char *fmt, ...) WP_PRINTF_ATTR(2, 3);

/* The tool list, in the order tools/list returns it (src/tools/all_tools.c). */
extern const tool_def *const all_tools[];
extern const size_t all_tools_count;

/* Run a call: through the service when the front-end has one (ctx->remote, Phase 6),
 * otherwise def->handler in this process. The protocol layer calls this, never the
 * handler directly. */
wp_status tool_run(const tool_def *def, tool_call *call);

/* Find a tool by name; NULL if unknown. */
const tool_def *tool_find(const char *name, size_t len);

/* Is this tool listed, and callable, in a server with this state? An ungated tool always is; a
 * gated one only when ctx has its gate (NULL ctx: no gates). The one test tools/list,
 * tools/call, server_info and the service's dispatcher all use (Phase 11, flag F3/F4). */
bool tool_listed(const tool_def *def, const struct tool_ctx *ctx);

/* tool_find, then tool_listed: NULL for an unknown name and for a gated tool that is off, so
 * the two give the same answer to the caller. */
const tool_def *tool_find_listed(const char *name, size_t len, const struct tool_ctx *ctx);

#endif
