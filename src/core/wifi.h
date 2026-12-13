/*
 * wifi.h - Wi-Fi link facts without location (Phase 9, item 2; owner's L1 and L2,
 * 2026-12-04; wifi_win.c, wifi.c). wlanapi.dll is loaded at run time from System32 only (D19);
 * its types are declared here from the SDK's wlanapi.h (10.0.26100.0, read 2026-12-04, not
 * copied into the repository) with their sizes checked.
 *
 * Four queries only, each allowed by wifi_opcode_allowed (owner's L1, and R1 for radio_state):
 *  - radio_state: the software and hardware radio switches, so "off" is told from "disconnected";
 *  - realtime_connection_quality (pre-release on Learn): link quality, PHY type, rates, and per
 *    link the centre frequency, bandwidth and RSSI;
 *  - rssi and channel_number: the fallback.
 * NEVER wlan_intf_opcode_current_connection (7): it is the call Windows gates behind location
 * consent, may make Windows prompt for location, and carries the network name and the access
 * point's address. wifi_opcode_allowed refuses it, and every query goes through that check.
 * Neither the network name nor the access point address is ever read, so neither can reach an
 * answer, a log or a dump.
 */
#ifndef WP_CORE_WIFI_H
#define WP_CORE_WIFI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/status.h"

/* WLAN_INTF_OPCODE values (SDK wlanapi.h: the enum counts up from autoconf_start = 0; msm_start
 * = 0x10000100, then statistics, rssi). */
#define WIFI_OPCODE_RADIO_STATE 4u
#define WIFI_OPCODE_CURRENT_CONNECTION 7u       /* never called; named only to be refused */
#define WIFI_OPCODE_CHANNEL_NUMBER 8u
#define WIFI_OPCODE_REALTIME_QUALITY 19u
#define WIFI_OPCODE_RSSI 0x10000102u

/* The layouts (x64) of the parts read, from the SDK header; wifi_win.c checks the sizes. */
#define WIFI_RT_HEADER_BYTES 24u    /* PHY type, link quality, rx rate, tx rate, MLO, link count */
#define WIFI_RT_LINK_BYTES 272u     /* link id (1 + 3 padding), frequency, bandwidth, RSSI, rate set (4 + 126 x 2) */
#define WIFI_RADIO_HEADER_BYTES 4u  /* WLAN_RADIO_STATE: dwNumberOfPhys */
#define WIFI_RADIO_PHY_BYTES 12u    /* WLAN_PHY_RADIO_STATE: index, software state, hardware state */
#define WIFI_RADIO_MAX_PHYS 64u     /* WLAN_MAX_PHY_INDEX */

/* DOT11_RADIO_STATE */
#define WIFI_RADIO_UNKNOWN 0u
#define WIFI_RADIO_ON 1u
#define WIFI_RADIO_OFF 2u

#define WIFI_MAX_IFACES 4u
#define WIFI_MAX_LINKS 4u
#define WIFI_TEXT_MAX 129u

/* WLAN_INTERFACE_STATE */
#define WIFI_STATE_NOT_READY 0u
#define WIFI_STATE_CONNECTED 1u
#define WIFI_STATE_DISCONNECTED 4u

typedef struct wifi_link {
    uint32_t frequency;       /* ulChannelCenterFrequencyMhz: MHz (measured 2026-12-04: 6135 on 6 GHz channel 37) */
    uint32_t bandwidth;       /* ulBandwidth as given (no unit on the page) */
    int32_t rssi;             /* lRssi, dBm */
} wifi_link;

typedef struct wifi_quality {
    bool ok;                  /* the query answered and the answer was in bounds */
    uint32_t error;           /* WlanQueryInterface's result (Win32 error), 0 when it answered */
    bool malformed;           /* it answered, but shorter than its own link count says */
    uint32_t phy_type;        /* DOT11_PHY_TYPE, as a number */
    uint32_t link_quality;    /* 0-100 */
    uint32_t rx_rate, tx_rate; /* as given (association rates are kbit/s in the SDK header) */
    bool mlo;
    uint32_t links_reported;  /* ulNumLinks */
    size_t link_count;        /* links read, at most WIFI_MAX_LINKS */
    wifi_link links[WIFI_MAX_LINKS];
} wifi_quality;

/* The radio switches, summed over the adapter's PHYs: ON if any PHY's switch is on, OFF if
 * every PHY's is off, UNKNOWN otherwise or when no PHY was listed. */
typedef struct wifi_radio {
    bool ok;
    uint32_t error;
    bool malformed;           /* fewer PHYs in the answer than it reported */
    uint32_t phys;            /* PHYs read */
    uint32_t software;        /* DOT11_RADIO_STATE, summed as above */
    uint32_t hardware;
} wifi_radio;

