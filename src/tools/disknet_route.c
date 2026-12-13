/*
 * disknet_route.c - two facts on disk_net_activity's interface rows (Phase 10, item 1; owner's
 * A1-A3 and B1, 2026-12-04; docs/TOOLS.md section 6):
 *  - default_route: per family, the combined metric of the interface's default route, whether
 *    Windows uses it (preferred: the lowest metric, or on a tie Windows' own pick) and whether it
 *    ties (core/netroute.h; A1 revised (a)); default_route_elsewhere names the interface by alias
 *    when a preferred route is on one that is not listed (a VPN, a virtual switch). No address.
 *  - speed_duplex on wired rows: the driver's Speed & Duplex setting and the fastest speed its
 *    driver offers, decoded by Learn's table only (core/speed_duplex.h).
 *  - driver on every row (Phase 10 item 6a, owner's A1 and A3): the installed driver's provider,
 *    version as text and four numbers, date, and when it was last installed (core/devdriver.h).
 *
 * Pure: Windows is reached only through ctx->ops (tests/test_disknet_route.c uses the fake).
 */
#include <stdio.h>

#include "core/devdriver.h"
#include "core/netif.h"
#include "core/netroute.h"
#include "core/speed_duplex.h"
#include "tools/disknet_parts.h"
#include "core/timefmt.h"
#include "tools/tool_ctx.h"

wp_status dn_route_read(tool_call *call, envelope *env, tool_ctx *ctx, netroute_result *out, bool *ok)
{
    char reason[200];
    wp_status st = ctx->ops->netroute_read(call->arena, out);
    *ok = st == WP_OK;
    if (*ok) { /* an unsettled tie in either family: one entry each (no IPv6 route = no entry) */
        if (netroute_tie_reason(out, NETROUTE_IPV4, reason, sizeof reason) &&
            (st = envelope_degraded(env, call, "interfaces.default_route.ipv4.preferred", reason)) != WP_OK) {
            return st;
        }
        if (netroute_tie_reason(out, NETROUTE_IPV6, reason, sizeof reason) &&
            (st = envelope_degraded(env, call, "interfaces.default_route.ipv6.preferred", reason)) != WP_OK) {
            return st;
        }
        return WP_OK;
    }
    if (out->failed_call != NULL) {
        (void)snprintf(reason, sizeof reason, "%s failed (Win32 error %u)", out->failed_call, (unsigned)out->error);
    } else {
        (void)snprintf(reason, sizeof reason, "the routing table could not be read");
    }
    return envelope_degraded(env, call, "interfaces.default_route", reason);
}

/* {"preferred": .., "metric": ..} for one family, or null when the interface has none. */
static bool add_family(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const netroute_entry *e)
{
    yyjson_mut_val *f;
    if (e == NULL) return yyjson_mut_obj_add_null(doc, o, key);
    f = yyjson_mut_obj(doc);
    return f != NULL && yyjson_mut_obj_add_bool(doc, f, "preferred", e->preferred) &&
           yyjson_mut_obj_add_bool(doc, f, "tied", e->tied) && yyjson_mut_obj_add_uint(doc, f, "metric", e->metric) &&
           yyjson_mut_obj_add_val(doc, o, key, f);
}

bool dn_route_add(yyjson_mut_doc *doc, yyjson_mut_val *row, const netroute_result *r, bool ok, uint64_t luid)
{
    const netroute_entry *v4 = ok ? netroute_find(r, luid, NETROUTE_IPV4) : NULL;
    const netroute_entry *v6 = ok ? netroute_find(r, luid, NETROUTE_IPV6) : NULL;
    yyjson_mut_val *o;
    if (v4 == NULL && v6 == NULL) return yyjson_mut_obj_add_null(doc, row, "default_route");
    o = yyjson_mut_obj(doc);
    return o != NULL && add_family(doc, o, "ipv4", v4) && add_family(doc, o, "ipv6", v6) &&
           yyjson_mut_obj_add_val(doc, row, "default_route", o);
}

/* The alias of the preferred route of `family` when it is on an interface that is not a listed
 * row, or NULL. Only Windows' one pick is preferred, so at most one interface can be named. */
static const char *elsewhere(const netroute_result *r, const netif_list *n, uint8_t family)
{
    size_t i;
    for (i = 0; i < r->count; i++) {
        const netroute_entry *e = &r->entries[i];
        const netif_row *row;
        if (e->family != family || !e->preferred) continue;
        row = netif_find(n, e->luid);
        if (row == NULL) return ""; /* not in GetIfTable2's list: no alias to give */
        if (!netif_is_physical(row)) return row->alias; /* cleaned when read (netif_win.c) */
    }
    return NULL;
}

bool dn_route_add_elsewhere(yyjson_mut_doc *doc, yyjson_mut_val *data, const netroute_result *r, bool ok,
                            const netif_list *n)
{
    const char *a4, *a6;
    yyjson_mut_val *o;
    if (!ok) return yyjson_mut_obj_add_null(doc, data, "default_route_elsewhere");
    a4 = elsewhere(r, n, NETROUTE_IPV4);
    a6 = elsewhere(r, n, NETROUTE_IPV6);
    o = yyjson_mut_obj(doc);
    return o != NULL &&
           (a4 != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "ipv4", a4) : yyjson_mut_obj_add_null(doc, o, "ipv4")) &&
           (a6 != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "ipv6", a6) : yyjson_mut_obj_add_null(doc, o, "ipv6")) &&
           yyjson_mut_obj_add_val(doc, data, "default_route_elsewhere", o);
}

