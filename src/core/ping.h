/*
 * ping.h - ICMP echo, measured before any tool is designed (Phase 11 item 1a, `--dump ping`,
 * build\p11-batch1.md; the engineering team's M3: the front-end only, never the service).
 *
 * This header is pure: types, the status names, the target-literal pre-check and the
 * statistics, all tested without Windows (test_ping). ping_win.c does the Windows calls behind
 * the ping_ops table, so the dump can be run against a fake in tests (test_dump_ping).
 *
 * Addresses: a ping_addr holds an address inside the process, to send to and to compare with.
 * Nothing that prints takes one: the dump's output names targets by role ("gateway",
 * "public") and interfaces by alias (owner's rule for item 1: no address is ever reported).
 *
 * C note: a function pointer, such as `wp_status (*parse_literal)(...)` below, is a variable
 * holding the address of a function. A struct of them (an "ops table") lets the same code call
 * the real Windows functions in the program and fake ones in a test.
 */
#ifndef WP_CORE_PING_H
#define WP_CORE_PING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define PING_IPV4 4u
#define PING_IPV6 6u

#define PING_ALIAS_MAX 129u     /* as NETIF_TEXT_MAX */
#define PING_LITERAL_MAX 45u    /* the longest IPv6 text form (INET6_ADDRSTRLEN - 1) */
#define PING_IP_SUCCESS 0u      /* IP_STATUS values (ipexport.h; checked at compile time in ping_win.c) */
#define PING_IP_REQ_TIMED_OUT 11010u

typedef struct ping_addr {
    uint8_t family;             /* PING_IPV4 or PING_IPV6 */
    uint8_t bytes[16];          /* 4 used for IPv4 */
    uint32_t scope_id;          /* IPv6 link-local: the interface index; otherwise 0 */
} ping_addr;

/* One interface's default routes in one family, and the gateway of the first that has one. */
typedef struct ping_gateway {
    uint64_t luid;
    uint32_t if_index;
    uint8_t family;
    uint32_t routes;            /* default routes on this interface and family */
    bool has_gateway;           /* false: every one is on-link (no next hop) */
    ping_addr gateway;          /* valid when has_gateway; never printed */
    char alias[PING_ALIAS_MAX]; /* empty when the interface is not in GetIfTable2 */
} ping_gateway;

/* One echo request's outcome. `status` is the IP_STATUS of the reply, or of the failure when
 * the call returned no reply (IP_REQ_TIMED_OUT for a timeout). `error` is the Windows error of a
 * call that failed for another reason (then status is 0 and replied false). */
typedef struct ping_echo {
    bool replied;               /* the call returned a reply (possibly an ICMP error) */
    uint32_t status;
    uint32_t rtt_ms;            /* the reply's RoundTripTime; meaningful when status is success */
    bool from_target;           /* the reply came from the address pinged */
    uint32_t error;
    uint64_t call_us;           /* wall time of the call, by the steady clock */
} ping_echo;

/* min, median and max of the round trips of good replies (success, from the target), and
 * loss: requests sent without a good reply. */
typedef struct ping_stats {
    uint32_t sent;
    uint32_t received;
    uint32_t min_ms;
    double median_ms;           /* the mean of the two middle values when received is even */
    uint32_t max_ms;
    double loss_pct;
} ping_stats;

typedef struct ping_ops {
    /* Parse an IPv4 or IPv6 literal (a parser only: it cannot look up a name). */
    wp_status (*parse_literal)(const char *text, ping_addr *out, uint32_t *error);
    /* Every interface with a default route, per family; *error is set on WP_ERR_IO. */
    wp_status (*read_gateways)(arena *a, ping_gateway **out, size_t *count, uint32_t *error);
    /* The address this interface would send from to reach `dest` (GetBestRoute2 with the LUID
     * given), and the interface of the route it returned: Learn does not say the answer is
     * restricted to the interface given, so the dump reports whether it was. */
    wp_status (*source_for)(uint64_t luid, const ping_addr *dest, ping_addr *src, uint64_t *route_luid,
                            uint32_t *error);
    wp_status (*open)(uint8_t family, void **handle, uint32_t *error);
    void (*close)(void *handle);
    /* One echo request, synchronous. `src` NULL: Windows chooses the source (unbound). */
    void (*echo)(void *handle, const ping_addr *src, const ping_addr *dest, uint32_t timeout_ms, ping_echo *out);
    uint64_t (*now_us)(void);
    void (*sleep_ms)(uint32_t ms);
} ping_ops;

extern const ping_ops ping_ops_win; /* ping_win.c, in the program only */

/* --ping-public's value (ping_win.c, the program only; DESIGN D21): an IPv4 literal for one
 * host (ping_public_host_ok), parsed strictly, never looked up. WP_ERR_INVALID otherwise. */
wp_status ping_public_parse(const char *text, ping_addr *out);

/* A short name for an IP_STATUS value ("success", "timed_out", "dest_host_unreachable", ...),
 * or NULL for a value Learn does not list. */
const char *ping_status_name(uint32_t status);

/* A cheap check before the parser: 2-45 characters, only digits, hex letters, '.' and ':', and
 * at least one '.' or ':'. A host name ("example.com") fails here, so it never reaches a call
 * that could resolve it, and nothing in this code resolves names. Not a full validation: the
 * parser decides. */
bool ping_literal_chars_ok(const char *text);

bool ping_addr_equal(const ping_addr *a, const ping_addr *b);

/* `echoes` in, statistics out. */
void ping_stats_compute(const ping_echo *echoes, size_t n, ping_stats *out);

/* --ping-public's rule (owner, batch 2; DESIGN D21): one IPv4 host. Refused: 0.0.0.0/8 (this
 * network), 127.0.0.0/8 (loopback), and 224.0.0.0/4 and above (multicast, the reserved
 * 240.0.0.0/4, and 255.255.255.255). Private ranges are allowed: an owner may point it at a host
 * on their own network. False for IPv6, which this phase does not test. */
bool ping_public_host_ok(const ping_addr *a);

/* A target's status from its statistics (owner, batch 2, decision 5): "ok" only when every
 * request sent was answered, "no_reply" when none was, "partial_loss" in between. `s->sent` is
 * at least 1 (network_latency guarantees it; latency_parts.h). */
const char *ping_target_status(const ping_stats *s);

#endif
