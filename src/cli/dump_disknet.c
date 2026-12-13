/*
 * dump_disknet.c - `--dump disknet` (Phase 4): measure, before disk_net_activity depends on
 * it, what this machine gives: the PhysicalDisk counter instances and values, the network
 * interfaces (which count as physical, their byte rates), and the TCP/UDP endpoint tables
 * (how many, how long each takes, which processes own most). No addresses are printed:
 * only their scope. Sources and findings: COLLECTOR_NOTES section 12.
 *
 * Arguments: window_ms 2000 (100-10000).
 */
#include <stdlib.h>
#include <string.h>

#include "cli/dump.h"
#include "core/disk_counters.h"
#include "core/endpoints.h"
#include "core/netif.h"
#include "core/pdh_set.h"
#include "core/platform.h"
#include "core/proc_snapshot.h"

#define TOP_PIDS 10u

static bool add_value(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool ok, double v, int decimals)
{
    return ok ? yyjson_mut_obj_add_real(doc, o, key, dump_round(v, decimals)) : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *disk_json(yyjson_mut_doc *doc, const disk_row *r)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    const bool *v = r->valid;
    const double *x = r->value;
    double busy = v[DM_IDLE_PCT] ? 100.0 - x[DM_IDLE_PCT] : 0.0;
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", r->name) ||
        !yyjson_mut_obj_add_bool(doc, o, "name_cut", r->name_cut) ||
        !add_value(doc, o, "latency_ms", v[DM_SEC_PER_TRANSFER], x[DM_SEC_PER_TRANSFER] * 1000.0, 3) ||
        !add_value(doc, o, "read_latency_ms", v[DM_SEC_PER_READ], x[DM_SEC_PER_READ] * 1000.0, 3) ||
        !add_value(doc, o, "write_latency_ms", v[DM_SEC_PER_WRITE], x[DM_SEC_PER_WRITE] * 1000.0, 3) ||
        !add_value(doc, o, "queue", v[DM_QUEUE], x[DM_QUEUE], 3) ||
        !add_value(doc, o, "transfers_per_s", v[DM_TRANSFERS], x[DM_TRANSFERS], 1) ||
        !add_value(doc, o, "read_bytes_per_s", v[DM_READ_BYTES], x[DM_READ_BYTES], 0) ||
        !add_value(doc, o, "write_bytes_per_s", v[DM_WRITE_BYTES], x[DM_WRITE_BYTES], 0) ||
        !add_value(doc, o, "busy_pct", v[DM_IDLE_PCT], busy < 0.0 ? 0.0 : busy, 2) ||
        !add_value(doc, o, "raw_idle_pct", v[DM_IDLE_PCT], x[DM_IDLE_PCT], 2)) {
        return NULL;
    }
    return o;
}

static wp_status add_disks(dump_ctx *ctx, const pdh_result *results)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc), *paths = yyjson_mut_arr(doc);
    disk_table t;
    size_t i;
    wp_status st;
    if (arr == NULL || paths == NULL) {
        return WP_ERR_NOMEM;
    }
    st = disk_table_build(results, ctx->arena, &t);
    if (st != WP_OK) {
        return st;
    }
    for (i = 0; i < DM_COUNT; i++) {
        char status[96];
        (void)snprintf(status, sizeof status, "%s: %s 0x%08X, %u instances", disk_counter_paths[i],
                       results[i].ok ? "ok" : "refused", (unsigned)results[i].pdh_status, (unsigned)results[i].count);
        if (!yyjson_mut_arr_add_strcpy(doc, paths, status)) return WP_ERR_NOMEM;
    }
    for (i = 0; i < t.count; i++) {
        if (!yyjson_mut_arr_append(arr, disk_json(doc, &t.rows[i]))) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "disk_counters", paths) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "disks", arr) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "disk_total",
                                          t.has_total ? disk_json(doc, &t.total) : yyjson_mut_null(doc))
               ? WP_OK
               : WP_ERR_NOMEM;
}

