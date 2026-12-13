/*
 * test_disknet_links.c - disk_net_activity's interfaces (tools/disknet_links.c; Phase 9 item 2,
 * owner-approved P1-P3, 2026-12-04) on fake GetIfTable2 rows and a fake Wi-Fi read:
 *  - utilization_pct per direction, with unequal receive and send speeds;
 *  - both link speeds and utilization_pct null when the interface is not connected (the stale
 *    speed Windows keeps after a Wi-Fi link drops);
 *  - the wifi object: connected, disconnected and radio_off without a degraded[] entry; the
 *    realtime query refused (fallback values and a reason); radio_state refused; the Wi-Fi
 *    list unreadable or an adapter not listed; a radio type not recognised (standard null);
 *  - wifi null on wired rows, and no Wi-Fi read when no wireless interface is listed.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/disknet_parts.h"
#include "tools/tool_ctx.h"

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    envelope env;
    wp_status st;
} run;

static netif_row r0[3], r1[3];
static netif_list n0, n1;

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return yyjson_mut_obj_get(o, k); }
static bool is_null(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_null(v); }
static double num(yyjson_mut_val *v) { return yyjson_mut_get_num(v); }
static bool near(double a, double b) { return fabs(a - b) < 0.05; }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }

static void add(size_t i, const char *alias, uint32_t type, uint8_t guid_byte, uint32_t oper, uint64_t rx_link,
                uint64_t tx_link, uint64_t in1, uint64_t out1)
{
    netif_row *a = &r0[i], *b = &r1[i];
    memset(a, 0, sizeof *a);
    a->luid = 100u + i;
    (void)snprintf(a->alias, sizeof a->alias, "%s", alias);
    (void)snprintf(a->description, sizeof a->description, "%s adapter", alias);
    a->type = type;
    a->hardware = a->connector = true;
    a->oper_status = oper;
    a->rx_link_bps = rx_link;
    a->tx_link_bps = tx_link;
    memset(a->guid, guid_byte, sizeof a->guid);
    *b = *a;
    b->in_octets = in1;
    b->out_octets = out1;
}

static void lists(size_t count)
{
    n0.rows = r0; n0.count = count; n0.steady_us = 1000000u;
    n1.rows = r1; n1.count = count; n1.steady_us = 1000000u + 2000000u; /* a 2 s window */
}

static void start(run *x)
{
    yyjson_alc alc;
    arena_init(&x->a, 4u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    CHECK(envelope_begin(&x->env, &x->call, "disk_net_activity") == WP_OK);
    x->st = dn_add_interfaces(&x->call, &x->env, &x->ctx, &n0, &n1, WP_OK);
    CHECK(x->st == WP_OK);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *row(run *x, size_t i) { return yyjson_mut_arr_get(get(x->env.data, "interfaces"), i); }
static size_t degraded_count(run *x) { return yyjson_mut_arr_size(x->env.degraded); }

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(x->env.degraded, i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) return yyjson_mut_get_str(get(e, "reason"));
        }
    }
    return NULL;
}

/* A connected AX211 as measured on 2026-12-04. */
static wifi_iface *wifi_iface_at(size_t i, uint8_t guid_byte, uint32_t state)
{
    wifi_iface *w = &fake.wifi.ifaces[i];
    memset(w, 0, sizeof *w);
    memset(w->guid, guid_byte, sizeof w->guid);
    w->state = state;
    w->radio.ok = true;
    w->radio.phys = 6;
    w->radio.software = w->radio.hardware = WIFI_RADIO_ON;
    if (state == WIFI_STATE_CONNECTED) {
        w->rt.ok = true;
        w->rt.phy_type = 10;
        w->rt.link_quality = 88;
        w->rt.link_count = w->rt.links_reported = 1;
        w->rt.links[0].frequency = 6135;
        w->rt.links[0].bandwidth = 0;
        w->rt.links[0].rssi = -49;
        w->rssi_ok = true;
        w->rssi = -50;
        w->channel_ok = true;
        w->channel = 37;
    } else {
        w->rt.error = w->rssi_error = w->channel_error = 5023;
    }
    if (fake.wifi.count <= i) fake.wifi.count = i + 1;
    return w;
}

