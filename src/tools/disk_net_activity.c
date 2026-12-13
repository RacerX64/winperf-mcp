/*
 * disk_net_activity.c - the `disk_net_activity` tool (docs/TOOLS.md section 6).
 *
 * One window: the long-lived `disks` PDH set (\PhysicalDisk(*), core/disk_counters.h;
 * opened before the window starts), two process snapshots for per-process I/O, and two
 * reads of the network interfaces (GetIfTable2). After the window, the TCP/UDP endpoint
 * tables and, when a wireless interface is listed, the Wi-Fi details (disknet_links.c). Opens no process; nothing needs elevation (COLLECTOR_NOTES section 12).
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_disk_net_activity.c uses the fake.
 */
#include <stdio.h>
#include <string.h>

#include "core/disk_counters.h"
#include "core/netif.h"
#include "core/platform.h"
#include "core/proc_delta.h"
#include "core/text.h"
#include "tools/args.h"
#include "tools/disknet_parts.h"
#include "tools/envelope.h"
#include "tools/playbook.h"
#include "tools/proc_rows.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"window_seconds", "top_n", "include_endpoints", "include_addresses"};

/* Disk fields: the counter, the JSON name, the factor to the reported unit, decimals. */
static const struct { disk_metric m; const char *key; double scale; int decimals; } disk_fields[] = {
    {DM_SEC_PER_TRANSFER, "latency_ms", 1000.0, 3}, {DM_SEC_PER_READ, "read_latency_ms", 1000.0, 3},
    {DM_SEC_PER_WRITE, "write_latency_ms", 1000.0, 3}, {DM_QUEUE, "queue", 1.0, 3},
    {DM_TRANSFERS, "transfers_per_s", 1.0, 1}, {DM_READ_BYTES, "read_bytes_per_s", 1.0, 0},
    {DM_WRITE_BYTES, "write_bytes_per_s", 1.0, 0},
};

/* The JSON name of a counter's field (% Idle Time is reported as busy_pct). */
static const char *disk_key(disk_metric m)
{
    size_t f;
    for (f = 0; f < sizeof disk_fields / sizeof disk_fields[0]; f++) {
        if (disk_fields[f].m == m) return disk_fields[f].key;
    }
    return "busy_pct";
}

typedef struct window {
    proc_snapshot before, after;
    proc_delta delta;
    netif_list net0, net1;
    wp_status net_status;          /* WP_OK, or why there are no interface rates */
    pdh_result pdh[DM_COUNT];
    wp_status pdh_status;          /* WP_OK, or why there are no disk figures */
} window;

static void pdh_failed(tool_ctx *ctx, window *w, wp_status why, pdh_set **set)
{
    w->pdh_status = why;
    pdh_slot_failed(ctx, &ctx->disks, why);
    *set = NULL;
}

/* The slot is acquired before the first sample, so a first call does not measure its own
 * setup; then each end of the window reads PDH, the process list and the interfaces. */
static wp_status take_window(tool_call *call, tool_ctx *ctx, uint32_t seconds, window *w)
{
    pdh_set *set = NULL;
    wp_status st;

    w->pdh_status = pdh_slot_acquire(ctx, &ctx->disks, disk_counter_paths, DM_COUNT, &set);
    if (set != NULL && (st = ctx->ops->pdh_collect(set, NULL, NULL)) != WP_OK) pdh_failed(ctx, w, st, &set);
    w->net_status = ctx->ops->netif_read(call->arena, &w->net0);
    if ((st = ctx->ops->proc_snapshot(call->arena, &w->before)) != WP_OK) return st;
    ctx->ops->sleep_ms(seconds * 1000u);
    if (set != NULL && (st = ctx->ops->pdh_collect(set, NULL, NULL)) != WP_OK) pdh_failed(ctx, w, st, &set);
    if ((st = ctx->ops->proc_snapshot(call->arena, &w->after)) != WP_OK) return st;
    if (w->net_status == WP_OK) {
        w->net_status = ctx->ops->netif_read(call->arena, &w->net1);
    }
    if (set != NULL && (st = ctx->ops->pdh_read(set, call->arena, w->pdh)) != WP_OK) {
        if (st == WP_ERR_NOMEM) return st;
        pdh_failed(ctx, w, st, &set);
    }
    if (w->net_status == WP_ERR_NOMEM) return WP_ERR_NOMEM;
    return proc_delta_compute(&w->before, &w->after, call->arena, &w->delta);
}