static wp_status add_interfaces(dump_ctx *ctx, const netif_list *n0, const netif_list *n1)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint64_t elapsed = n1->steady_us > n0->steady_us ? n1->steady_us - n0->steady_us : 0;
    size_t i, physical = 0;
    if (arr == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < n1->count; i++) {
        const netif_row *r = &n1->rows[i], *b = netif_find(n0, r->luid);
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        double rx = 0.0, tx = 0.0;
        bool rate = b != NULL && netif_rate(b, r, elapsed, &rx, &tx);
        physical += netif_is_physical(r) ? 1u : 0u;
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "index", r->index) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "alias", r->alias) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "description", r->description) ||
            !yyjson_mut_obj_add_uint(doc, o, "type", r->type) || !yyjson_mut_obj_add_uint(doc, o, "oper_status", r->oper_status) ||
            !yyjson_mut_obj_add_uint(doc, o, "media_state", r->media_state) ||
            !yyjson_mut_obj_add_bool(doc, o, "hardware", r->hardware) || !yyjson_mut_obj_add_bool(doc, o, "filter", r->filter) ||
            !yyjson_mut_obj_add_bool(doc, o, "connector", r->connector) ||
            !yyjson_mut_obj_add_bool(doc, o, "physical", netif_is_physical(r)) ||
            !yyjson_mut_obj_add_uint(doc, o, "rx_link_bps", r->rx_link_bps) ||
            !yyjson_mut_obj_add_uint(doc, o, "tx_link_bps", r->tx_link_bps) ||
            !add_value(doc, o, "rx_bytes_per_s", rate, rx, 0) || !add_value(doc, o, "tx_bytes_per_s", rate, tx, 0) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "interface_count", n1->count) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "physical_interface_count", physical) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "netif_rate_window_us", elapsed) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "interfaces", arr)
               ? WP_OK
               : WP_ERR_NOMEM;
}

typedef struct pid_count {
    uint32_t pid;
    size_t tcp, udp;
} pid_count;

static int cmp_pid(const void *x, const void *y)
{
    const ep_row *a = x, *b = y;
    return a->pid < b->pid ? -1 : (a->pid > b->pid ? 1 : 0);
}

static int cmp_count(const void *x, const void *y)
{
    const pid_count *a = x, *b = y;
    size_t na = a->tcp + a->udp, nb = b->tcp + b->udp;
    return na > nb ? -1 : (na < nb ? 1 : 0);
}

