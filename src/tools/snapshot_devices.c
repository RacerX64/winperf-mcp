/*
 * snapshot_devices.c - system_snapshot's data.disks, data.net and data.gpu (Phase 4 design,
 * section 4): the overview of what disk_net_activity and gpu_activity show in detail, from
 * the same shared PDH sets and the same window as the rest of the snapshot.
 */
#include <stdio.h>
#include <string.h>

#include "core/text.h"
#include "tools/gpu_parts.h"
#include "tools/proc_rows.h"
#include "tools/snapshot_parts.h"

/* ---- disks ---------------------------------------------------------------------------- */

static yyjson_mut_val *disk_json(yyjson_mut_doc *doc, const disk_row *r)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    char name[PDH_INSTANCE_MAX];
    double busy = 100.0 - r->value[DM_IDLE_PCT];
    const bool *v = r->valid;
    const double *x = r->value;
    busy = busy < 0.0 ? 0.0 : (busy > 100.0 ? 100.0 : busy); /* idle reads a little over 100 */
    (void)text_clean(name, sizeof name, r->name, strlen(r->name), PDH_INSTANCE_MAX - 1u, 0u);
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", name) ||
        !proc_rows_add_rate(doc, o, "latency_ms", v[DM_SEC_PER_TRANSFER], x[DM_SEC_PER_TRANSFER] * 1000.0, 3) ||
        !proc_rows_add_rate(doc, o, "busy_pct", v[DM_IDLE_PCT], busy, 1) ||
        !proc_rows_add_rate(doc, o, "read_bytes_per_s", v[DM_READ_BYTES], x[DM_READ_BYTES], 0) ||
        !proc_rows_add_rate(doc, o, "write_bytes_per_s", v[DM_WRITE_BYTES], x[DM_WRITE_BYTES], 0) ||
        !proc_rows_add_rate(doc, o, "queue", v[DM_QUEUE], x[DM_QUEUE], 3)) {
        return NULL;
    }
    return o;
}

