/*
 * pd_gpu_net.c - process_detail's Phase 4 fields (docs/TOOLS.md section 3):
 *
 *   gpu_engines          the process's busiest engine of each type, per adapter, over the
 *                        window (the raw \GPU Engine instances of this pid)
 *   gpu_dedicated_bytes  its dedicated GPU memory at the end of the window
 *   endpoint_count       its TCP and UDP endpoints, read after the window
 *   endpoints            its connections to other machines, merged as disk_net_activity
 *                        merges them, at most PD_ENDPOINT_ROWS rows; addresses only with
 *                        include_addresses (DESIGN.md section 7)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/endpoints.h"
#include "core/text.h"
#include "tools/disknet_parts.h"
#include "tools/pd_parts.h"
#include "tools/proc_rows.h"

#define PD_ENGINE_ROWS 32u
#define PD_MIN_PCT 0.05    /* below this an engine rounds to 0.0: not listed (as gpu_activity) */
#define PD_MEM_SLACK (1024.0 * 1024.0 * 1024.0)

typedef struct pd_engine {
    uint32_t luid_high, luid_low;
    char type[GPU_ENGTYPE_MAX];
    double pct;
} pd_engine;

static int cmp_engine(const void *x, const void *y)
{
    const pd_engine *a = x, *b = y;
    if (a->pct != b->pct) return a->pct > b->pct ? -1 : 1;
    if (a->luid_low != b->luid_low) return a->luid_low < b->luid_low ? -1 : 1;
    return memcmp(a->type, b->type, GPU_ENGTYPE_MAX);
}

/* The busiest of this pid's engines of each (adapter, type). */
static size_t collect_engines(const pdh_result *res, uint32_t pid, pd_engine *out)
{
    size_t i, k, n = 0;
    for (i = 0; res->ok && i < res->count; i++) {
        const pdh_item *it = &res->items[i];
        gpu_instance g;
        double v;
        if (!it->valid || !gpu_parse_instance(it->instance, &g) || g.kind != GPU_INST_ENGINE || g.pid != pid) {
            continue;
        }
        v = it->value > 100.0 ? 100.0 : (it->value < 0.0 ? 0.0 : it->value);
        for (k = 0; k < n; k++) {
            if (out[k].luid_high == g.luid_high && out[k].luid_low == g.luid_low &&
                memcmp(out[k].type, g.engtype, GPU_ENGTYPE_MAX) == 0) {
                break;
            }
        }
        if (k == n) {
            if (n == PD_ENGINE_ROWS) continue;
            memset(&out[n], 0, sizeof out[n]);
            out[n].luid_high = g.luid_high;
            out[n].luid_low = g.luid_low;
            memcpy(out[n].type, g.engtype, GPU_ENGTYPE_MAX);
            n++;
        }
        if (v > out[k].pct) out[k].pct = v;
    }
    return n;
}