static void test_utilization_unequal(void)
{
    run x;
    fake_reset();
    /* receive 600 Mbit/s, send 100 Mbit/s; 15 MB received (60 Mbit/s = 10 %) and 5 MB sent
     * (20 Mbit/s = 20 %) over 2 s: 20 %. One speed for both would give 10 % or 3.3 %. */
    add(0, "Wi-Fi", 71u, 0x11, 1u, 600000000u, 100000000u, 15000000u, 5000000u);
    lists(1);
    (void)wifi_iface_at(0, 0x11, WIFI_STATE_CONNECTED);
    start(&x);
    CHECK(near(num(get(row(&x, 0), "rx_bytes_per_s")), 7500000.0) && near(num(get(row(&x, 0), "tx_bytes_per_s")), 2500000.0));
    CHECK(near(num(get(row(&x, 0), "utilization_pct")), 20.0));
    CHECK(num(get(row(&x, 0), "link_rx_bits_per_s")) == 600000000.0 && num(get(row(&x, 0), "link_tx_bits_per_s")) == 100000000.0);
    CHECK(get(row(&x, 0), "link_bits_per_s") == NULL); /* renamed */
    CHECK(str(get(row(&x, 0), "medium"), "wireless") && yyjson_mut_get_bool(get(row(&x, 0), "connected")));
    done(&x);

    /* receive the busier direction: 40 % against 10 % */
    fake_reset();
    add(0, "Ethernet", 6u, 0x22, 1u, 100000000u, 1000000000u, 10000000u, 25000000u);
    lists(1);
    start(&x);
    CHECK(near(num(get(row(&x, 0), "utilization_pct")), 40.0) && str(get(row(&x, 0), "medium"), "wired"));
    CHECK(is_null(get(row(&x, 0), "wifi")) && fake.wifi_calls == 0u); /* no wireless row: no Wi-Fi read */
    done(&x);

    {
        double p = -1.0;
        CHECK(netif_utilization(&r1[0], 0.0, 0.0, &p) && p == 0.0); /* connected, both speeds: known */
        p = -1.0;
        r1[0].tx_link_bps = 0;
        CHECK(!netif_utilization(&r1[0], 1.0, 1.0, &p) && p == -1.0); /* a speed unknown: null */
        r1[0].tx_link_bps = 1;
        r1[0].oper_status = 2;
        CHECK(!netif_utilization(&r1[0], 1.0, 1.0, &p)); /* not connected: null */
    }
}

static void test_not_connected(void)
{
    run x;
    fake_reset();
    /* Wi-Fi off: Windows still reports 480 Mbit/s (measured); Ethernet up */
    add(0, "Ethernet 3", 6u, 0x22, 1u, 100000000u, 100000000u, 0u, 0u);
    add(1, "Wi-Fi 2", 71u, 0x11, 2u, 480000000u, 480000000u, 0u, 0u);
    lists(2);
    wifi_iface_at(0, 0x11, WIFI_STATE_DISCONNECTED)->radio.software = WIFI_RADIO_OFF;
    start(&x);
    CHECK(!yyjson_mut_get_bool(get(row(&x, 1), "connected")));
    CHECK(is_null(get(row(&x, 1), "link_rx_bits_per_s")) && is_null(get(row(&x, 1), "link_tx_bits_per_s")));
    CHECK(is_null(get(row(&x, 1), "utilization_pct")));
    CHECK(str(get(get(row(&x, 1), "wifi"), "state"), "radio_off"));
    CHECK(str(get(get(row(&x, 1), "wifi"), "software_radio"), "off") && str(get(get(row(&x, 1), "wifi"), "hardware_radio"), "on"));
    CHECK(is_null(get(get(row(&x, 1), "wifi"), "rssi_dbm")) && is_null(get(get(row(&x, 1), "wifi"), "channel")));
    CHECK(is_null(get(row(&x, 0), "wifi")) && num(get(row(&x, 0), "link_rx_bits_per_s")) == 100000000.0);
    CHECK(degraded_count(&x) == 0u); /* not connected is normal */
    done(&x);

    fake_reset(); /* on but disconnected */
    add(0, "Wi-Fi 2", 71u, 0x11, 2u, 480000000u, 480000000u, 0u, 0u);
    lists(1);
    (void)wifi_iface_at(0, 0x11, WIFI_STATE_DISCONNECTED);
    start(&x);
    CHECK(str(get(get(row(&x, 0), "wifi"), "state"), "disconnected") && degraded_count(&x) == 0u);
    CHECK(str(get(get(row(&x, 0), "wifi"), "software_radio"), "on"));
    done(&x);
}

