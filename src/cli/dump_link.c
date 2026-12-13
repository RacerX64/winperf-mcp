/*
 * dump_link.c - `--dump link` (Phase 9, item 2): per physical network interface its medium
 * and link speeds (GetIfTable2), and per Wi-Fi interface what the three allowed WLAN queries
 * answer (core/wifi.h), raw and as a tool row would summarize it. The measurement behind
 * item 2's placement and sizes; oracles: `netsh wlan show interfaces` and Get-NetAdapter.
 *
 * Each call into wlanapi.dll is announced on stderr BEFORE it is made (owner's condition,
 * 2026-12-04), so a location prompt, if one ever appears, can be tied to the call that
 * caused it: the last "link: calling" line before the prompt is the one.
 *
 * Never printed, because never read: the network name (SSID) and the access point's
 * address (BSSID). The descriptions printed are the adapters' driver names.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/arena.h"
#include "core/netif.h"
#include "core/platform.h"
#include "core/wifi.h"

static void announce(void *ctx, const char *call, const char *adapter)
{
    (void)ctx;
    /* platform_write_stderr writes straight to the handle (no C buffer), so the line is on
     * screen before the call is made, whatever happens next */
    platform_write_stderr("link: calling ", 14);
    platform_write_stderr(call, strlen(call));
    if (adapter != NULL) {
        platform_write_stderr(" for \"", 6);
        platform_write_stderr(adapter, strlen(adapter));
        platform_write_stderr("\"", 1);
    }
    platform_write_stderr("\n", 1);
}