wp_status pd_add_gpu(tool_call *call, envelope *env, const gpu_window *w, uint32_t pid)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr;
    pd_engine eng[PD_ENGINE_ROWS];
    const gpu_summary *s = w->summary;
    uint64_t mem = 0;
    bool mem_known = false, fault = false;
    size_t i, n;
    wp_status st;

    if (s == NULL) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "GPU counters unavailable (%s)", wp_status_name(w->status));
        if ((st = envelope_degraded(env, call, "gpu_engines", reason)) != WP_OK ||
            (st = envelope_degraded(env, call, "gpu_dedicated_bytes", reason)) != WP_OK) {
            return st;
        }
        return yyjson_mut_obj_add_null(doc, env->data, "gpu_engines") &&
                       yyjson_mut_obj_add_null(doc, env->data, "gpu_dedicated_bytes")
                   ? WP_OK
                   : WP_ERR_NOMEM;
    }
    n = collect_engines(&w->results[GC_ENGINE_UTIL], pid, eng);
    if (n > 1) qsort(eng, n, sizeof eng[0], cmp_engine);
    if ((arr = yyjson_mut_arr(doc)) == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < n && eng[i].pct >= PD_MIN_PCT; i++) {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        char luid[24], type[GPU_ENGTYPE_MAX];
        (void)snprintf(luid, sizeof luid, "0x%08X_0x%08X", (unsigned)eng[i].luid_high, (unsigned)eng[i].luid_low);
        (void)text_clean(type, sizeof type, eng[i].type, strlen(eng[i].type), GPU_ENGTYPE_MAX - 1u, 0u);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "adapter_luid", luid) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "type", type) ||
            !proc_rows_add_rate(doc, o, "pct", true, eng[i].pct, 1) || !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    /* Memory per adapter. A process cannot hold more than its adapter has in use; a figure
     * far above that is the counter fault seen live (3.45 TB on a 16 GB card). */
    for (i = 0; i < s->proc_count; i++) {
        const gpu_proc_sum *p = &s->procs[i];
        const gpu_adapter_sum *a;
        if (p->pid != pid || !p->mem_ok) continue;
        a = gpu_summary_adapter(s, p->luid_high, p->luid_low);
        if (a != NULL && a->dedicated_ok && (double)p->dedicated > (double)a->dedicated_used + PD_MEM_SLACK) {
            fault = true;
            continue;
        }
        mem += p->dedicated;
        mem_known = true;
    }
    if (fault && (st = envelope_degraded(env, call, "gpu_dedicated_bytes",
                                         "a GPU memory counter reported more than its adapter has in use; "
                                         "left out as a counter fault")) != WP_OK) {
        return st;
    }
    return yyjson_mut_obj_add_val(doc, env->data, "gpu_engines", arr) &&
                   (mem_known || !fault ? yyjson_mut_obj_add_uint(doc, env->data, "gpu_dedicated_bytes", mem)
                                        : yyjson_mut_obj_add_null(doc, env->data, "gpu_dedicated_bytes"))
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status pd_add_endpoints(tool_call *call, envelope *env, tool_ctx *ctx, const proc_snapshot *snap, uint32_t pid,
                           bool include_addresses)
{
    static const char *const tables[4] = {"TCP over IPv4", "TCP over IPv6", "UDP over IPv4", "UDP over IPv6"};
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *count;
    ep_list l;
    uint32_t tcp = 0, udp = 0;
    size_t i;
    wp_status st = ctx->ops->endpoints_read(call->arena, &l);

    if (st == WP_ERR_NOMEM) return st;
    if (st != WP_OK) {
        char reason[64];
        (void)snprintf(reason, sizeof reason, "endpoint tables unavailable (%s)", wp_status_name(st));
        if ((st = envelope_degraded(env, call, "endpoint_count", reason)) != WP_OK) return st;
        return yyjson_mut_obj_add_null(doc, env->data, "endpoint_count") &&
                       yyjson_mut_obj_add_null(doc, env->data, "endpoints") &&
                       yyjson_mut_obj_add_null(doc, env->data, "endpoint_list_connections")
                   ? WP_OK
                   : WP_ERR_NOMEM;
    }
    for (i = 0; i < 4u; i++) {
        char reason[96];
        if (l.errors[i] == 0) continue;
        (void)snprintf(reason, sizeof reason, "the %s table could not be read (Win32 error %u): counts are low",
                       tables[i], (unsigned)l.errors[i]);
        if ((st = envelope_degraded(env, call, "endpoint_count", reason)) != WP_OK) return st;
    }
    for (i = 0; i < l.count; i++) {
        if (l.rows[i].pid != pid) continue;
        tcp += l.rows[i].proto == EP_TCP ? 1u : 0u;
        udp += l.rows[i].proto == EP_TCP ? 0u : 1u;
    }
    count = yyjson_mut_obj(doc);
    if (count == NULL || !yyjson_mut_obj_add_uint(doc, count, "tcp", tcp) ||
        !yyjson_mut_obj_add_uint(doc, count, "udp", udp) || !yyjson_mut_obj_add_val(doc, env->data, "endpoint_count", count)) {
        return WP_ERR_NOMEM;
    }
    return dn_add_connection_list(call, env, &l, snap, include_addresses, true, pid, PD_ENDPOINT_ROWS);
}