static yyjson_mut_val *disk_json(yyjson_mut_doc *doc, const disk_row *r)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    char name[PDH_INSTANCE_MAX];
    double busy = 100.0 - r->value[DM_IDLE_PCT];
    size_t f;
    /* "1 C:": the disk number and its drive letters, as Windows names the instance */
    (void)text_clean(name, sizeof name, r->name, strlen(r->name), PDH_INSTANCE_MAX - 1u, 0u);
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", name)) return NULL;
    for (f = 0; f < sizeof disk_fields / sizeof disk_fields[0]; f++) {
        disk_metric m = disk_fields[f].m;
        if (!proc_rows_add_rate(doc, o, disk_fields[f].key, r->valid[m], r->value[m] * disk_fields[f].scale,
                                disk_fields[f].decimals)) {
            return NULL;
        }
    }
    /* % Idle Time reads a little over 100 on an idle disk (COLLECTOR_NOTES 12) */
    busy = busy < 0.0 ? 0.0 : (busy > 100.0 ? 100.0 : busy);
    return proc_rows_add_rate(doc, o, "busy_pct", r->valid[DM_IDLE_PCT], busy, 1) ? o : NULL;
}

static wp_status add_disks(tool_call *call, envelope *env, const window *w)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc), *total;
    disk_table t;
    size_t i, m;
    wp_status st;
    char field[48], reason[128];

    if (arr == NULL) return WP_ERR_NOMEM;
    memset(&t, 0, sizeof t);
    if (w->pdh_status != WP_OK) {
        (void)snprintf(reason, sizeof reason, "disk counters unavailable (%s)", wp_status_name(w->pdh_status));
        if ((st = envelope_degraded(env, call, "disks", reason)) != WP_OK) return st;
    } else {
        if ((st = disk_table_build(w->pdh, call->arena, &t)) != WP_OK) return st;
        for (m = 0; m < DM_COUNT; m++) {
            if (w->pdh[m].ok) continue;
            (void)snprintf(field, sizeof field, "disks.%s", disk_key((disk_metric)m));
            (void)snprintf(reason, sizeof reason, "PDH refused %s (status 0x%08X)", disk_counter_paths[m],
                           (unsigned)w->pdh[m].pdh_status);
            if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) return st;
        }
    }
    for (i = 0; i < t.count; i++) {
        if (!yyjson_mut_arr_append(arr, disk_json(doc, &t.rows[i]))) return WP_ERR_NOMEM;
    }
    /* _Total averages the percentages over the disks but sums the rates: rates only */
    if (t.has_total) {
        total = yyjson_mut_obj(doc);
        if (total == NULL ||
            !proc_rows_add_rate(doc, total, "read_bytes_per_s", t.total.valid[DM_READ_BYTES], t.total.value[DM_READ_BYTES], 0) ||
            !proc_rows_add_rate(doc, total, "write_bytes_per_s", t.total.valid[DM_WRITE_BYTES], t.total.value[DM_WRITE_BYTES], 0) ||
            !proc_rows_add_rate(doc, total, "transfers_per_s", t.total.valid[DM_TRANSFERS], t.total.value[DM_TRANSFERS], 1)) {
            return WP_ERR_NOMEM;
        }
    } else {
        total = yyjson_mut_null(doc);
    }
    return yyjson_mut_obj_add_val(doc, env->data, "disks", arr) && yyjson_mut_obj_add_val(doc, env->data, "disk_total", total)
               ? WP_OK
               : WP_ERR_NOMEM;
}

