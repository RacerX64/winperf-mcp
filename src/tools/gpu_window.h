/*
 * gpu_window.h - GPU figures over another tool's sampling window. top_processes (and, next,
 * system_snapshot) sample the long-lived `gpu` PDH set at both ends of their own window
 * and summarize it the way gpu_activity does (tools/gpu_summary.h). The slot is shared
 * with gpu_activity (decision D9), so only the first user pays for opening it.
 *
 * Pure: Windows is reached only through ctx->ops.
 */
#ifndef WP_TOOLS_GPU_WINDOW_H
#define WP_TOOLS_GPU_WINDOW_H

#include "core/gpu_counters.h"
#include "tools/gpu_summary.h"
#include "tools/tool_ctx.h"

typedef struct gpu_window {
    pdh_set *set;              /* NULL: no GPU figures this call */
    wp_status status;          /* WP_OK, or why there are none */
    pdh_result results[GC_COUNT];
    gpu_summary *summary;      /* set by gpu_window_end when status is WP_OK */
} gpu_window;

/* Acquire the slot and take the first sample. Call before the window's first sample of
 * anything else, so a first call does not measure the slot's setup. */
void gpu_window_begin(tool_ctx *ctx, gpu_window *w);

/* Take the second sample, read and summarize (memory from `a`). Returns WP_ERR_NOMEM only;
 * any other failure leaves w->summary NULL with the reason in w->status. */
wp_status gpu_window_end(tool_ctx *ctx, arena *a, gpu_window *w);

#endif
