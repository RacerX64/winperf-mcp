/*
 * dump_route.c - `--dump route` (Phase 10, item 1; owner's conditions for the capture,
 * 2026-12-04). Two things:
 *  - the default routes as the tool reads them (core/netroute.h): per interface its alias, family,
 *    combined metric and whether it has the lowest;
 *  - `calls` lookups per family of the interface Windows picks for a destination only a default
 *    route reaches (netroute_best), timed, with each distinct pick counted.
 * The run is what the pktmon capture watches (COLLECTOR_NOTES 32): Learn does not say whether
 * the lookup sends a packet. Printed: interface index, alias and counts only; never an address,
 * a gateway, a source address or the probe address.
 *
 * Arguments:
 *   calls   300   lookups per family (1-10000)
 */
#include <string.h>

#include "cli/dump.h"
#include "core/arena.h"
#include "core/netif.h"
#include "core/netroute.h"
#include "core/platform.h"

const char *const route_keys[] = {"calls"};
const size_t route_key_count = sizeof route_keys / sizeof route_keys[0];

#define PICKS_MAX 8u

typedef struct pick {
    uint64_t luid;
    uint32_t if_index, count;
} pick;

static const char *alias_of(const netif_list *n, uint64_t luid)
{
    const netif_row *r = netif_find(n, luid);
    return r != NULL ? r->alias : NULL;
}

static yyjson_mut_val *family_run(dump_ctx *ctx, const netif_list *n, uint8_t family, uint32_t calls)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *arr = yyjson_mut_arr(doc);
    pick picks[PICKS_MAX];
    size_t np = 0, i;
    uint32_t k, ok = 0, failed = 0, first_error = 0, other = 0;
    uint64_t t0, t1;

    if (o == NULL || arr == NULL) return NULL;
    memset(picks, 0, sizeof picks);
    t0 = platform_steady_us();
    for (k = 0; k < calls; k++) {
        uint64_t luid;
        uint32_t index, error;
        if (netroute_best(family, &luid, &index, &error) != WP_OK) {
            if (failed++ == 0) first_error = error;
            continue;
        }
        ok++;
        for (i = 0; i < np; i++) {
            if (picks[i].luid == luid) break;
        }
        if (i == np) {
            if (np == PICKS_MAX) {
                other++;
                continue;
            }
            picks[np].luid = luid;
            picks[np].if_index = index;
            np++;
        }
        picks[i].count++;
    }
    t1 = platform_steady_us();
    for (i = 0; i < np; i++) {
        yyjson_mut_val *p = yyjson_mut_obj(doc);
        const char *alias = alias_of(n, picks[i].luid);
        if (p == NULL || !yyjson_mut_obj_add_uint(doc, p, "if_index", picks[i].if_index) ||
            !(alias != NULL ? yyjson_mut_obj_add_strcpy(doc, p, "alias", alias) : yyjson_mut_obj_add_null(doc, p, "alias")) ||
            !yyjson_mut_obj_add_uint(doc, p, "count", picks[i].count) || !yyjson_mut_arr_append(arr, p)) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "calls", calls) || !yyjson_mut_obj_add_uint(doc, o, "ok", ok) ||
        !yyjson_mut_obj_add_uint(doc, o, "failed", failed) || !yyjson_mut_obj_add_uint(doc, o, "first_error", first_error) ||
        !yyjson_mut_obj_add_val(doc, o, "picks", arr) || !yyjson_mut_obj_add_uint(doc, o, "picks_other", other) ||
        !yyjson_mut_obj_add_real(doc, o, "us_per_call", calls > 0 ? (double)(t1 - t0) / (double)calls : 0.0)) {
        return NULL;
    }
    return o;
}

wp_status dump_route(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *routes = yyjson_mut_arr(doc), *v4, *v6;
    netif_list n;
    netroute_result r;
    uint32_t calls;
    size_t i;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "calls", 300, 1, 10000, &calls)) != WP_OK) return st;
    if (routes == NULL) return WP_ERR_NOMEM;
    if ((st = netif_read(ctx->arena, &n)) != WP_OK) return st;
    st = netroute_read(ctx->arena, &r);
    if (!yyjson_mut_obj_add_uint(doc, ctx->root, "routes_error", st == WP_OK ? 0u : r.error)) return WP_ERR_NOMEM;
    for (i = 0; st == WP_OK && i < r.count; i++) {
        const netroute_entry *e = &r.entries[i];
        const char *alias = alias_of(&n, e->luid);
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o == NULL ||
            !(alias != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "alias", alias) : yyjson_mut_obj_add_null(doc, o, "alias")) ||
            !yyjson_mut_obj_add_str(doc, o, "family", e->family == NETROUTE_IPV4 ? "ipv4" : "ipv6") ||
            !yyjson_mut_obj_add_uint(doc, o, "metric", e->metric) ||
            !yyjson_mut_obj_add_bool(doc, o, "preferred", e->preferred) ||
            !yyjson_mut_obj_add_bool(doc, o, "tied", e->tied) || !yyjson_mut_arr_append(routes, o)) {
            return WP_ERR_NOMEM;
        }
    }
    v4 = family_run(ctx, &n, NETROUTE_IPV4, calls);
    v6 = family_run(ctx, &n, NETROUTE_IPV6, calls);
    return v4 != NULL && v6 != NULL && yyjson_mut_obj_add_val(doc, ctx->root, "default_routes", routes) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "best_ipv4", v4) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "best_ipv6", v6)
               ? WP_OK
               : WP_ERR_NOMEM;
}
