/*
 * test_wifi.c - the pure parts of core/wifi.h (Phase 9, item 2): the allowed queries (never
 * current_connection), the bounds of the realtime answer, the band, and what a row says when
 * Wi-Fi is not connected (nulls and a state, no degraded entry) or the realtime query is
 * missing or refused (the older queries, with a reason).
 */
#include <string.h>

#include "core/netif.h"
#include "core/wifi.h"
#include "support/check.h"

static void put32(unsigned char *p, uint32_t v)
{
    memcpy(p, &v, sizeof v);
}

static void test_allowed(void)
{
    CHECK(!wifi_opcode_allowed(WIFI_OPCODE_CURRENT_CONNECTION));
    CHECK(wifi_opcode_allowed(WIFI_OPCODE_REALTIME_QUALITY));
    CHECK(wifi_opcode_allowed(WIFI_OPCODE_RSSI));
    CHECK(wifi_opcode_allowed(WIFI_OPCODE_CHANNEL_NUMBER));
    CHECK(wifi_opcode_allowed(WIFI_OPCODE_RADIO_STATE)); /* owner's R1 */
    CHECK(!wifi_opcode_allowed(3u));          /* media_streaming_mode, beside it */
    CHECK(!wifi_opcode_allowed(5u));          /* bss_type */
    CHECK(!wifi_opcode_allowed(0u));
    CHECK(!wifi_opcode_allowed(6u));          /* interface_state: not needed, enum gives it */
    CHECK(!wifi_opcode_allowed(0x10000101u)); /* statistics */
}

/* A realtime answer with `links` links, `room` of them actually present. */
static size_t make_rt(unsigned char *buf, uint32_t links, uint32_t room)
{
    uint32_t i;
    memset(buf, 0, WIFI_RT_HEADER_BYTES + 4 * WIFI_RT_LINK_BYTES);
    put32(buf, 9u);        /* PHY type */
    put32(buf + 4, 87u);   /* link quality */
    put32(buf + 8, 1200000u);
    put32(buf + 12, 960000u);
    put32(buf + 16, links > 1 ? 1u : 0u);
    put32(buf + 20, links);
    for (i = 0; i < room; i++) {
        unsigned char *l = buf + WIFI_RT_HEADER_BYTES + i * WIFI_RT_LINK_BYTES;
        l[0] = (unsigned char)i;
        put32(l + 4, i == 0 ? 5180u : 6115u);
        put32(l + 8, 80u);
        put32(l + 12, (uint32_t)(int32_t)(-50 - (int32_t)i));
    }
    return WIFI_RT_HEADER_BYTES + room * WIFI_RT_LINK_BYTES;
}

static void test_parse(void)
{
    unsigned char buf[WIFI_RT_HEADER_BYTES + 4 * WIFI_RT_LINK_BYTES];
    wifi_quality q;
    size_t n = make_rt(buf, 1, 1);

    wifi_parse_realtime(buf, n, &q);
    CHECK(q.ok && !q.malformed && q.link_count == 1);
    CHECK(q.phy_type == 9u && q.link_quality == 87u && q.rx_rate == 1200000u && q.tx_rate == 960000u && !q.mlo);
    CHECK(q.links[0].frequency == 5180u && q.links[0].bandwidth == 80u && q.links[0].rssi == -50);

    n = make_rt(buf, 2, 2); /* MLO, two links */
    wifi_parse_realtime(buf, n, &q);
    CHECK(q.ok && q.mlo && q.link_count == 2 && q.links[1].rssi == -51 && q.links[1].frequency == 6115u);

    n = make_rt(buf, 3, 1); /* claims three, holds one: only one read */
    wifi_parse_realtime(buf, n, &q);
    CHECK(q.ok && q.malformed && q.link_count == 1 && q.links_reported == 3u);

    n = make_rt(buf, 1, 1); /* one byte short of the link */
    wifi_parse_realtime(buf, n - 1, &q);
    CHECK(q.ok && q.malformed && q.link_count == 0);

    wifi_parse_realtime(buf, WIFI_RT_HEADER_BYTES - 1, &q); /* shorter than the header */
    CHECK(!q.ok && q.malformed);
    wifi_parse_realtime(NULL, 0, &q);
    CHECK(!q.ok && !q.malformed);

    put32(buf + 20, 0xFFFFFFFFu); /* an absurd count: bounded by WIFI_MAX_LINKS and the size */
    wifi_parse_realtime(buf, WIFI_RT_HEADER_BYTES + WIFI_RT_LINK_BYTES, &q);
    CHECK(q.ok && q.malformed && q.link_count == 1);
}