static wp_status add_endpoints(dump_ctx *ctx, ep_list *l, const proc_snapshot *snap)
{
    static const char *const tables[4] = {"tcp4", "tcp6", "udp4", "udp6"};
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *states = yyjson_mut_obj(doc), *scopes = yyjson_mut_obj(doc),
                   *per = yyjson_mut_obj(doc), *top = yyjson_mut_arr(doc);
    size_t state_n[13] = {0}, scope_n[EP_SCOPE_COUNT] = {0}, i, k, np = 0;
    pid_count *pc = arena_alloc(ctx->arena, (l->count + 1u) * sizeof *pc);
    if (o == NULL || states == NULL || scopes == NULL || per == NULL || top == NULL || pc == NULL) return WP_ERR_NOMEM;
    for (k = 0; k < 4u; k++) {
        yyjson_mut_val *x = yyjson_mut_obj(doc);
        if (x == NULL || !yyjson_mut_obj_add_uint(doc, x, "error", l->errors[k]) ||
            !yyjson_mut_obj_add_uint(doc, x, "read_us", l->read_us[k]) || !yyjson_mut_obj_add_val(doc, per, tables[k], x)) {
            return WP_ERR_NOMEM;
        }
    }
    for (i = 0; i < l->count; i++) {
        const ep_row *r = &l->rows[i];
        if (r->proto == EP_TCP) {
            state_n[r->state <= 12 ? r->state : 0]++;
            if (r->state != EP_TCP_LISTEN) scope_n[ep_address_scope(r->family, r->remote)]++;
        }
    }
    for (k = 1; k <= 12u; k++) {
        if (state_n[k] > 0 && !yyjson_mut_obj_add_uint(doc, states, ep_tcp_state_name((uint8_t)k), state_n[k])) return WP_ERR_NOMEM;
    }
    for (k = 0; k < EP_SCOPE_COUNT; k++) {
        if (!yyjson_mut_obj_add_uint(doc, scopes, ep_scope_names[k], scope_n[k])) return WP_ERR_NOMEM;
    }
    qsort(l->rows, l->count, sizeof l->rows[0], cmp_pid);
    for (i = 0; i < l->count; i++) {
        if (np == 0 || pc[np - 1u].pid != l->rows[i].pid) {
            pc[np].pid = l->rows[i].pid;
            pc[np].tcp = pc[np].udp = 0;
            np++;
        }
        if (l->rows[i].proto == EP_TCP) pc[np - 1u].tcp++; else pc[np - 1u].udp++;
    }
    qsort(pc, np, sizeof *pc, cmp_count);
    for (i = 0; i < np && i < TOP_PIDS; i++) {
        yyjson_mut_val *x = yyjson_mut_obj(doc);
        const char *name = NULL;
        for (k = 0; snap != NULL && k < snap->proc_count && name == NULL; k++) {
            if (snap->procs[k].pid == pc[i].pid) name = snap->procs[k].name;
        }
        if (x == NULL || !yyjson_mut_obj_add_uint(doc, x, "pid", pc[i].pid) ||
            !(name != NULL ? yyjson_mut_obj_add_strcpy(doc, x, "name", name) : yyjson_mut_obj_add_null(doc, x, "name")) ||
            !yyjson_mut_obj_add_uint(doc, x, "tcp", pc[i].tcp) || !yyjson_mut_obj_add_uint(doc, x, "udp", pc[i].udp) ||
            !yyjson_mut_arr_append(top, x)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_uint(doc, o, "count", l->count) && yyjson_mut_obj_add_uint(doc, o, "processes", np) &&
                   yyjson_mut_obj_add_val(doc, o, "tables", per) && yyjson_mut_obj_add_val(doc, o, "tcp_states", states) &&
                   yyjson_mut_obj_add_val(doc, o, "tcp_remote_scopes", scopes) &&
                   yyjson_mut_obj_add_val(doc, o, "top_processes", top) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "endpoints", o)
               ? WP_OK
               : WP_ERR_NOMEM;
}

wp_status dump_disknet(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    system_args args;
    pdh_set *set = NULL;
    pdh_result results[DM_COUNT];
    netif_list n0, n1;
    ep_list *eps = arena_alloc(ctx->arena, sizeof *eps);
    proc_snapshot *snap = arena_alloc(ctx->arena, sizeof *snap);
    yyjson_mut_val *timing = yyjson_mut_obj(doc);
    uint64_t t0, open_us, read_us, n_us0, n_us1, w0, w1, ep_us;
    wp_status st, nst0, nst1;

    if (eps == NULL || snap == NULL || timing == NULL) return WP_ERR_NOMEM;
    if ((st = dump_read_system_args(ctx, &args)) != WP_OK) return st;
    t0 = platform_steady_us();
    if ((st = pdh_set_open(ctx->arena, disk_counter_paths, DM_COUNT, &set)) != WP_OK) return st;
    open_us = platform_steady_us() - t0; /* opened before the window */
    w0 = platform_steady_us();
    st = pdh_set_collect(set, NULL, NULL);
    t0 = platform_steady_us();
    nst0 = netif_read(ctx->arena, &n0);
    n_us0 = platform_steady_us() - t0;
    if (st == WP_OK) {
        proc_window_sleep(args.window_ms);
        w1 = platform_steady_us();
        st = pdh_set_collect(set, NULL, NULL);
    } else {
        w1 = w0;
    }
    t0 = platform_steady_us();
    nst1 = netif_read(ctx->arena, &n1);
    n_us1 = platform_steady_us() - t0;
    t0 = platform_steady_us();
    if (st == WP_OK) st = pdh_set_read(set, ctx->arena, results);
    read_us = platform_steady_us() - t0;
    pdh_set_close(set);
    if (st != WP_OK || nst0 == WP_ERR_NOMEM || nst1 == WP_ERR_NOMEM) return st != WP_OK ? st : WP_ERR_NOMEM;
    t0 = platform_steady_us();
    if ((st = ep_read(ctx->arena, eps)) != WP_OK) return st;
    ep_us = platform_steady_us() - t0;
    if (proc_snapshot_take(ctx->arena, snap) != WP_OK) snap = NULL;

    if ((st = add_disks(ctx, results)) != WP_OK) return st;
    if (nst0 != WP_OK || nst1 != WP_OK) {
        char reason[64];
        (void)snprintf(reason, sizeof reason, "GetIfTable2 failed (Win32 error %u)", (unsigned)(n0.error | n1.error));
        if (!dump_degraded(ctx, "interfaces", reason)) return WP_ERR_NOMEM;
    } else if ((st = add_interfaces(ctx, &n0, &n1)) != WP_OK) {
        return st;
    }
    if ((st = add_endpoints(ctx, eps, snap)) != WP_OK) return st;
    if (!yyjson_mut_obj_add_uint(doc, timing, "pdh_open_us", open_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "pdh_read_us", read_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "netif_read_us_first", n_us0) ||
        !yyjson_mut_obj_add_uint(doc, timing, "netif_read_us_second", n_us1) ||
        !yyjson_mut_obj_add_uint(doc, timing, "endpoints_read_us", ep_us) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_requested", args.window_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_us_actual", w1 - w0) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "timing", timing)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
