/*
 * netif.h - network interfaces and their byte counters (GetIfTable2), read twice for a
 * rate. netif_win.c reads; netif.c (pure, tested) matches the two reads and filters.
 * Sources: COLLECTOR_NOTES section 12.
 */
#ifndef WP_CORE_NETIF_H
#define WP_CORE_NETIF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define NETIF_TEXT_MAX 129u /* Alias and Description kept up to 128 bytes, cleaned */

typedef struct netif_row {
    uint64_t luid;             /* InterfaceLuid: stable while the interface exists */
    uint32_t index;            /* InterfaceIndex: "should not be considered persistent" */
    char alias[NETIF_TEXT_MAX];        /* "Ethernet", "Wi-Fi": what Windows' settings show */
    char description[NETIF_TEXT_MAX];  /* the adapter's name from its driver */
    uint32_t type;             /* IANA ifType: 6 Ethernet, 71 Wi-Fi, 24 loopback, ... */
    uint32_t oper_status;      /* IF_OPER_STATUS: 1 up */
    uint32_t media_state;      /* NET_IF_MEDIA_CONNECT_STATE: 1 connected */
    bool hardware;             /* InterfaceAndOperStatusFlags.HardwareInterface */
    bool filter;               /* .FilterInterface: a filter module's interface */
    bool connector;            /* .ConnectorPresent: a physical network adapter */
    uint64_t rx_link_bps, tx_link_bps; /* link speeds, bits per second */
    uint64_t in_octets, out_octets;    /* bytes received / sent without errors */
    uint8_t guid[16];          /* InterfaceGuid (Phase 9): matches a Wi-Fi interface (core/wifi.h) */
} netif_row;

typedef struct netif_list {
    netif_row *rows;
    size_t count;
    uint64_t steady_us;        /* when it was read (platform_steady_us), for the rate */
    uint32_t error;            /* GetIfTable2's error when it failed, else 0 */
} netif_list;

/* Read the table (netif_win.c). WP_ERR_IO with `error` set when Windows refuses. */
wp_status netif_read(arena *a, netif_list *out);

/* Pure (netif.c). */

/* A real network connection worth reporting: a hardware interface with a connector that
 * is not a filter module's (loopback, tunnels, virtual switches and their filter layers
 * are not). Whether it is up is reported separately. */
bool netif_is_physical(const netif_row *r);

/* "wired" (ifType 6, Ethernet), "wireless" (71, IEEE 802.11) or "other" (Phase 9). */
const char *netif_medium(uint32_t type);

/* The row in `l` with this LUID, or NULL. */
const netif_row *netif_find(const netif_list *l, uint64_t luid);

/* Bytes per second received and sent between two reads of the same interface. False when
 * the time did not advance or a counter went backwards (the interface was reset). */
bool netif_rate(const netif_row *before, const netif_row *after, uint64_t elapsed_us, double *rx_bps,
                double *tx_bps);

/* Up (IfOperStatusUp). Its link speeds mean something only then: Windows keeps the last
 * speed after a Wi-Fi link drops (COLLECTOR_NOTES 30), a bug in our answers since Phase 4. */
bool netif_connected(const netif_row *r);

/* utilization_pct (Phase 9, owner-approved): the larger of the receive rate over the receive
 * link speed and the send rate over the send link speed, in percent. `rx_Bps` and `tx_Bps`
 * are bytes per second. False (null) when the interface is not connected or either speed is 0. */
bool netif_utilization(const netif_row *r, double rx_Bps, double tx_Bps, double *pct);

#endif