static const char *duplex_name(sd_duplex d)
{
    return d == SD_DUPLEX_HALF ? "half" : d == SD_DUPLEX_FULL ? "full" : NULL;
}

static bool add_u32_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint32_t v)
{
    return v != 0u ? yyjson_mut_obj_add_uint(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

wp_status dn_speed_duplex_add(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row,
                              const netif_row *r)
{
    yyjson_mut_doc *doc = call->doc;
    sd_raw raw;
    sd_info info;
    yyjson_mut_val *o;
    char reason[200];
    const char *dup;

    if (r->type != 6u) { /* wired rows only (ifType 6, Ethernet) */
        return yyjson_mut_obj_add_null(doc, row, "speed_duplex") ? WP_OK : WP_ERR_NOMEM;
    }
    if (ctx->ops->speed_duplex_read(call->arena, r->guid, &raw) != WP_OK) return WP_ERR_NOMEM;
    info = speed_duplex_summarise(&raw);
    if (!info.present) {
        if (speed_duplex_reason(&raw, reason, sizeof reason)) {
            wp_status st = envelope_degraded(env, call, "interfaces.speed_duplex", reason);
            if (st != WP_OK) return st;
        }
        return yyjson_mut_obj_add_null(doc, row, "speed_duplex") ? WP_OK : WP_ERR_NOMEM;
    }
    dup = duplex_name(info.setting_duplex);
    o = yyjson_mut_obj(doc);
    if (o == NULL ||
        !(info.setting != NULL ? yyjson_mut_obj_add_str(doc, o, "setting", info.setting)
                               : yyjson_mut_obj_add_null(doc, o, "setting")) ||
        !add_u32_or_null(doc, o, "setting_mbps", info.setting_mbps) ||
        !(dup != NULL ? yyjson_mut_obj_add_str(doc, o, "setting_duplex", dup)
                      : yyjson_mut_obj_add_null(doc, o, "setting_duplex")) ||
        !add_u32_or_null(doc, o, "max_offered_mbps", info.max_offered_mbps) ||
        !yyjson_mut_obj_add_uint(doc, o, "offered_unrecognised", info.offered_unrecognised) ||
        !yyjson_mut_obj_add_val(doc, row, "speed_duplex", o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static bool add_text_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *s, bool read)
{
    return read ? yyjson_mut_obj_add_strcpy(doc, o, key, s) : yyjson_mut_obj_add_null(doc, o, key);
}

/* A FILETIME as "2026-04-07" (date_only) or the usual UTC time; null when absent. */
static bool add_when(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft, bool date_only)
{
    char buf[40];
    if (ft == 0u) return yyjson_mut_obj_add_null(doc, o, key);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    if (date_only) buf[10] = '\0'; /* "YYYY-MM-DD" */
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

wp_status dn_driver_add(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *row, const netif_row *r)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o, *parts;
    dd_info d;
    char reason[200];
    uint32_t p[4];
    size_t k;
    if (ctx->ops->driver_read(call->arena, r->guid, &d) != WP_OK) return WP_ERR_NOMEM;
    if (devdriver_reason(&d, reason, sizeof reason)) {
        wp_status st = envelope_degraded(env, call, "interfaces.driver", reason);
        if (st != WP_OK) return st;
        return yyjson_mut_obj_add_null(doc, row, "driver") ? WP_OK : WP_ERR_NOMEM;
    }
    if (d.state != DD_FOUND) { /* no device for this interface: nothing to report */
        return yyjson_mut_obj_add_null(doc, row, "driver") ? WP_OK : WP_ERR_NOMEM;
    }
    o = yyjson_mut_obj(doc);
    parts = yyjson_mut_arr(doc);
    if (o == NULL || parts == NULL) return WP_ERR_NOMEM;
    if (d.outcome[DD_P_VERSION] == DD_READ && devdriver_version_parts(d.version, p)) {
        for (k = 0; k < 4u; k++) {
            if (!yyjson_mut_arr_add_uint(doc, parts, p[k])) return WP_ERR_NOMEM;
        }
    }
    if (!add_text_or_null(doc, o, "provider", d.provider, d.outcome[DD_P_PROVIDER] == DD_READ) ||
        !add_text_or_null(doc, o, "version", d.version, d.outcome[DD_P_VERSION] == DD_READ) ||
        !(yyjson_mut_arr_size(parts) == 4u ? yyjson_mut_obj_add_val(doc, o, "version_parts", parts)
                                           : yyjson_mut_obj_add_null(doc, o, "version_parts")) ||
        !add_when(doc, o, "date", d.outcome[DD_P_DATE] == DD_READ ? d.driver_date : 0u, true) ||
        !add_when(doc, o, "installed_utc", d.outcome[DD_P_INSTALL] == DD_READ ? d.install_date : 0u, false) ||
        !yyjson_mut_obj_add_val(doc, row, "driver", o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
