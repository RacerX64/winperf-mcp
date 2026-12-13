/*
 * latency_parts.h - network_latency's parts (Phase 11 item 1, DESIGN D21; owner's decisions in
 * build\p11-batch2.md): latency_run.c sends, latency_out.c builds the answer, network_latency.c
 * reads the inputs and puts them together. Every ICMP call goes through tool_ctx.ping (the real
 * one in the program, a fake in test_network_latency).
 */
#ifndef WP_TOOLS_LATENCY_PARTS_H
#define WP_TOOLS_LATENCY_PARTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/netif.h"
#include "core/netroute.h"
#include "core/ping.h"
#include "tools/envelope.h"
#include "tools/tool_ctx.h"

#define LAT_IFACE_MAX 4u            /* interfaces tested in one call */
#define LAT_COUNT_DEFAULT 4u
#define LAT_COUNT_MAX 5u            /* requests per interface and target */
#define LAT_TIMEOUT_MS 1000u        /* per request (Windows waits at least ~500 ms anyway) */
#define LAT_SLACK_MS 50u            /* measured: a 1 000 ms timeout returned after up to 1 004 ms */
#define LAT_INTERVAL_MS 200u        /* between rounds */
#define LAT_DEADLINE_MS 10000u      /* the whole call (engineering team: about 10 s, like D10's longest window) */

/* Round 0 always fits: every series is sent at least once, so `sent` is never 0 for a series
 * that was planned (ping_target_status relies on it). */
_Static_assert(LAT_IFACE_MAX * 2u * (LAT_TIMEOUT_MS + LAT_SLACK_MS) <= LAT_DEADLINE_MS, "round 0 fits the deadline");

enum { LAT_GATEWAY = 0, LAT_PUBLIC = 1 };

typedef enum lat_prep {
    LAT_SEND = 0,     /* the source lookup gave this interface's own address */
    LAT_NO_GATEWAY,   /* gateway entry of an interface whose default route has no next hop */
    LAT_NO_ROUTE      /* the source lookup failed, or answered with another interface */
} lat_prep;

/* One interface and one target. The addresses never leave this struct. */
typedef struct lat_series {
    size_t iface;              /* index into the tested interfaces */
    int role;                  /* LAT_GATEWAY or LAT_PUBLIC */
    lat_prep prep;
    ping_addr src, dest;
    ping_echo echoes[LAT_COUNT_MAX];
    uint32_t sent;
} lat_series;

typedef struct lat_run {
    lat_series *series;
    size_t n;
    uint32_t count;            /* requests asked per series */
    bool deadline_reached;
    uint32_t not_sent;         /* requests planned but left out by the deadline */
    uint64_t elapsed_us;
} lat_run;

/* Send round-robin: one request to each series that is LAT_SEND, then LAT_INTERVAL_MS, then the
 * next round, `count` rounds. No request starts that could end past LAT_DEADLINE_MS from the
 * start (its timeout plus LAT_SLACK_MS); a cut sets deadline_reached and not_sent. */
void lat_send(const ping_ops *ops, void *handle, lat_run *run);

/* The answer's interfaces[] entry for interface `k` of `ifaces` and its series (latency_out.c). */
typedef struct lat_iface {
    const ping_gateway *gw;    /* from ping read_gateways: alias, LUID, gateway */
    const netif_row *row;      /* for medium and link speed; NULL when not read */
    const netroute_entry *route; /* IPv4 route facts (preferred, tied); NULL when not read */
} lat_iface;

yyjson_mut_val *lat_iface_json(yyjson_mut_doc *doc, const lat_iface *f, const lat_run *run, size_t k,
                               bool public_set);

#endif