wp_status snap_add_disks(tool_call *call, envelope *env, const snap_sample *s)
{
    yyjson_mut_val *arr = yyjson_mut_arr(call->doc);
    disk_table t;
    size_t i;
    wp_status st;
    if (arr == NULL) return WP_ERR_NOMEM;
    if (s->disk_status != WP_OK) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "disk counters unavailable (%s)", wp_status_name(s->disk_status));
        if ((st = envelope_degraded(env, call, "disks", reason)) != WP_OK) return st;
    } else {
        if ((st = disk_table_build(s->disk, call->arena, &t)) != WP_OK) return st;
        for (i = 0; i < t.count; i++) {   /* _Total is not a row */
            if (!yyjson_mut_arr_append(arr, disk_json(call->doc, &t.rows[i]))) return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(call->doc, env->data, "disks", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- network ------------------------------------------------------------------------------ */

/* Sums over physical interfaces only: each filter driver on an adapter repeats its byte
 * counts in a row of its own (COLLECTOR_NOTES 12). */
wp_status snap_add_net(tool_call *call, envelope *env, const snap_sample *s)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o, *busiest;
    uint64_t elapsed = s->net1.steady_us > s->net0.steady_us ? s->net1.steady_us - s->net0.steady_us : 0;
    double rx_sum = 0.0, tx_sum = 0.0, best = -1.0, best_rx = 0.0, best_tx = 0.0;
    const netif_row *top = NULL;
    size_t i;
    bool any = false;
    wp_status st;

    if (s->net_status != WP_OK) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "GetIfTable2 failed (Win32 error %u)",
                       (unsigned)(s->net0.error != 0 ? s->net0.error : s->net1.error));
        if ((st = envelope_degraded(env, call, "net", reason)) != WP_OK) return st;
        return yyjson_mut_obj_add_null(doc, env->data, "net") ? WP_OK : WP_ERR_NOMEM;
    }
    for (i = 0; i < s->net1.count; i++) {
        const netif_row *r = &s->net1.rows[i], *b = netif_find(&s->net0, r->luid);
        double rx, tx;
        if (!netif_is_physical(r) || b == NULL || !netif_rate(b, r, elapsed, &rx, &tx)) continue;
        any = true;
        rx_sum += rx;
        tx_sum += tx;
        if (rx + tx > best) {
            best = rx + tx; best_rx = rx; best_tx = tx; top = r;
        }
    }
    o = yyjson_mut_obj(doc);
    if (o == NULL || !proc_rows_add_rate(doc, o, "rx_bytes_per_s", any, rx_sum, 0) ||
        !proc_rows_add_rate(doc, o, "tx_bytes_per_s", any, tx_sum, 0)) {
        return WP_ERR_NOMEM;
    }
    if (top == NULL) {
        busiest = yyjson_mut_null(doc);
    } else {
        double use = 0.0; /* the same rule as disk_net_activity (Phase 9): each direction over its own speed */
        bool use_ok = netif_utilization(top, best_rx, best_tx, &use);
        busiest = yyjson_mut_obj(doc);
        if (busiest == NULL || !yyjson_mut_obj_add_strcpy(doc, busiest, "name", top->alias) ||
            !proc_rows_add_rate(doc, busiest, "rx_bytes_per_s", true, best_rx, 0) ||
            !proc_rows_add_rate(doc, busiest, "tx_bytes_per_s", true, best_tx, 0) ||
            !proc_rows_add_rate(doc, busiest, "utilization_pct", use_ok, use, 1)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, o, "busiest_interface", busiest) &&
                   yyjson_mut_obj_add_val(doc, env->data, "net", o)
               ? WP_OK
               : WP_ERR_NOMEM;
}

/* ---- gpu ---------------------------------------------------------------------------------- */

/* One row per hardware adapter the counters name (software adapters left out); figures as
 * in gpu_activity, so the two agree. */
wp_status snap_add_gpu(tool_call *call, envelope *env, tool_ctx *ctx, const snap_sample *s)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    const gpu_summary *g = s->gpu.summary;
    size_t i, row = 0;
    wp_status st;

    if (arr == NULL) return WP_ERR_NOMEM;
    if (g == NULL) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "GPU counters unavailable (%s)", wp_status_name(s->gpu.status));
        if ((st = envelope_degraded(env, call, "gpu", reason)) != WP_OK ||
            (st = envelope_degraded(env, call, "top.gpu", reason)) != WP_OK) {
            return st;
        }
        return yyjson_mut_obj_add_val(doc, env->data, "gpu", arr) ? WP_OK : WP_ERR_NOMEM;
    }
    if ((st = gpu_refresh_adapters(call, env, ctx, g, "gpu")) != WP_OK) return st;
    for (i = 0; i < g->adapter_count; i++) {
        const gpu_adapter_sum *a = &g->adapters[i];
        const gpu_adapter *d = gpu_dxgi_adapter(ctx, a->luid_high, a->luid_low);
        yyjson_mut_val *o;
        char name[GPU_NAME_MAX];
        if (d != NULL && d->software) continue;
        o = yyjson_mut_obj(doc);
        if (d != NULL) (void)text_clean(name, sizeof name, d->name, strlen(d->name), GPU_NAME_MAX - 1u, 0u);
        if (o == NULL ||
            !(d != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "name", name) : yyjson_mut_obj_add_null(doc, o, "name")) ||
            !proc_rows_add_rate(doc, o, "busiest_engine_pct", a->has_engines, a->busiest_pct, 1)) {
            return WP_ERR_NOMEM;
        }
        if ((st = gpu_add_checked_bytes(call, env, o, "dedicated_used_bytes", a->dedicated_ok, a->dedicated_used,
                                        d != NULL ? d->dedicated_video_bytes : 0u, "gpu", row)) != WP_OK) {
            return st;
        }
        if (!gpu_add_bytes(doc, o, "dedicated_total_bytes", d != NULL && d->dedicated_video_bytes > 0,
                           d != NULL ? d->dedicated_video_bytes : 0u)) {
            return WP_ERR_NOMEM;
        }
        if ((st = gpu_add_vendor(call, env, ctx, o, d, "gpu", row)) != WP_OK) return st;
        if (!yyjson_mut_arr_append(arr, o)) return WP_ERR_NOMEM;
        row++;
    }
    return yyjson_mut_obj_add_val(doc, env->data, "gpu", arr) ? WP_OK : WP_ERR_NOMEM;
}
