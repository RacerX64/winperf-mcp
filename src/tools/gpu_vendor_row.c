/*
 * gpu_vendor_row.c - parts of the GPU rows shared by gpu_activity and system_snapshot
 * (tools/gpu_parts.h): the DXGI adapter list kept in the tool context, the "vendor" object
 * for one adapter (the library kept open in the tool context, the device matched to the
 * adapter, one reading), and the byte fields with their plausibility check. Pure, like the
 * handlers: everything goes through ctx->ops and the vendor ops.
 */
#include <stdio.h>

#include "tools/gpu_parts.h"
#include "tools/proc_rows.h"

const gpu_adapter *gpu_dxgi_adapter(const tool_ctx *ctx, uint32_t high, uint32_t low)
{
    size_t i;
    for (i = 0; ctx->gpu_adapters_known && i < ctx->gpu_adapters.count; i++) {
        if (ctx->gpu_adapters.items[i].luid_high == high && ctx->gpu_adapters.items[i].luid_low == low) {
            return &ctx->gpu_adapters.items[i];
        }
    }
    return NULL;
}

/* The adapter list: read once, and again when the counters name an adapter it lacks. */
wp_status gpu_refresh_adapters(tool_call *call, envelope *env, tool_ctx *ctx, const gpu_summary *s,
                             const char *row_kind)
{
    bool stale = !ctx->gpu_adapters_known;
    size_t i;
    wp_status st;
    for (i = 0; !stale && i < s->adapter_count; i++) {
        stale = gpu_dxgi_adapter(ctx, s->adapters[i].luid_high, s->adapters[i].luid_low) == NULL;
    }
    if (!stale) {
        return WP_OK;
    }
    st = ctx->ops->gpu_adapters_read(&ctx->gpu_adapters);
    ctx->gpu_adapters_known = st == WP_OK;
    if (st != WP_OK) {
        char field[48], reason[128];
        (void)snprintf(reason, sizeof reason, "adapter list unavailable: %s failed (HRESULT 0x%08X)",
                       ctx->gpu_adapters.failed_call != NULL ? ctx->gpu_adapters.failed_call : "DXGI",
                       (unsigned)ctx->gpu_adapters.hresult);
        (void)snprintf(field, sizeof field, "%s.name", row_kind);
        return envelope_degraded(env, call, field, reason);
    }
    return WP_OK;
}

bool gpu_add_bytes(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool ok, uint64_t v)
{
    return ok ? yyjson_mut_obj_add_uint(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

/*
 * A memory figure larger than the adapter can hold is a counter fault, not a fact: seen on
 * the owner's machine (2026-11-28), one NVIDIA Overlay.exe process at 3.45 TB of dedicated
 * memory on a 16 GB card, in two runs. Such a value becomes null with a degraded[] entry.
 * `limit` 0 means DXGI did not say, and then nothing is judged.
 */
wp_status gpu_add_checked_bytes(tool_call *call, envelope *env, yyjson_mut_val *o, const char *key, bool ok,
                                   uint64_t v, uint64_t limit, const char *row_kind, size_t row)
{
    char field[64], reason[160];
    if (!ok || limit == 0 || v <= limit) {
        return gpu_add_bytes(call->doc, o, key, ok, v) ? WP_OK : WP_ERR_NOMEM;
    }
    if (!yyjson_mut_obj_add_null(call->doc, o, key)) {
        return WP_ERR_NOMEM;
    }
    (void)snprintf(field, sizeof field, "%s[%u].%s", row_kind, (unsigned)row, key);
    (void)snprintf(reason, sizeof reason,
                   "the GPU counter reported %llu bytes, more than the adapter's %llu; left out as a counter fault",
                   (unsigned long long)v, (unsigned long long)limit);
    return envelope_degraded(env, call, field, reason);
}

static bool add_vendor_field(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool ok, double v, int decimals)
{
    return ok ? (decimals == 0 ? yyjson_mut_obj_add_uint(doc, o, key, (uint64_t)v)
                               : proc_rows_add_rate(doc, o, key, true, v, decimals))
              : yyjson_mut_obj_add_null(doc, o, key);
}

/* "vendor": the reading, or null. degraded[] says why when a library was expected and
 * gave nothing, and names each field it refused. --gpu-vendor off is not a failure. */
wp_status gpu_add_vendor(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row, const gpu_adapter *g,
                         const char *row_kind, size_t index)
{
    yyjson_mut_doc *doc = call->doc;
    const gpu_vendor_ops *ops = ctx->gpu_vendor_off || g == NULL ? NULL : ctx->ops->gpu_vendor_for(g->vendor_id);
    char field[64], reason[200];
    const char *why = "";
    gpu_vendor_reading r;
    yyjson_mut_val *v;
    void *state;
    int device;
    size_t i;
    wp_status st;

    if (ops == NULL) {
        return yyjson_mut_obj_add_null(doc, row, "vendor") ? WP_OK : WP_ERR_NOMEM;
    }
    (void)snprintf(field, sizeof field, "%s[%u].vendor", row_kind, (unsigned)index);
    if ((state = gpu_vendor_acquire(ctx, ops, &why)) == NULL) {
        (void)snprintf(reason, sizeof reason, "%s: %s", ops->source, why);
    } else if ((device = ops->match(state, g)) < 0) {
        (void)snprintf(reason, sizeof reason, "%s: no device matches this adapter (PCI ids and location)", ops->source);
    } else {
        ops->read(state, device, &r);
        v = yyjson_mut_obj(doc);
        if (v == NULL || !yyjson_mut_obj_add_str(doc, v, "source", ops->source) ||
            !add_vendor_field(doc, v, "temp_c", r.temp_ok, r.temp_c, 0) ||
            !add_vendor_field(doc, v, "fan_pct", r.fan_ok, r.fan_pct, 0) ||
            !add_vendor_field(doc, v, "power_w", r.power_ok, r.power_w, 1) ||
            !add_vendor_field(doc, v, "clock_core_mhz", r.clock_core_ok, r.clock_core_mhz, 0) ||
            !add_vendor_field(doc, v, "clock_mem_mhz", r.clock_mem_ok, r.clock_mem_mhz, 0) ||
            !yyjson_mut_obj_add_val(doc, row, "vendor", v)) {
            return WP_ERR_NOMEM;
        }
        for (i = 0; i < r.failed_count; i++) {
            const char *name = ops->error_name(r.failed_code[i]);
            (void)snprintf(field, sizeof field, "%s[%u].vendor.%s", row_kind, (unsigned)index, r.failed_field[i]);
            (void)snprintf(reason, sizeof reason, "%s refused it: %s (%d)", ops->source, name != NULL ? name : "code",
                           r.failed_code[i]);
            if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) {
                return st;
            }
        }
        return WP_OK;
    }
    if (!yyjson_mut_obj_add_null(doc, row, "vendor")) {
        return WP_ERR_NOMEM;
    }
    return envelope_degraded(env, call, field, reason);
}

