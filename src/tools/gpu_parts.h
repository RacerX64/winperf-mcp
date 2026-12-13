/*
 * gpu_parts.h - GPU row parts shared by gpu_activity (gpu_activity.c) and system_snapshot
 * (snapshot_devices.c), defined in gpu_vendor_row.c. `row_kind` is the tool's name for its
 * adapter rows ("adapters", "gpu"), used in degraded[] field names.
 */
#ifndef WP_TOOLS_GPU_PARTS_H
#define WP_TOOLS_GPU_PARTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/gpu_adapters.h"
#include "tools/envelope.h"
#include "tools/gpu_summary.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

/* The DXGI adapter with this LUID from the list kept in the tool context, or NULL. */
const gpu_adapter *gpu_dxgi_adapter(const tool_ctx *ctx, uint32_t high, uint32_t low);

/* Read the adapter list once, and again when the counters in `s` name an adapter it lacks
 * (a driver restart gives new LUIDs). A failure is a degraded[] entry on "<row_kind>.name". */
wp_status gpu_refresh_adapters(tool_call *call, envelope *env, tool_ctx *ctx, const gpu_summary *s,
                               const char *row_kind);

/* Add "vendor" to `row` for adapter `g` (row `row_kind`[`index`], for degraded[] field names):
 * the reading, or null. degraded[] says why when a library was expected and gave nothing,
 * and names each field it refused; --gpu-vendor off and a vendor without a library are
 * not failures. `g` may be NULL (an adapter DXGI does not list): vendor null. */
wp_status gpu_add_vendor(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row, const gpu_adapter *g,
                         const char *row_kind, size_t index);

/* A byte count, or null when !ok. */
bool gpu_add_bytes(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool ok, uint64_t v);

/* The same, but a value above `limit` (the adapter's size; 0 = unknown, not judged) is a
 * counter fault: null, with a degraded[] entry for "<row_kind>[<row>].<key>". */
wp_status gpu_add_checked_bytes(tool_call *call, envelope *env, yyjson_mut_val *o, const char *key, bool ok,
                                uint64_t v, uint64_t limit, const char *row_kind, size_t row);

#endif
