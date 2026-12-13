/*
 * pd_parts.h - private to the process_detail tool: shared by process_detail.c (the window
 * and the handler), pd_threads.c (the busiest threads) and pd_gpu_net.c (the GPU engines
 * and network endpoints added in Phase 4). Same split as snapshot_parts.h.
 */
#ifndef WP_TOOLS_PD_PARTS_H
#define WP_TOOLS_PD_PARTS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/proc_delta.h"
#include "tools/envelope.h"
#include "tools/gpu_window.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define PD_ENDPOINT_ROWS 20u /* rows in process_detail's endpoints list */
#define PD_COMMAND_LINE_MAX 1024u /* characters of command_line (owner, Phase 9 batch 1 B) */

/* pd_threads.c: thread_count and threads. */
wp_status pd_add_threads(tool_call *call, envelope *env, tool_ctx *ctx, const proc_snapshot *before,
                         const proc_snapshot *after, const proc_delta *d, const proc_rate *r,
                         uint32_t top_threads, bool with_modules);

/* pd_gpu_net.c: gpu_engines and gpu_dedicated_bytes from the window's GPU sample. */
wp_status pd_add_gpu(tool_call *call, envelope *env, const gpu_window *w, uint32_t pid);

/* pd_gpu_net.c: endpoint_count, endpoints and endpoint_list_connections, read now. */
wp_status pd_add_endpoints(tool_call *call, envelope *env, tool_ctx *ctx, const proc_snapshot *snap, uint32_t pid,
                           bool include_addresses);

/* pd_cmdline.c (Phase 9): command_line and command_line_chars, read with the front-end's own
 * rights. `pi` is the limited open's result for the same process (its refusal is reused). */
wp_status pd_add_command_line(tool_call *call, envelope *env, tool_ctx *ctx, const proc_info *pi, uint32_t pid,
                              uint64_t create_100ns);

#endif