/* The top_n processes by I/O (file, network and device, as Windows counts it). */
static wp_status add_processes(tool_call *call, envelope *env, const window *w, const ep_summary *eps, uint32_t top_n)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    row_facts facts;
    proc_row *rows = NULL;
    size_t count = 0, i;
    wp_status st;

    if (arr == NULL) return WP_ERR_NOMEM;
    if (!w->delta.rates_valid &&
        (st = envelope_degraded(env, call, "processes", "zero-length window: rates are unknown")) != WP_OK) {
        return st;
    }
    facts.after = &w->after;
    facts.self_pid = platform_pid();
    facts.foreground_pid = 0; /* not reported by this tool */
    facts.gpu = NULL;
    if ((st = proc_rows_build(&w->delta, &facts, false, call->arena, &rows, &count)) != WP_OK ||
        (st = proc_rows_sort(rows, count, ROW_SORT_IO, call->arena)) != WP_OK) {
        return st;
    }
    for (i = 0; i < count && i < top_n; i++) {
        const proc_row *r = &rows[i];
        const ep_proc *p = eps != NULL ? ep_summary_find(eps, r->lead->proc->pid) : NULL;
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        char name[PROC_NAME_MAX];
        proc_row_name(r, name, sizeof name);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", r->lead->proc->pid) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "name", name) ||
            !proc_rows_add_rate(doc, o, "read_bytes_per_s", r->rates_known, r->io_read_bytes_per_s, 0) ||
            !proc_rows_add_rate(doc, o, "write_bytes_per_s", r->rates_known, r->io_write_bytes_per_s, 0) ||
            !(eps != NULL ? yyjson_mut_obj_add_uint(doc, o, "endpoint_count", p != NULL ? p->tcp + p->udp : 0u)
                          : yyjson_mut_obj_add_null(doc, o, "endpoint_count")) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, env->data, "processes", arr) ? WP_OK : WP_ERR_NOMEM;
}

static wp_status add_endpoint_sections(tool_call *call, envelope *env, tool_ctx *ctx, const window *w,
                                       uint32_t top_n, bool include_addresses, ep_summary **out)
{
    yyjson_mut_doc *doc = call->doc;
    ep_list l;
    ep_summary *s = arena_alloc(call->arena, sizeof *s);
    wp_status st;
    *out = NULL;
    if (s == NULL) return WP_ERR_NOMEM;
    st = ctx->ops->endpoints_read(call->arena, &l);
    if (st == WP_ERR_NOMEM || (st == WP_OK && (st = ep_summarize(&l, call->arena, s)) == WP_ERR_NOMEM)) {
        return WP_ERR_NOMEM;
    }
    if (st != WP_OK) {
        char reason[64];
        (void)snprintf(reason, sizeof reason, "endpoint tables unavailable (%s)", wp_status_name(st));
        if ((st = envelope_degraded(env, call, "endpoint_totals", reason)) != WP_OK) return st;
        return yyjson_mut_obj_add_null(doc, env->data, "endpoint_totals") &&
                       yyjson_mut_obj_add_null(doc, env->data, "endpoints_by_process") &&
                       yyjson_mut_obj_add_null(doc, env->data, "endpoints") &&
                       yyjson_mut_obj_add_null(doc, env->data, "endpoint_list_connections")
                   ? WP_OK
                   : WP_ERR_NOMEM;
    }
    *out = s;
    return dn_add_endpoints(call, env, &l, s, &w->after, top_n, include_addresses);
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    envelope env;
    arg_reader r;
    uint32_t window_seconds = 3, top_n = 8;
    bool include_endpoints = true, include_addresses = false;
    ep_summary *eps = NULL;
    window *w;
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) {
        return tool_fail(call, "disk_net_activity is not available in this server mode");
    }
    if ((st = envelope_begin(&env, call, "disk_net_activity")) != WP_OK) return st;
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_uint(&r, "window_seconds", 3, 1, 10, &window_seconds);
    if (st == WP_OK) st = arg_uint(&r, "top_n", 8, 1, 20, &top_n);
    if (st == WP_OK) st = arg_bool(&r, "include_endpoints", true, &include_endpoints);
    if (st == WP_OK) st = arg_bool(&r, "include_addresses", false, &include_addresses);
    if (st == WP_ERR_INVALID) return tool_fail(call, "%s", r.error);
    if (st != WP_OK) return st;
    if ((w = arena_alloc(call->arena, sizeof *w)) == NULL) return WP_ERR_NOMEM;
    memset(w, 0, sizeof *w);
    if ((st = take_window(call, ctx, window_seconds, w)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the process list could not be read (%s)", wp_status_name(st));
    }
    env.window_ms_actual = (w->delta.window_100ns + 5000u) / 10000u;
    if ((st = add_disks(call, &env, w)) != WP_OK ||
        (st = dn_add_interfaces(call, &env, ctx, &w->net0, &w->net1, w->net_status)) != WP_OK) {
        return st;
    }
    if (include_endpoints) {
        if ((st = add_endpoint_sections(call, &env, ctx, w, top_n, include_addresses, &eps)) != WP_OK) return st;
    } else if (!yyjson_mut_obj_add_null(call->doc, env.data, "endpoint_totals") ||
               !yyjson_mut_obj_add_null(call->doc, env.data, "endpoints_by_process") ||
               !yyjson_mut_obj_add_null(call->doc, env.data, "endpoints") ||
               !yyjson_mut_obj_add_null(call->doc, env.data, "endpoint_list_connections")) {
        return WP_ERR_NOMEM;
    }
    if ((st = add_processes(call, &env, w, eps, top_n)) != WP_OK) return st;
    return envelope_finish(&env, call);
}