static void test_band(void)
{
    CHECK(strcmp(wifi_band(2412u), "2.4 GHz") == 0);
    CHECK(strcmp(wifi_band(5180u), "5 GHz") == 0);
    CHECK(strcmp(wifi_band(5955u), "6 GHz") == 0);
    CHECK(strcmp(wifi_band(5180000u), "5 GHz") == 0); /* the same in kHz */
    CHECK(wifi_band(0u) == NULL);
    CHECK(wifi_band(60480u) == NULL); /* 60 GHz: not one of the three */
}

static void test_not_connected(void)
{
    static const uint32_t states[] = {WIFI_STATE_DISCONNECTED, WIFI_STATE_NOT_READY, 5u, 99u};
    wifi_iface w;
    wifi_summary s;
    size_t i;
    for (i = 0; i < sizeof states / sizeof states[0]; i++) {
        memset(&w, 0, sizeof w);
        w.state = states[i];
        w.rt.error = 0x80342002u; /* whatever the queries said */
        w.rssi_ok = true;         /* even a stale answer is not reported */
        w.rssi = -40;
        w.channel_ok = true;
        w.channel = 36;
        wifi_summarize(&w, &s);
        CHECK(!s.connected && s.degraded == NULL);
        CHECK(!s.has_quality && !s.has_phy && !s.has_rates && !s.has_rssi && !s.has_frequency && !s.has_bandwidth &&
              !s.has_channel && !s.has_band && s.band == NULL && s.rssi_from == NULL);
    }
    w.state = WIFI_STATE_DISCONNECTED;
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "disconnected") == 0);
    w.state = 99u;
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "unknown") == 0);
}

static void test_connected(void)
{
    unsigned char buf[WIFI_RT_HEADER_BYTES + 4 * WIFI_RT_LINK_BYTES];
    wifi_iface w;
    wifi_summary s;

    memset(&w, 0, sizeof w);
    w.state = WIFI_STATE_CONNECTED;
    wifi_parse_realtime(buf, make_rt(buf, 1, 1), &w.rt);
    w.channel_ok = true;
    w.channel = 36;
    w.rssi_ok = true;
    w.rssi = -70; /* not used: realtime answered */
    wifi_summarize(&w, &s);
    CHECK(s.connected && s.degraded == NULL && strcmp(s.state, "connected") == 0);
    CHECK(s.has_rssi && s.rssi == -50 && strcmp(s.rssi_from, "realtime") == 0);
    CHECK(s.has_quality && s.link_quality == 87u && s.has_band && strcmp(s.band, "5 GHz") == 0);
    CHECK(s.has_channel && s.channel == 36u);
    CHECK(s.has_bandwidth && s.bandwidth == 80u);

    /* bandwidth 0 (the AX211 on 26300): not known, so null, and no reason */
    {
        wifi_iface z = w;
        z.rt.links[0].bandwidth = 0u;
        wifi_summarize(&z, &s);
        CHECK(!s.has_bandwidth && s.degraded == NULL && s.has_frequency);
    }

    /* realtime refused: the older queries, and a reason */
    memset(&w.rt, 0, sizeof w.rt);
    w.rt.error = 5u;
    wifi_summarize(&w, &s);
    CHECK(s.connected && s.degraded != NULL && strstr(s.degraded, "access denied") != NULL && s.degraded_error == 5u);
    CHECK(s.has_rssi && s.rssi == -70 && strcmp(s.rssi_from, "rssi") == 0 && s.has_channel);
    CHECK(!s.has_quality && !s.has_rates && !s.has_band && !s.has_frequency);

    /* realtime missing on this build */
    w.rt.error = 87u;
    wifi_summarize(&w, &s);
    CHECK(s.degraded != NULL && strstr(s.degraded, "not supported") != NULL);

    /* both fallbacks fail too: nulls, still the one reason */
    w.rssi_ok = false;
    w.channel_ok = false;
    w.rt.error = 1234u;
    wifi_summarize(&w, &s);
    CHECK(s.degraded != NULL && !s.has_rssi && !s.has_channel && s.rssi_from == NULL);
}

