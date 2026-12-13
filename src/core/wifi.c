/*
 * wifi.c - the pure parts of wifi.h: which queries may be made, and reading the
 * realtime_connection_quality answer within its bounds. test_wifi covers both.
 */
#include "core/wifi.h"

#include <stdio.h>
#include <string.h>

bool wifi_opcode_allowed(uint32_t opcode)
{
    return opcode == WIFI_OPCODE_RADIO_STATE || opcode == WIFI_OPCODE_REALTIME_QUALITY || opcode == WIFI_OPCODE_RSSI ||
           opcode == WIFI_OPCODE_CHANNEL_NUMBER;
}

static uint32_t u32_at(const unsigned char *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof v); /* memcpy: the answer need not be aligned for us */
    return v;
}

void wifi_parse_realtime(const unsigned char *buf, size_t size, wifi_quality *out)
{
    size_t i, room;
    out->ok = false;
    out->malformed = false;
    out->link_count = 0;
    if (buf == NULL || size < WIFI_RT_HEADER_BYTES) {
        out->malformed = buf != NULL;
        return;
    }
    out->phy_type = u32_at(buf);
    out->link_quality = u32_at(buf + 4);
    out->rx_rate = u32_at(buf + 8);
    out->tx_rate = u32_at(buf + 12);
    out->mlo = u32_at(buf + 16) != 0u;
    out->links_reported = u32_at(buf + 20);
    room = (size - WIFI_RT_HEADER_BYTES) / WIFI_RT_LINK_BYTES; /* whole links in the answer */
    for (i = 0; i < out->links_reported && i < WIFI_MAX_LINKS; i++) {
        const unsigned char *l = buf + WIFI_RT_HEADER_BYTES + i * WIFI_RT_LINK_BYTES;
        if (i >= room) {
            out->malformed = true; /* it claims more links than it holds: the rest is not read */
            break;
        }
        out->links[i].frequency = u32_at(l + 4);
        out->links[i].bandwidth = u32_at(l + 8);
        out->links[i].rssi = (int32_t)u32_at(l + 12);
        out->link_count++;
    }
    out->ok = true;
}

/* Sum one switch over the PHYs: on if any is on, off if all are off. */
static uint32_t sum_switch(uint32_t acc, uint32_t v, bool first)
{
    if (v == WIFI_RADIO_ON || acc == WIFI_RADIO_ON) return WIFI_RADIO_ON;
    if (first) return v == WIFI_RADIO_OFF ? WIFI_RADIO_OFF : WIFI_RADIO_UNKNOWN;
    return acc == WIFI_RADIO_OFF && v == WIFI_RADIO_OFF ? WIFI_RADIO_OFF : WIFI_RADIO_UNKNOWN;
}

void wifi_parse_radio(const unsigned char *buf, size_t size, wifi_radio *out)
{
    uint32_t reported, i, room;
    out->ok = false;
    out->malformed = false;
    out->phys = 0;
    out->software = out->hardware = WIFI_RADIO_UNKNOWN;
    if (buf == NULL || size < WIFI_RADIO_HEADER_BYTES) {
        out->malformed = buf != NULL;
        return;
    }
    reported = u32_at(buf);
    room = (uint32_t)((size - WIFI_RADIO_HEADER_BYTES) / WIFI_RADIO_PHY_BYTES);
    for (i = 0; i < reported && i < WIFI_RADIO_MAX_PHYS; i++) {
        const unsigned char *p = buf + WIFI_RADIO_HEADER_BYTES + (size_t)i * WIFI_RADIO_PHY_BYTES;
        if (i >= room) {
            out->malformed = true;
            break;
        }
        out->software = sum_switch(out->software, u32_at(p + 4), i == 0);
        out->hardware = sum_switch(out->hardware, u32_at(p + 8), i == 0);
        out->phys++;
    }
    out->ok = true;
}

const char *wifi_radio_name(uint32_t state)
{
    return state == WIFI_RADIO_ON ? "on" : state == WIFI_RADIO_OFF ? "off" : "unknown";
}

const char *wifi_state_name(uint32_t state)
{
    static const char *const names[] = {"not_ready", "connected", "ad_hoc_network_formed", "disconnecting",
                                        "disconnected", "associating", "discovering", "authenticating"};
    return state < sizeof names / sizeof names[0] ? names[state] : NULL;
}

const char *wifi_band(uint32_t frequency)
{
    uint32_t mhz = frequency > 1000000u ? frequency / 1000u : frequency;
    if (mhz >= 2400u && mhz <= 2500u) return "2.4 GHz";
    if (mhz >= 5150u && mhz < 5925u) return "5 GHz";
    if (mhz >= 5925u && mhz <= 7125u) return "6 GHz";
    return NULL;
}