const tool_def tool_disk_net_activity = {
    "disk_net_activity",
    "Disk latency and throughput, network interface traffic, and connections per process",
    "Over a sampling window (window_seconds, default 3): each physical disk's latency, queue, "
    "transfers and bytes per second and busy_pct (disk names are the disk number and its "
    "drive letters, e.g. \"1 C:\"); the top_n processes by I/O bytes per second (file, "
    "network and device I/O together, as Windows counts it: requests, not disk traffic, "
    "since Windows caches file writes and a virus scanner's reads count too); each physical network "
    "interface's medium (wired or wireless), its receive and send link speeds (null when it is "
    "not connected), its receive and send rates, and utilization_pct: the larger of receive "
    "rate over receive link speed and send rate over send link speed. A wireless interface "
    "has a wifi object: state (connected, disconnected, radio_off, ...), the software and "
    "hardware radio switches, signal_quality_pct, rssi_dbm, standard (e.g. 802.11ax; null "
    "means the radio type is not recognised), band, channel, frequency_mhz and "
    "channel_width_mhz; when it is not connected these values are null. The network name "
    "and the access point address are never read. default_route marks, per IPv4 and IPv6, "
    "the interface Windows uses for new connections to the internet (preferred: the lowest "
    "metric; when routes tie, tied is true and preferred is Windows' own pick, which can "
    "change when a link reconnects); connections already open keep theirs, and traffic to the "
    "local network can use either link; default_route_elsewhere names an unlisted interface "
    "(a VPN) that holds it. " WP_DESC_ROUTE_CHANGES " "
    "Wired rows have speed_duplex from the driver's settings: a setting other than auto limits "
    "the link to that speed; with auto, a link below max_offered_mbps (the fastest the "
    "installed driver offers) points to the cable, the port or the device at the other end. "
    "Every row has driver: provider, version (and version_parts, compared part by part as "
    "numbers), date and installed_utc. Provider and version are what the driver package says "
    "of itself; drivers built into Windows carry the date 2006-06-21 whatever their version, "
    "so that date is not their age; installed_utc changes with every driver update, Windows "
    "Update included, so an unchanged installed_utc means the driver did not change. With "
    "include_endpoints (default true): TCP and UDP endpoint counts, the processes with the "
    "most endpoints, and up to 50 rows of connected TCP endpoints to other machines. That "
    "list is merged by default: one row per process, state, port and remote_scope (private "
    "= the local network, public = the internet) with a count, largest first; port_role "
    "says whether port is the remote service (outbound) or one this process listens on "
    "(inbound). include_addresses=true gives one row per connection with its IP addresses "
    "instead. Addresses are "
    "never resolved to host names. Closed connections still in TIME_WAIT belong to no "
    "process (endpoint_totals.unowned). Use it when the PC feels slow on disk or network, "
    "or to see which process is downloading or talking to the internet. High latency_ms "
    "(tens of ms on an SSD) with a deep queue means the disk is the bottleneck. latency_ms "
    "is the mean time per disk I/O; Task Manager's \"Average response time\" uses another, "
    "undocumented definition and reads several times higher at light load.",
    wp_schema_disk_net_activity_input,
    wp_schema_disk_net_activity_output,
    handler,
};
