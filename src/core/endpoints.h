/*
 * endpoints.h - TCP and UDP endpoints by owning process (GetExtendedTcpTable /
 * GetExtendedUdpTable, *_TABLE_OWNER_PID, IPv4 and IPv6). endpoints_win.c reads;
 * endpoints.c (pure, tested) classifies addresses and counts.
 *
 * Addresses are who the PC talks to: by default only their *scope* leaves the server
 * (DESIGN.md section 7, decided 2026-11-27); ep_format_address is for the opt-in. The server
 * never resolves an address to a name. Sources: COLLECTOR_NOTES section 12.
 */
#ifndef WP_CORE_ENDPOINTS_H
#define WP_CORE_ENDPOINTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

enum { EP_TCP = 0, EP_UDP = 1 };

/* MIB_TCP_STATE values (tcpmib.h, documented 1-12); UDP rows have state 0. */
#define EP_TCP_LISTEN 2u
#define EP_TCP_ESTABLISHED 5u
#define EP_TCP_TIME_WAIT 11u

typedef enum ep_scope {
    EP_SCOPE_UNSPECIFIED, /* 0.0.0.0, :: (a listener on every interface; no remote) */
    EP_SCOPE_LOOPBACK,    /* 127/8, ::1: this PC talking to itself */
    EP_SCOPE_PRIVATE,     /* 10/8, 172.16/12, 192.168/16, 100.64/10, fc00::/7: the LAN */
    EP_SCOPE_LINK_LOCAL,  /* 169.254/16, fe80::/10 */
    EP_SCOPE_MULTICAST,   /* 224/4, 255.255.255.255, ff00::/8 */
    EP_SCOPE_PUBLIC,      /* everything else: the internet */
    EP_SCOPE_COUNT
} ep_scope;

extern const char *const ep_scope_names[EP_SCOPE_COUNT];

typedef struct ep_row {
    uint8_t proto;            /* EP_TCP or EP_UDP */
    uint8_t family;           /* 4 or 6 */
    uint8_t state;            /* MIB_TCP_STATE (1-12) for TCP; 0 for UDP */
    uint8_t local[16];        /* address bytes in network order; IPv4 uses the first 4 */
    uint8_t remote[16];       /* TCP only; meaningless for a listener */
    uint16_t local_port;      /* host order */
    uint16_t remote_port;
    uint32_t pid;
} ep_row;

typedef struct ep_list {
    ep_row *rows;
    size_t count;
    uint32_t errors[4];       /* Win32 error per table (TCP4, TCP6, UDP4, UDP6); 0 = read */
    uint64_t read_us[4];      /* steady-clock microseconds per table */
} ep_list;

/* Read all four tables (endpoints_win.c). A table that fails is left out with its error;
 * only out-of-memory fails the whole call. */
wp_status ep_read(arena *a, ep_list *out);

/* Pure (endpoints.c). */

/* The scope of an address (IPv4-mapped IPv6 addresses are judged as IPv4). */
ep_scope ep_address_scope(uint8_t family, const uint8_t *addr);

/* The name of a TCP state ("ESTABLISHED", "LISTEN", ...), "code N" written by the caller
 * for anything else (NULL). */
const char *ep_tcp_state_name(uint8_t state);

/* "192.168.1.5:443" or "[fe80::1]:443" into buf; for the include_addresses opt-in only. */
void ep_format_address(char *buf, size_t cap, uint8_t family, const uint8_t *addr, uint16_t port);

#endif