/* Win32 errors met here (winerror.h). */
#define WIFI_E_ACCESS_DENIED 5u
#define WIFI_E_INVALID_PARAMETER 87u
#define WIFI_E_NOT_SUPPORTED 50u

void wifi_summarize(const wifi_iface *w, wifi_summary *out)
{
    const char *name = wifi_state_name(w->state);
    memset(out, 0, sizeof *out);
    out->state = name != NULL ? name : "unknown";
    out->connected = w->state == WIFI_STATE_CONNECTED;
    if (!w->radio.ok || w->radio.malformed) {
        out->radio_degraded = true;
        out->radio_error = w->radio.error;
        out->radio_partial = w->radio.ok;
    }
    if (w->radio.ok) {
        out->software_radio = wifi_radio_name(w->radio.software);
        out->hardware_radio = wifi_radio_name(w->radio.hardware);
        if (!out->connected && (w->radio.software == WIFI_RADIO_OFF || w->radio.hardware == WIFI_RADIO_OFF)) {
            out->state = "radio_off";
        }
    }
    if (!out->connected) {
        return; /* nulls and a state: a normal condition, not a degraded one */
    }
    if (w->channel_ok) {
        out->has_channel = true;
        out->channel = w->channel;
    }
    if (w->rt.ok && w->rt.link_count > 0) {
        out->has_quality = out->has_phy = out->has_rates = true;
        out->link_quality = w->rt.link_quality;
        out->phy_type = w->rt.phy_type;
        out->rx_rate = w->rt.rx_rate;
        out->tx_rate = w->rt.tx_rate;
        out->has_rssi = out->has_frequency = true;
        out->rssi = w->rt.links[0].rssi; /* the first link; MLO's others are in the dump */
        out->rssi_from = "realtime";
        out->frequency = w->rt.links[0].frequency;
        out->bandwidth = w->rt.links[0].bandwidth;
        out->has_bandwidth = out->bandwidth != 0u; /* the AX211 on 26300 gives 0: not known, not "0 MHz" */
        out->band = wifi_band(out->frequency);
        out->has_band = out->band != NULL;
        if (w->rt.malformed) {
            out->degraded = "realtime_connection_quality answered with fewer links than it reported";
        }
        return;
    }
    if (w->rssi_ok) {
        out->has_rssi = true;
        out->rssi = w->rssi;
        out->rssi_from = "rssi";
    }
    out->degraded_error = w->rt.error;
    if (w->rt.error == WIFI_E_ACCESS_DENIED) {
        out->degraded = "realtime_connection_quality refused (access denied); signal and channel from the older queries";
    } else if (w->rt.error == WIFI_E_INVALID_PARAMETER || w->rt.error == WIFI_E_NOT_SUPPORTED) {
        out->degraded = "realtime_connection_quality not supported on this Windows build; signal and channel from the older queries";
    } else if (w->rt.error == 0u) {
        out->degraded = "realtime_connection_quality answered without a link; signal and channel from the older queries";
    } else {
        out->degraded = "realtime_connection_quality failed; signal and channel from the older queries";
    }
}

void wifi_radio_reason(const wifi_summary *s, char *buf, size_t cap)
{
    if (cap == 0) return;
    if (!s->radio_degraded) {
        buf[0] = '\0';
    } else if (s->radio_partial) {
        (void)snprintf(buf, cap, "%s", "radio switches read in part: the answer listed more radio types than it held");
    } else if (s->radio_error != 0u) {
        (void)snprintf(buf, cap, "radio switches not read (Win32 error %u); the adapter may be off", (unsigned)s->radio_error);
    } else {
        (void)snprintf(buf, cap, "%s", "radio switches not read (the answer was too short); the adapter may be off");
    }
}

const char *wifi_standard(uint32_t phy_type)
{
    switch (phy_type) {
    case 4u: return "802.11a";   /* dot11_phy_type_ofdm */
    case 5u: return "802.11b";   /* hrdsss */
    case 6u: return "802.11g";   /* erp */
    case 7u: return "802.11n";   /* ht */
    case 8u: return "802.11ac";  /* vht */
    case 10u: return "802.11ax"; /* he: measured on the AX211, 2026-12-04 */
    case 11u: return "802.11be"; /* eht */
    default: return NULL;        /* 9 (dmg, 60 GHz) and anything newer: not recognised */
    }
}