static void test_connected(void)
{
    run x;
    yyjson_mut_val *w;
    fake_reset();
    add(0, "Wi-Fi 2", 71u, 0x11, 1u, 576000000u, 480000000u, 0u, 0u);
    lists(1);
    (void)wifi_iface_at(0, 0x11, WIFI_STATE_CONNECTED);
    start(&x);
    w = get(row(&x, 0), "wifi");
    CHECK(str(get(w, "state"), "connected") && num(get(w, "signal_quality_pct")) == 88.0);
    CHECK(num(get(w, "rssi_dbm")) == -49.0 && str(get(w, "standard"), "802.11ax") && str(get(w, "band"), "6 GHz"));
    CHECK(num(get(w, "channel")) == 37.0 && num(get(w, "frequency_mhz")) == 6135.0);
    CHECK(is_null(get(w, "channel_width_mhz"))); /* the AX211 gives 0 */
    CHECK(get(w, "ssid") == NULL && get(w, "bssid") == NULL && yyjson_mut_obj_size(w) == 10u);
    CHECK(degraded_count(&x) == 0u && fake.wifi_calls == 1u);
    done(&x);

    fake_reset(); /* a radio type we do not map: standard null, nothing degraded */
    add(0, "Wi-Fi", 71u, 0x11, 1u, 1u, 1u, 0u, 0u);
    lists(1);
    wifi_iface_at(0, 0x11, WIFI_STATE_CONNECTED)->rt.phy_type = 9u;
    start(&x);
    CHECK(is_null(get(get(row(&x, 0), "wifi"), "standard")) && degraded_count(&x) == 0u);
    done(&x);
}

static void test_refused(void)
{
    run x;
    yyjson_mut_val *w;
    const char *why;

    fake_reset(); /* realtime refused while connected: the older queries and a reason */
    add(0, "Wi-Fi", 71u, 0x11, 1u, 1u, 1u, 0u, 0u);
    lists(1);
    {
        wifi_iface *wi = wifi_iface_at(0, 0x11, WIFI_STATE_CONNECTED);
        memset(&wi->rt, 0, sizeof wi->rt);
        wi->rt.error = 5u;
    }
    start(&x);
    w = get(row(&x, 0), "wifi");
    CHECK(num(get(w, "rssi_dbm")) == -50.0 && num(get(w, "channel")) == 37.0);
    CHECK(is_null(get(w, "signal_quality_pct")) && is_null(get(w, "standard")) && is_null(get(w, "band")));
    why = degraded_for(&x, "interfaces.wifi");
    CHECK(why != NULL && strstr(why, "access denied") != NULL && strstr(why, "(Win32 error 5)") != NULL);
    done(&x);

    fake_reset(); /* radio_state refused: plain state, switches null, a reason for both */
    add(0, "Wi-Fi", 71u, 0x11, 2u, 1u, 1u, 0u, 0u);
    lists(1);
    {
        wifi_iface *wi = wifi_iface_at(0, 0x11, WIFI_STATE_DISCONNECTED);
        memset(&wi->radio, 0, sizeof wi->radio);
        wi->radio.error = 1062u;
    }
    start(&x);
    w = get(row(&x, 0), "wifi");
    CHECK(str(get(w, "state"), "disconnected") && is_null(get(w, "software_radio")) && is_null(get(w, "hardware_radio")));
    why = degraded_for(&x, "interfaces.wifi.software_radio");
    CHECK(why != NULL && strcmp(why, "radio switches not read (Win32 error 1062); the adapter may be off") == 0);
    CHECK(degraded_for(&x, "interfaces.wifi.hardware_radio") == why || (degraded_for(&x, "interfaces.wifi.hardware_radio") != NULL &&
          strcmp(degraded_for(&x, "interfaces.wifi.hardware_radio"), why) == 0));
    CHECK(degraded_count(&x) == 1u); /* one entry, two fields */
    done(&x);

    fake_reset(); /* the WLAN service stopped: wifi null with the reason */
    add(0, "Wi-Fi", 71u, 0x11, 2u, 1u, 1u, 0u, 0u);
    lists(1);
    fake.wifi.open_error = 1062u;
    start(&x);
    CHECK(is_null(get(row(&x, 0), "wifi")));
    why = degraded_for(&x, "interfaces.wifi");
    CHECK(why != NULL && strstr(why, "could not be opened (Win32 error 1062)") != NULL);
    done(&x);

    fake_reset(); /* wlanapi.dll absent (a server without Wireless LAN) */
    add(0, "Wi-Fi", 71u, 0x11, 2u, 1u, 1u, 0u, 0u);
    lists(1);
    fake.wifi.dll_loaded = false;
    fake.wifi.load_error = 126u;
    start(&x);
    why = degraded_for(&x, "interfaces.wifi");
    CHECK(is_null(get(row(&x, 0), "wifi")) && why != NULL && strstr(why, "(Win32 error 126)") != NULL);
    done(&x);

    fake_reset(); /* listed by GetIfTable2 but not by the WLAN service */
    add(0, "Wi-Fi", 71u, 0x11, 1u, 1u, 1u, 0u, 0u);
    lists(1);
    (void)wifi_iface_at(0, 0x99, WIFI_STATE_CONNECTED);
    start(&x);
    why = degraded_for(&x, "interfaces.wifi");
    CHECK(is_null(get(row(&x, 0), "wifi")) && why != NULL && strstr(why, "does not list this adapter") != NULL);
    done(&x);
}

int main(void)
{
    test_utilization_unequal();
    test_not_connected();
    test_connected();
    test_refused();
    return CHECK_DONE();
}