typedef struct wifi_iface {
    uint8_t guid[16];         /* matches netif_row.guid */
    char description[WIFI_TEXT_MAX]; /* the adapter's name from its driver, cleaned (not a network name) */
    uint32_t state;           /* WLAN_INTERFACE_STATE */
    wifi_radio radio;         /* radio_state */
    uint64_t radio_us;
    wifi_quality rt;          /* realtime_connection_quality */
    uint64_t rt_us;
    bool rssi_ok;
    uint32_t rssi_error;
    int32_t rssi;             /* dBm, as given */
    uint64_t rssi_us;
    bool channel_ok;
    uint32_t channel_error;
    uint32_t channel;
    uint64_t channel_us;
} wifi_iface;

typedef struct wifi_list {
    char dll_path[1040];      /* <system directory>\wlanapi.dll (UTF-8) */
    bool dll_loaded;
    uint32_t load_error;      /* LoadLibraryExW's error, 0 when loaded */
    const char *missing;      /* the first function not found, or NULL */
    uint32_t open_error;      /* WlanOpenHandle's result */
    uint32_t negotiated_version;
    uint32_t enum_error;      /* WlanEnumInterfaces' result */
    size_t count;
    bool cut;                 /* more than WIFI_MAX_IFACES */
    wifi_iface ifaces[WIFI_MAX_IFACES];
} wifi_list;

/* Called just before each call into wlanapi.dll (the owner's condition for --dump link: a
 * location prompt can be tied to the call that caused it). `adapter` may be NULL. */
typedef void (*wifi_before_fn)(void *ctx, const char *call, const char *adapter);

/* Read every Wi-Fi interface and query each with the three allowed opcodes (wifi_win.c).
 * Never fails as a whole: every refusal is recorded. `before` may be NULL. */
wp_status wifi_read(wifi_list *out, wifi_before_fn before, void *ctx);

/* ---- pure (wifi.c) ---- */

/* False for every opcode but the three allowed: current_connection above all. */
bool wifi_opcode_allowed(uint32_t opcode);

/* Read a realtime_connection_quality answer of `size` bytes, bounds-checked. */
void wifi_parse_realtime(const unsigned char *buf, size_t size, wifi_quality *out);

/* Read a radio_state answer of `size` bytes, bounds-checked. */
void wifi_parse_radio(const unsigned char *buf, size_t size, wifi_radio *out);

/* The 802.11 standard of a DOT11_PHY_TYPE: 4 802.11a, 5 802.11b, 6 802.11g, 7 802.11n,
 * 8 802.11ac, 10 802.11ax, 11 802.11be; NULL ("not recognised") for any other value. */
const char *wifi_standard(uint32_t phy_type);

/* "on", "off", "unknown" for a DOT11_RADIO_STATE. */
const char *wifi_radio_name(uint32_t state);

/* "connected", "disconnected", ... for a WLAN_INTERFACE_STATE; NULL for an unknown value. */
const char *wifi_state_name(uint32_t state);

/* What a tool row says about one Wi-Fi interface (owner's conditions, 2026-12-04):
 *  - not connected (Wi-Fi off or disconnected, this PC's normal state): every value null,
 *    `state` says why ("radio_off" when either radio switch is off, owner's R1), and NO
 *    degraded[] entry;
 *  - the two switches are reported apart whenever radio_state answered, connected or not;
 *    when it was refused or failed, both are null, the plain state stays, and radio_degraded
 *    says so (owner, 2026-12-04: "not connected is normal" holds only for an adapter that
 *    answered; a refused query is something we could not see);
 *  - connected, realtime answered: its values; channel from channel_number;
 *  - connected, realtime missing or refused: rssi and channel from the older queries, and
 *    `degraded` names why. */
typedef struct wifi_summary {
    const char *state;        /* "radio_off", else wifi_state_name, else "unknown" */
    const char *software_radio; /* "on", "off", "unknown"; NULL when radio_state did not answer */
    const char *hardware_radio;
    bool connected;
    bool has_quality, has_phy, has_rates, has_rssi, has_frequency, has_bandwidth, has_channel, has_band;
    uint32_t link_quality, phy_type, rx_rate, tx_rate, frequency, bandwidth, channel;
    int32_t rssi;
    const char *band;         /* "2.4 GHz", "5 GHz", "6 GHz" from the frequency */
    const char *rssi_from;    /* "realtime" or "rssi" */
    const char *degraded;     /* a reason (static text), or NULL */
    uint32_t degraded_error;  /* the Win32 error behind it, 0 if none */
    bool radio_degraded;      /* radio_state refused, failed or cut short: wifi_radio_reason */
    uint32_t radio_error;
    bool radio_partial;       /* answered, but with fewer radio types than it listed */
} wifi_summary;

/* The degraded[] reason for radio_degraded, e.g. "radio switches not read (Win32 error 5);
 * the adapter may be off". Its fields: software_radio and hardware_radio. */
void wifi_radio_reason(const wifi_summary *s, char *buf, size_t cap);

void wifi_summarize(const wifi_iface *w, wifi_summary *out);

/* The band of a centre frequency. The pre-release page says kHz where the field's name says
 * MHz, so both are accepted (above 1,000,000 is read as kHz) until the measurement settles it
 * (COLLECTOR_NOTES 30). NULL outside the three bands. */
const char *wifi_band(uint32_t frequency);

#endif
