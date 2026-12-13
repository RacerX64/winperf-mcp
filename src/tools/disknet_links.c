/*
 * disknet_links.c - disk_net_activity's `interfaces` (docs/TOOLS.md section 6; Phase 9 item
 * 2, owner-approved P1-P3 2026-12-04): per physical interface its medium, both link speeds
 * (null unless connected), its rates and utilization_pct; per wireless interface a `wifi`
 * object from the four allowed WLAN queries (core/wifi.h). Never a network name or an access
 * point address: they are never read.
 *
 * Pure: Windows is reached only through ctx->ops (tests/test_disknet_links.c uses the fake).
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/netif.h"
#include "core/wifi.h"
#include "tools/disknet_parts.h"
#include "tools/proc_rows.h"
#include "tools/tool_ctx.h"

#define TYPE_WIFI 71u /* IANA ifType ieee80211 */

static bool add_u32_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool has, uint32_t v)
{
    return has ? yyjson_mut_obj_add_uint(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static bool add_str_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *v)
{
    return v != NULL ? yyjson_mut_obj_add_str(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

/* Why no Wi-Fi interface could be read at all, or false when the list was read. */
static bool list_failed(const wifi_list *w, char *reason, size_t cap)
{
    if (!w->dll_loaded) {
        (void)snprintf(reason, cap, "Wi-Fi details not read: wlanapi.dll could not be loaded (Win32 error %u)",
                       (unsigned)w->load_error);
    } else if (w->missing != NULL) {
        (void)snprintf(reason, cap, "Wi-Fi details not read: wlanapi.dll has no %s", w->missing);
    } else if (w->open_error != 0u) {
        (void)snprintf(reason, cap, "Wi-Fi details not read: the WLAN service could not be opened (Win32 error %u)",
                       (unsigned)w->open_error);
    } else if (w->enum_error != 0u) {
        (void)snprintf(reason, cap, "Wi-Fi details not read: the WLAN service did not list its adapters (Win32 error %u)",
                       (unsigned)w->enum_error);
    } else {
        return false;
    }
    return true;
}

static const wifi_iface *find_iface(const wifi_list *w, const uint8_t guid[16])
{
    size_t i;
    for (i = 0; i < w->count; i++) {
        if (memcmp(w->ifaces[i].guid, guid, 16) == 0) return &w->ifaces[i];
    }
    return NULL;
}

/* The `wifi` object of one wireless row, and its degraded[] entries. */
static wp_status wifi_object(tool_call *call, envelope *env, const wifi_iface *wi, yyjson_mut_val **out)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    wifi_summary s;
    wp_status st;

    if (o == NULL) return WP_ERR_NOMEM;
    wifi_summarize(wi, &s);
    if (!yyjson_mut_obj_add_str(doc, o, "state", s.state) ||
        !add_str_or_null(doc, o, "software_radio", s.software_radio) ||
        !add_str_or_null(doc, o, "hardware_radio", s.hardware_radio) ||
        !add_u32_or_null(doc, o, "signal_quality_pct", s.has_quality, s.link_quality) ||
        !(s.has_rssi ? yyjson_mut_obj_add_int(doc, o, "rssi_dbm", s.rssi) : yyjson_mut_obj_add_null(doc, o, "rssi_dbm")) ||
        !add_str_or_null(doc, o, "standard", s.has_phy ? wifi_standard(s.phy_type) : NULL) ||
        !add_str_or_null(doc, o, "band", s.band) || !add_u32_or_null(doc, o, "channel", s.has_channel, s.channel) ||
        !add_u32_or_null(doc, o, "frequency_mhz", s.has_frequency, s.frequency) ||
        !add_u32_or_null(doc, o, "channel_width_mhz", s.has_bandwidth, s.bandwidth)) {
        return WP_ERR_NOMEM;
    }
    if (s.degraded != NULL) {
        char reason[200];
        if (s.degraded_error != 0u) {
            (void)snprintf(reason, sizeof reason, "%s (Win32 error %u)", s.degraded, (unsigned)s.degraded_error);
        } else {
            (void)snprintf(reason, sizeof reason, "%s", s.degraded);
        }
        if ((st = envelope_degraded(env, call, "interfaces.wifi", reason)) != WP_OK) return st;
    }
    if (s.radio_degraded) {
        char reason[160];
        wifi_radio_reason(&s, reason, sizeof reason);
        if ((st = envelope_degraded(env, call, "interfaces.wifi.software_radio", reason)) != WP_OK ||
            (st = envelope_degraded(env, call, "interfaces.wifi.hardware_radio", reason)) != WP_OK) {
            return st;
        }
    }
    *out = o;
    return WP_OK;
}

/* Read the Wi-Fi interfaces once, only when a physical wireless interface is listed. */
static wifi_list *read_wifi(tool_call *call, tool_ctx *ctx, const netif_list *n)
{
    size_t i;
    wifi_list *w;
    for (i = 0; i < n->count; i++) {
        if (netif_is_physical(&n->rows[i]) && n->rows[i].type == TYPE_WIFI) break;
    }
    if (i == n->count || (w = arena_alloc(call->arena, sizeof *w)) == NULL) return NULL;
    (void)ctx->ops->wifi_read(w);
    return w;
}

wp_status dn_add_interfaces(tool_call *call, envelope *env, tool_ctx *ctx, const netif_list *n0, const netif_list *n1,
                            wp_status net_status)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    uint64_t elapsed = 0;
    size_t i, other = 0;
    wifi_list *wifi = NULL;
    char list_reason[160];
    bool wifi_list_failed = false, routes_ok = false;
    netroute_result routes;
    wp_status st;

    memset(&routes, 0, sizeof routes); /* every field zero, the tie outcomes included */

    if (arr == NULL) return WP_ERR_NOMEM;
    if (net_status != WP_OK) {
        char reason[80];
        (void)snprintf(reason, sizeof reason, "GetIfTable2 failed (Win32 error %u)",
                       (unsigned)(n0->error != 0 ? n0->error : n1->error));
        if ((st = envelope_degraded(env, call, "interfaces", reason)) != WP_OK) return st;
    } else {
        if (n1->steady_us > n0->steady_us) elapsed = n1->steady_us - n0->steady_us;
        wifi = read_wifi(call, ctx, n1);
        wifi_list_failed = wifi != NULL && list_failed(wifi, list_reason, sizeof list_reason);
        if ((st = dn_route_read(call, env, ctx, &routes, &routes_ok)) != WP_OK) return st;
    }
    for (i = 0; net_status == WP_OK && i < n1->count; i++) {
        const netif_row *r = &n1->rows[i], *b = netif_find(n0, r->luid);
        yyjson_mut_val *o, *wo = NULL;
        double rx = 0.0, tx = 0.0, use = 0.0;
        bool rate, use_ok, up = netif_connected(r);
        if (!netif_is_physical(r)) {
            other++;
            continue;
        }
        rate = b != NULL && netif_rate(b, r, elapsed, &rx, &tx);
        use_ok = rate && netif_utilization(r, rx, tx, &use);
        if (r->type == TYPE_WIFI && wifi != NULL) {
            const wifi_iface *wi = wifi_list_failed ? NULL : find_iface(wifi, r->guid);
            if (wi != NULL) {
                if ((st = wifi_object(call, env, wi, &wo)) != WP_OK) return st;
            } else if ((st = envelope_degraded(env, call, "interfaces.wifi",
                                               wifi_list_failed ? list_reason
                                                                : "Wi-Fi details not read: the WLAN service does not list this adapter")) != WP_OK) {
                return st;
            }
        }
        o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", r->alias) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "description", r->description) ||
            !yyjson_mut_obj_add_str(doc, o, "medium", netif_medium(r->type)) ||
            !yyjson_mut_obj_add_bool(doc, o, "connected", up) ||
            !(up ? yyjson_mut_obj_add_uint(doc, o, "link_rx_bits_per_s", r->rx_link_bps)
                 : yyjson_mut_obj_add_null(doc, o, "link_rx_bits_per_s")) ||
            !(up ? yyjson_mut_obj_add_uint(doc, o, "link_tx_bits_per_s", r->tx_link_bps)
                 : yyjson_mut_obj_add_null(doc, o, "link_tx_bits_per_s")) ||
            !proc_rows_add_rate(doc, o, "rx_bytes_per_s", rate, rx, 0) ||
            !proc_rows_add_rate(doc, o, "tx_bytes_per_s", rate, tx, 0) ||
            !proc_rows_add_rate(doc, o, "utilization_pct", use_ok, use, 1) ||
            !(wo != NULL ? yyjson_mut_obj_add_val(doc, o, "wifi", wo) : yyjson_mut_obj_add_null(doc, o, "wifi")) ||
            !dn_route_add(doc, o, &routes, routes_ok, r->luid)) {
            return WP_ERR_NOMEM;
        }
        if ((st = dn_speed_duplex_add(call, env, ctx, o, r)) != WP_OK) return st;
        if ((st = dn_driver_add(call, env, ctx, o, r)) != WP_OK) return st;
        if (!yyjson_mut_arr_append(arr, o)) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, env->data, "interfaces", arr) &&
                   yyjson_mut_obj_add_uint(doc, env->data, "other_interface_count", other) &&
                   dn_route_add_elsewhere(doc, env->data, &routes, routes_ok && net_status == WP_OK, n1)
               ? WP_OK
               : WP_ERR_NOMEM;
}
