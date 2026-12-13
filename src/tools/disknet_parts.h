/*
 * disknet_parts.h - the parts of disk_net_activity (docs/TOOLS.md section 6) shared by its
 * files: disk_net_activity.c (the window, disks, processes), disknet_links.c (the interfaces
 * and their Wi-Fi details) and disknet_endpoints.c (the endpoint sections). Pure: no Windows
 * calls.
 */
#ifndef WP_TOOLS_DISKNET_PARTS_H
#define WP_TOOLS_DISKNET_PARTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/endpoints.h"
#include "core/netif.h"
#include "core/netroute.h"
#include "core/proc_snapshot.h"
#include "tools/envelope.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define DN_ENDPOINT_LIST_MAX 50u /* rows in `endpoints` (merged or not); more sets truncated */

/* Endpoints owned by one process. */
typedef struct ep_proc {
    uint32_t pid;
    uint32_t tcp, udp;
    uint32_t listening;      /* TCP LISTEN */
    uint32_t established;    /* TCP ESTABLISHED */
    uint32_t remote_public;  /* connected TCP (not LISTEN, not TIME_WAIT) to a public address */
} ep_proc;

typedef struct ep_summary {
    uint32_t tcp, udp, listening, established, time_wait;
    uint32_t scope[EP_SCOPE_COUNT]; /* remote scope of connected TCP endpoints */
    uint32_t unowned;               /* rows of pid 0: closed connections no process owns */
    ep_proc *procs;                 /* by endpoint count, largest first; ties by pid */
    size_t proc_count;
} ep_summary;

/* Count `l` (its rows are sorted by pid, then port, in place). Rows owned by pid 0 are
 * counted in the totals and in `unowned`, never as a process: Windows lists closed
 * connections waiting out TIME_WAIT under the System Idle Process (COLLECTOR_NOTES 12). */
wp_status ep_summarize(ep_list *l, arena *a, ep_summary *out);

/* The process's endpoints, or NULL when it has none. */
const ep_proc *ep_summary_find(const ep_summary *s, uint32_t pid);

/* The cleaned image name of `pid` in `snap` into buf ("" when it is not there). */
void dn_process_name(const proc_snapshot *snap, uint32_t pid, char *buf, size_t cap);

/* "endpoints" and "endpoint_list_connections" into env->data: connected TCP endpoints (not
 * listening, not TIME_WAIT) to other machines (loopback left out), of every process or
 * only `pid` (one_pid). By default merged by pid, state, port role and port, and remote
 * scope, with a count; with include_addresses one row per connection. Largest count
 * first, cut at `max_rows` (sets env->truncated). Also used by process_detail. */
wp_status dn_add_connection_list(tool_call *call, envelope *env, const ep_list *l, const proc_snapshot *snap,
                                 bool include_addresses, bool one_pid, uint32_t pid, size_t max_rows);

/* endpoint_totals, endpoints_by_process (top_n) and endpoints into env->data, with a
 * degraded[] entry for each table Windows refused. */
wp_status dn_add_endpoints(tool_call *call, envelope *env, const ep_list *l, const ep_summary *s,
                           const proc_snapshot *snap, uint32_t top_n, bool include_addresses);

/* "interfaces" and "other_interface_count" into env->data from the two GetIfTable2 reads
 * (net_status: WP_OK, or why there are none), with the Wi-Fi details of wireless rows. */
wp_status dn_add_interfaces(tool_call *call, envelope *env, tool_ctx *ctx, const netif_list *n0, const netif_list *n1,
                            wp_status net_status);

/* Phase 10 item 1 (disknet_route.c). Read the default routes once (ctx->ops->netroute_read);
 * a refusal is one degraded[] entry for interfaces.default_route and `ok` false. */
wp_status dn_route_read(tool_call *call, envelope *env, tool_ctx *ctx, netroute_result *out, bool *ok);

/* "default_route" on one row: {"ipv4": {"preferred", "metric"} | null, "ipv6": ...}, or null when
 * the interface has no usable default route (or the table was not read). */
bool dn_route_add(yyjson_mut_doc *doc, yyjson_mut_val *row, const netroute_result *r, bool ok, uint64_t luid);

/* "default_route_elsewhere" in data: per family the alias of an unlisted interface holding a
 * preferred default route, else null; the whole field null when the table was not read. */
bool dn_route_add_elsewhere(yyjson_mut_doc *doc, yyjson_mut_val *data, const netroute_result *r, bool ok,
                            const netif_list *n);

/* "speed_duplex" on one row: null unless wired (ifType 6) and the driver defines *SpeedDuplex; a
 * key that could not be read is null with a degraded[] entry for interfaces.speed_duplex. */
wp_status dn_speed_duplex_add(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row,
                              const netif_row *r);

/* "driver" on one row (Phase 10 item 6a): provider, version, version_parts, date and
 * installed_utc of the interface's device; null with no entry when it has no device, null with a
 * degraded[] entry for interfaces.driver when the read was refused. */
wp_status dn_driver_add(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row, const netif_row *r);

#endif