static bool add_u32_if(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool has, uint32_t v)
{
    return has ? yyjson_mut_obj_add_uint(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *query_json(yyjson_mut_doc *doc, bool ok, uint32_t error, uint64_t us)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_bool(doc, o, "ok", ok) || !yyjson_mut_obj_add_uint(doc, o, "error", error) ||
        !yyjson_mut_obj_add_uint(doc, o, "us", us)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *raw_json(yyjson_mut_doc *doc, const wifi_iface *w)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *rt, *rssi, *ch, *links;
    size_t i;
    yyjson_mut_val *radio;
    if (o == NULL) return NULL;
    radio = query_json(doc, w->radio.ok, w->radio.error, w->radio_us);
    if (radio == NULL) return NULL;
    if (w->radio.ok && (!yyjson_mut_obj_add_uint(doc, radio, "phys", w->radio.phys) ||
                        !yyjson_mut_obj_add_str(doc, radio, "software", wifi_radio_name(w->radio.software)) ||
                        !yyjson_mut_obj_add_str(doc, radio, "hardware", wifi_radio_name(w->radio.hardware)) ||
                        !yyjson_mut_obj_add_bool(doc, radio, "malformed", w->radio.malformed))) {
        return NULL;
    }
    if (!yyjson_mut_obj_add_val(doc, o, "radio_state", radio)) return NULL;
    rt = query_json(doc, w->rt.ok, w->rt.error, w->rt_us);
    rssi = query_json(doc, w->rssi_ok, w->rssi_error, w->rssi_us);
    ch = query_json(doc, w->channel_ok, w->channel_error, w->channel_us);
    links = yyjson_mut_arr(doc);
    if (rt == NULL || rssi == NULL || ch == NULL || links == NULL) return NULL;
    if (w->rt.ok) {
        for (i = 0; i < w->rt.link_count; i++) {
            yyjson_mut_val *l = yyjson_mut_obj(doc);
            if (l == NULL || !yyjson_mut_obj_add_uint(doc, l, "frequency", w->rt.links[i].frequency) ||
                !yyjson_mut_obj_add_uint(doc, l, "bandwidth", w->rt.links[i].bandwidth) ||
                !yyjson_mut_obj_add_int(doc, l, "rssi", w->rt.links[i].rssi) || !yyjson_mut_arr_append(links, l)) {
                return NULL;
            }
        }
        if (!yyjson_mut_obj_add_uint(doc, rt, "phy_type", w->rt.phy_type) ||
            !yyjson_mut_obj_add_uint(doc, rt, "link_quality", w->rt.link_quality) ||
            !yyjson_mut_obj_add_uint(doc, rt, "rx_rate", w->rt.rx_rate) ||
            !yyjson_mut_obj_add_uint(doc, rt, "tx_rate", w->rt.tx_rate) || !yyjson_mut_obj_add_bool(doc, rt, "mlo", w->rt.mlo) ||
            !yyjson_mut_obj_add_uint(doc, rt, "links_reported", w->rt.links_reported) ||
            !yyjson_mut_obj_add_bool(doc, rt, "malformed", w->rt.malformed) || !yyjson_mut_obj_add_val(doc, rt, "links", links)) {
            return NULL;
        }
    }
    if (w->rssi_ok && !yyjson_mut_obj_add_int(doc, rssi, "value", w->rssi)) return NULL;
    if (w->channel_ok && !yyjson_mut_obj_add_uint(doc, ch, "value", w->channel)) return NULL;
    return yyjson_mut_obj_add_val(doc, o, "realtime_connection_quality", rt) && yyjson_mut_obj_add_val(doc, o, "rssi", rssi) &&
                   yyjson_mut_obj_add_val(doc, o, "channel_number", ch)
               ? o
               : NULL;
}

static yyjson_mut_val *summary_json(yyjson_mut_doc *doc, const wifi_iface *w)
{
    wifi_summary s;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    wifi_summarize(w, &s);
    if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "state", s.state) ||
        !(s.software_radio != NULL ? yyjson_mut_obj_add_str(doc, o, "software_radio", s.software_radio)
                                   : yyjson_mut_obj_add_null(doc, o, "software_radio")) ||
        !(s.hardware_radio != NULL ? yyjson_mut_obj_add_str(doc, o, "hardware_radio", s.hardware_radio)
                                   : yyjson_mut_obj_add_null(doc, o, "hardware_radio")) ||
        !add_u32_if(doc, o, "link_quality", s.has_quality, s.link_quality) ||
        !add_u32_if(doc, o, "phy_type", s.has_phy, s.phy_type) || !add_u32_if(doc, o, "rx_rate", s.has_rates, s.rx_rate) ||
        !add_u32_if(doc, o, "tx_rate", s.has_rates, s.tx_rate) ||
        !(s.has_rssi ? yyjson_mut_obj_add_int(doc, o, "rssi", s.rssi) : yyjson_mut_obj_add_null(doc, o, "rssi")) ||
        !(s.rssi_from != NULL ? yyjson_mut_obj_add_str(doc, o, "rssi_from", s.rssi_from) : yyjson_mut_obj_add_null(doc, o, "rssi_from")) ||
        !add_u32_if(doc, o, "frequency", s.has_frequency, s.frequency) ||
        !add_u32_if(doc, o, "bandwidth", s.has_bandwidth, s.bandwidth) ||
        !(s.band != NULL ? yyjson_mut_obj_add_str(doc, o, "band", s.band) : yyjson_mut_obj_add_null(doc, o, "band")) ||
        !add_u32_if(doc, o, "channel", s.has_channel, s.channel) ||
        !(s.degraded != NULL ? yyjson_mut_obj_add_str(doc, o, "degraded", s.degraded) : yyjson_mut_obj_add_null(doc, o, "degraded"))) {
        return NULL;
    }
    if (s.radio_degraded) {
        char reason[160];
        wifi_radio_reason(&s, reason, sizeof reason);
        if (!yyjson_mut_obj_add_strcpy(doc, o, "radio_degraded", reason)) return NULL;
    } else if (!yyjson_mut_obj_add_null(doc, o, "radio_degraded")) {
        return NULL;
    }
    return o;
}

static const netif_row *by_guid(const netif_list *l, const uint8_t guid[16])
{
    size_t i;
    for (i = 0; i < l->count; i++) {
        if (memcmp(l->rows[i].guid, guid, 16) == 0) return &l->rows[i];
    }
    return NULL;
}

