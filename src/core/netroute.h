/*
 * netroute.h - which interface carries the default route (Phase 10, item 1, Issue #42; owner's
 * A1-A3, 2026-12-04). netroute_win.c reads the routing table and the interface metrics; this
 * pure part (netroute.c, test_netroute) decides which default route Windows prefers.
 *
 * Source (Microsoft Learn, MIB_IPFORWARD_ROW2, read 2026-12-04): a route whose destination prefix
 * and prefix length are both zero is a default route, and there can be one per adapter. "The
 * actual route metric used to compute the route preference is the summation of interface metric
 * specified in the Metric member of the MIB_IPINTERFACE_ROW structure and the route metric
 * offset." So the preferred default route of a family is the one with the lowest sum. Learn
 * documents no tie-break for current Windows (the XP-era rule, the adapter binding order, is a
 * setting Windows 10 removed), so on a tie the pick is Windows' own answer (netroute_best), and
 * every route at the lowest sum is marked `tied` (A1 revised (a), owner 2026-12-04).
 *
 * No address is kept: only which interface (its LUID) and the metric. A gateway address never
 * leaves the reader (A1; DESIGN.md section 7).
 */
#ifndef WP_CORE_NETROUTE_H
#define WP_CORE_NETROUTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define NETROUTE_IPV4 4u
#define NETROUTE_IPV6 6u

/* One default route as read (netroute_win.c). `route_metric` is the route's own metric offset. */
typedef struct netroute_default {
    uint64_t luid;          /* the interface it leaves through (MIB_IF_ROW2.InterfaceLuid) */
    uint8_t family;         /* NETROUTE_IPV4 or NETROUTE_IPV6 */
    uint32_t route_metric;
} netroute_default;

/* One interface's IP settings for a family (MIB_IPINTERFACE_ROW). */
typedef struct netroute_ifmetric {
    uint64_t luid;
    uint8_t family;
    uint32_t metric;        /* the interface metric, automatic or set by hand */
    bool connected;         /* MIB_IPINTERFACE_ROW.Connected */
} netroute_ifmetric;

/* The answer for one interface and family: the lowest combined metric among its default routes,
 * and whether that is the family's lowest. Only interfaces with a usable default route get one. */
typedef struct netroute_entry {
    uint64_t luid;
    uint8_t family;
    uint64_t metric;        /* route metric + interface metric (64 bits: two 32-bit values summed) */
    bool preferred;         /* the route Windows uses for new connections in this family */
    bool tied;              /* one of several routes at the family's lowest metric */
} netroute_entry;

/* How a tie in one family was settled. */
typedef enum netroute_tie_outcome {
    NETROUTE_NO_TIE = 0,    /* one route at the lowest metric (or none): preferred by the metric */
    NETROUTE_TIE_PICKED,    /* Windows' pick is one of the tied routes: that one is preferred */
    NETROUTE_TIE_FAILED,    /* the lookup failed: no route is preferred (`error`) */
    NETROUTE_TIE_OUTSIDE    /* Windows picked an interface outside the tied set: none preferred */
} netroute_tie_outcome;

typedef struct netroute_tie {
    netroute_tie_outcome outcome;
    uint32_t error;         /* the lookup's Windows error for NETROUTE_TIE_FAILED */
} netroute_tie;

typedef struct netroute_result {
    netroute_entry *entries;
    size_t count;
    uint32_t error;         /* the Windows error when the tables could not be read, else 0 */
    const char *failed_call;/* the call that failed, or NULL */
    netroute_tie ties[2];   /* [0] IPv4, [1] IPv6 */
} netroute_result;

/* Read both tables (netroute_win.c) and compute. WP_ERR_IO with `error` and `failed_call` set
 * when Windows refuses; the caller reports it in degraded[]. */
wp_status netroute_read(arena *a, netroute_result *out);

/* Which interface Windows picks for a destination only a default route reaches (Phase 10 item 1,
 * A1-rev (a), owner 2026-12-04): GetBestInterfaceEx for a documentation address, 192.0.2.1 (RFC
 * 5737) or 2001:db8::1 (RFC 3849), kept inside netroute_win.c and never returned or printed.
 * Learn says only that the call "retrieves the index of the interface that has the best route";
 * that it sends no packet was measured on the owner's PC (COLLECTOR_NOTES 32), not documented.
 * Its input is a numeric address, so no name can be resolved. WP_ERR_IO with `error` when Windows
 * refuses (or the index has no LUID). */
wp_status netroute_best(uint8_t family, uint64_t *luid, uint32_t *if_index, uint32_t *error);

/* Pure (netroute.c). A route counts only when its interface's metric for that family is known
 * and the interface is connected; a route without one is left out (Windows does not use it).
 * Several default routes on one interface (two gateways) give one entry with the lowest sum.
 * A family's single lowest route is `preferred`; several at the lowest are each `tied` and none is
 * preferred until netroute_settle_tie. `out` must have room for `route_count` entries. Returns
 * how many were written. */
size_t netroute_compute(const netroute_default *routes, size_t route_count,
                        const netroute_ifmetric *ifs, size_t if_count, netroute_entry *out);

/* True when `family` has more than one route at its lowest metric in `r`. */
bool netroute_has_tie(const netroute_result *r, uint8_t family);

/* Settle a tie with Windows' answer: `ok` and `pick` from netroute_best (its `error` when not ok).
 * The tied route on `pick` becomes preferred (PICKED); a failed lookup (FAILED) or a pick outside
 * the tied set (OUTSIDE) leaves every tied route not preferred. Sets r->ties[family]. No tie: no
 * change. */
void netroute_settle_tie(netroute_result *r, uint8_t family, bool ok, uint64_t pick, uint32_t error);

/* The degraded[] reason for an unsettled tie, or false when there is none. */
bool netroute_tie_reason(const netroute_result *r, uint8_t family, char *buf, size_t cap);

/* The entry for this interface and family, or NULL when it has no usable default route. */
const netroute_entry *netroute_find(const netroute_result *r, uint64_t luid, uint8_t family);

#endif
