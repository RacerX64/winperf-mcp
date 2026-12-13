/*
 * all_tools.c - the tool registry. To add a tool: write src/tools/<name>.c defining a
 * `const tool_def tool_<name>`, declare it below, and add it to `all_tools`.
 */
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

extern const tool_def tool_server_info;
extern const tool_def tool_system_snapshot;
extern const tool_def tool_top_processes;
extern const tool_def tool_find_processes;
extern const tool_def tool_process_detail;
extern const tool_def tool_recent_events;
extern const tool_def tool_cpu_core_activity;
extern const tool_def tool_gpu_activity;
extern const tool_def tool_disk_net_activity;
extern const tool_def tool_startup_items;
extern const tool_def tool_services_overview;
extern const tool_def tool_drive_health;
extern const tool_def tool_wmi_activity;
extern const tool_def tool_history;
extern const tool_def tool_network_latency;

/* server_info stays first: it is the connection check, and tests look for it there.
 * The rest follow docs/TOOLS.md order. */
const tool_def *const all_tools[] = {
    &tool_server_info,
    &tool_system_snapshot,
    &tool_top_processes,
    &tool_find_processes,
    &tool_process_detail,
    &tool_cpu_core_activity,
    &tool_gpu_activity,
    &tool_disk_net_activity,
    &tool_recent_events,
    &tool_startup_items,
    &tool_services_overview,
    &tool_drive_health,
    &tool_wmi_activity,
    &tool_history,
    &tool_network_latency, /* Phase 11: gated by --enable-ping (D21); listed only then */
};
const size_t all_tools_count = sizeof all_tools / sizeof all_tools[0];

const tool_def *tool_find(const char *name, size_t len)
{
    size_t i;
    for (i = 0; i < all_tools_count; i++) {
        const char *candidate = all_tools[i]->name;
        if (strlen(candidate) == len && memcmp(candidate, name, len) == 0) {
            return all_tools[i];
        }
    }
    return NULL;
}

bool tool_listed(const tool_def *def, const struct tool_ctx *ctx)
{
    unsigned have = ctx != NULL ? ctx->gates : 0u;
    return (def->gate & ~have) == 0u;
}

const tool_def *tool_find_listed(const char *name, size_t len, const struct tool_ctx *ctx)
{
    const tool_def *def = tool_find(name, len);
    return def != NULL && tool_listed(def, ctx) ? def : NULL;
}

wp_status tool_fail(tool_call *call, WP_FORMAT_STRING const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf(call->error_text, sizeof call->error_text, fmt, args);
    va_end(args);
    call->is_error = true;
    call->structured = NULL;
    return WP_OK;
}

wp_status tool_run(const tool_def *def, tool_call *call)
{
    /* In the service itself via_service is set and remote is NULL: always the handler. */
    if (call->ctx != NULL && call->ctx->remote != NULL && !call->ctx->via_service) {
        return call->ctx->remote->run(call->ctx->remote->ctx, def, call);
    }
    return def->handler(call);
}