/* A radio_state answer: `n` PHYs reported, `room` present, each with (software, hardware). */
static size_t make_radio(unsigned char *buf, uint32_t n, uint32_t room, const uint32_t (*sw_hw)[2])
{
    uint32_t i;
    put32(buf, n);
    for (i = 0; i < room; i++) {
        unsigned char *p = buf + WIFI_RADIO_HEADER_BYTES + i * WIFI_RADIO_PHY_BYTES;
        put32(p, i);
        put32(p + 4, sw_hw[i][0]);
        put32(p + 8, sw_hw[i][1]);
    }
    return WIFI_RADIO_HEADER_BYTES + room * WIFI_RADIO_PHY_BYTES;
}

static void test_radio(void)
{
    unsigned char buf[WIFI_RADIO_HEADER_BYTES + 4 * WIFI_RADIO_PHY_BYTES];
    static const uint32_t all_on[3][2] = {{1, 1}, {1, 1}, {1, 1}};
    static const uint32_t sw_off[3][2] = {{2, 1}, {2, 1}, {2, 1}};
    static const uint32_t hw_off[3][2] = {{1, 2}, {1, 2}, {1, 2}};
    static const uint32_t mixed[3][2] = {{2, 1}, {1, 1}, {0, 1}};
    static const uint32_t unk[3][2] = {{0, 2}, {2, 2}, {2, 2}};
    static const uint32_t sw_unknown[1][2] = {{0, 1}};
    static const uint32_t sw_unknown_hw_off[1][2] = {{0, 2}};
    wifi_radio r;
    wifi_iface w;
    wifi_summary s;

    wifi_parse_radio(buf, make_radio(buf, 3, 3, all_on), &r);
    CHECK(r.ok && !r.malformed && r.phys == 3u && r.software == WIFI_RADIO_ON && r.hardware == WIFI_RADIO_ON);
    wifi_parse_radio(buf, make_radio(buf, 3, 3, sw_off), &r);
    CHECK(r.ok && r.software == WIFI_RADIO_OFF && r.hardware == WIFI_RADIO_ON);
    wifi_parse_radio(buf, make_radio(buf, 3, 3, hw_off), &r);
    CHECK(r.ok && r.software == WIFI_RADIO_ON && r.hardware == WIFI_RADIO_OFF);
    wifi_parse_radio(buf, make_radio(buf, 3, 3, mixed), &r);   /* one PHY on: on */
    CHECK(r.software == WIFI_RADIO_ON);
    wifi_parse_radio(buf, make_radio(buf, 3, 3, unk), &r);     /* an unknown among offs: unknown */
    CHECK(r.software == WIFI_RADIO_UNKNOWN && r.hardware == WIFI_RADIO_OFF);
    wifi_parse_radio(buf, make_radio(buf, 3, 1, sw_off), &r);  /* claims three, holds one */
    CHECK(r.ok && r.malformed && r.phys == 1u && r.software == WIFI_RADIO_OFF);
    wifi_parse_radio(buf, make_radio(buf, 0, 0, sw_off), &r);  /* no PHY: unknown */
    CHECK(r.ok && r.phys == 0u && r.software == WIFI_RADIO_UNKNOWN);
    wifi_parse_radio(buf, 3, &r);
    CHECK(!r.ok && r.malformed);
    put32(buf, 0xFFFFFFFFu);
    wifi_parse_radio(buf, WIFI_RADIO_HEADER_BYTES + WIFI_RADIO_PHY_BYTES, &r);
    CHECK(r.ok && r.malformed && r.phys == 1u);

    /* the row: off is told from disconnected, both switches shown, no degraded entry */
    memset(&w, 0, sizeof w);
    w.state = WIFI_STATE_DISCONNECTED;
    wifi_parse_radio(buf, make_radio(buf, 1, 1, sw_off), &w.radio);
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "radio_off") == 0 && strcmp(s.software_radio, "off") == 0 &&
          strcmp(s.hardware_radio, "on") == 0 && s.degraded == NULL && !s.has_rssi);
    wifi_parse_radio(buf, make_radio(buf, 1, 1, hw_off), &w.radio);
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "radio_off") == 0 && strcmp(s.hardware_radio, "off") == 0);
    wifi_parse_radio(buf, make_radio(buf, 1, 1, all_on), &w.radio);
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "disconnected") == 0 && strcmp(s.software_radio, "on") == 0);
    CHECK(!s.radio_degraded);

    /* radio_state refused (owner, 2026-12-04): plain state, switches null, and a degraded
     * entry naming the error - something we could not see */
    {
        char reason[160];
        memset(&w.radio, 0, sizeof w.radio);
        w.radio.error = 5u;
        wifi_summarize(&w, &s);
        CHECK(strcmp(s.state, "disconnected") == 0 && s.software_radio == NULL && s.hardware_radio == NULL);
        CHECK(s.radio_degraded && s.radio_error == 5u && !s.radio_partial && s.degraded == NULL);
        wifi_radio_reason(&s, reason, sizeof reason);
        CHECK(strcmp(reason, "radio switches not read (Win32 error 5); the adapter may be off") == 0);

        w.radio.error = 0u; /* answered too short to read */
        wifi_parse_radio(buf, 3, &w.radio);
        wifi_summarize(&w, &s);
        wifi_radio_reason(&s, reason, sizeof reason);
        CHECK(s.radio_degraded && strstr(reason, "too short") != NULL);

        w.state = WIFI_STATE_CONNECTED; /* refused while connected: still degraded */
        memset(&w.radio, 0, sizeof w.radio);
        w.radio.error = 1167u;
        wifi_summarize(&w, &s);
        CHECK(s.connected && s.radio_degraded && s.software_radio == NULL);

        w.state = WIFI_STATE_DISCONNECTED; /* cut short: what was read is shown, and said */
        wifi_parse_radio(buf, make_radio(buf, 3, 1, sw_off), &w.radio);
        wifi_summarize(&w, &s);
        wifi_radio_reason(&s, reason, sizeof reason);
        CHECK(strcmp(s.state, "radio_off") == 0 && s.radio_degraded && s.radio_partial && strstr(reason, "in part") != NULL);
    }

    /* a switch that reads unknown: Windows answered, so no degraded entry; not radio_off
     * unless the other switch is off */
    wifi_parse_radio(buf, make_radio(buf, 1, 1, sw_unknown), &w.radio);
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "disconnected") == 0 && strcmp(s.software_radio, "unknown") == 0 &&
          strcmp(s.hardware_radio, "on") == 0 && !s.radio_degraded);
    wifi_parse_radio(buf, make_radio(buf, 1, 1, sw_unknown_hw_off), &w.radio);
    wifi_summarize(&w, &s);
    CHECK(strcmp(s.state, "radio_off") == 0 && strcmp(s.software_radio, "unknown") == 0 &&
          strcmp(s.hardware_radio, "off") == 0 && !s.radio_degraded);
}

static void test_medium(void)
{
    CHECK(strcmp(netif_medium(6u), "wired") == 0);
    CHECK(strcmp(netif_medium(71u), "wireless") == 0);
    CHECK(strcmp(netif_medium(24u), "other") == 0);
}

int main(void)
{
    test_allowed();
    test_parse();
    test_band();
    test_not_connected();
    test_connected();
    test_radio();
    test_medium();
    return CHECK_DONE();
}