wp_status dump_link(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *ifs = yyjson_mut_arr(doc), *wl = yyjson_mut_obj(doc), *wrows = yyjson_mut_arr(doc);
    netif_list nl;
    wifi_list *w = arena_alloc(ctx->arena, sizeof *w); /* about 4 KiB: kept off the stack */
    size_t i;
    wp_status st;

    if (ifs == NULL || wl == NULL || wrows == NULL || w == NULL) return WP_ERR_NOMEM;
    if ((st = netif_read(ctx->arena, &nl)) != WP_OK) {
        (void)snprintf(ctx->error, sizeof ctx->error, "GetIfTable2 failed (error %u)", (unsigned)nl.error);
        return st;
    }
    for (i = 0; i < nl.count; i++) {
        const netif_row *r = &nl.rows[i];
        yyjson_mut_val *o;
        if (!netif_is_physical(r)) continue;
        o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "alias", r->alias) ||
            !yyjson_mut_obj_add_strcpy(doc, o, "description", r->description) ||
            !yyjson_mut_obj_add_uint(doc, o, "if_type", r->type) ||
            !yyjson_mut_obj_add_str(doc, o, "medium", netif_medium(r->type)) ||
            !yyjson_mut_obj_add_uint(doc, o, "oper_status", r->oper_status) ||
            !yyjson_mut_obj_add_uint(doc, o, "media_state", r->media_state) ||
            !yyjson_mut_obj_add_uint(doc, o, "rx_link_bps", r->rx_link_bps) ||
            !yyjson_mut_obj_add_uint(doc, o, "tx_link_bps", r->tx_link_bps) || !yyjson_mut_arr_append(ifs, o)) {
            return WP_ERR_NOMEM;
        }
    }

    (void)wifi_read(w, announce, NULL);
    for (i = 0; i < w->count; i++) {
        const netif_row *r = by_guid(&nl, w->ifaces[i].guid);
        yyjson_mut_val *o = yyjson_mut_obj(doc), *raw = raw_json(doc, &w->ifaces[i]), *sum = summary_json(doc, &w->ifaces[i]);
        const char *state = wifi_state_name(w->ifaces[i].state);
        if (o == NULL || raw == NULL || sum == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "description", w->ifaces[i].description) ||
            !(r != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "alias", r->alias) : yyjson_mut_obj_add_null(doc, o, "alias")) ||
            !yyjson_mut_obj_add_uint(doc, o, "state_value", w->ifaces[i].state) ||
            !(state != NULL ? yyjson_mut_obj_add_str(doc, o, "state", state) : yyjson_mut_obj_add_null(doc, o, "state")) ||
            !yyjson_mut_obj_add_val(doc, o, "raw", raw) || !yyjson_mut_obj_add_val(doc, o, "row", sum) ||
            !yyjson_mut_arr_append(wrows, o)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_strcpy(doc, wl, "dll", w->dll_path) || !yyjson_mut_obj_add_bool(doc, wl, "loaded", w->dll_loaded) ||
        !yyjson_mut_obj_add_uint(doc, wl, "load_error", w->load_error) ||
        !(w->missing != NULL ? yyjson_mut_obj_add_str(doc, wl, "missing", w->missing) : yyjson_mut_obj_add_null(doc, wl, "missing")) ||
        !yyjson_mut_obj_add_uint(doc, wl, "open_error", w->open_error) ||
        !yyjson_mut_obj_add_uint(doc, wl, "negotiated_version", w->negotiated_version) ||
        !yyjson_mut_obj_add_uint(doc, wl, "enum_error", w->enum_error) || !yyjson_mut_obj_add_bool(doc, wl, "cut", w->cut) ||
        !yyjson_mut_obj_add_val(doc, wl, "interfaces", wrows)) {
        return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "interfaces", ifs) && yyjson_mut_obj_add_val(doc, ctx->root, "wlan", wl)
               ? WP_OK
               : WP_ERR_NOMEM;
}
