/*
 * dump_ping.h - `--dump ping` (Phase 11 item 1a, build\p11-batch1.md): ICMP echo from the
 * front-end, measured before the ping tool is designed. The run is in dump_ping_run.c, which
 * makes no Windows call itself: it goes through a ping_ops table, the real one in the program
 * (dump_ping.c) and a fake in test_dump_ping.
 *
 * Arguments:
 *   target       required, no default: an IPv4 or IPv6 address literal. A name is refused and
 *                never looked up. Never printed: the output says "public".
 *   count        4     echo requests per series (1-10)
 *   timeout_ms   1000  per request (100-2000)
 *   interval_ms  200   pause between requests in a series (0-1000)
 *   mode         echo  echo: open, look up the sources, send; lookups: the source lookups only,
 *                      `calls` times per interface and target, no handle opened, no echo sent
 *                      (for the packet capture that checks the lookup sends nothing)
 *   calls        300   lookups per interface and target in mode=lookups (1-10000)
 *
 * The whole echo run stops before a request that could end past 60 s (`stopped_at_cap`).
 * Printed: interface aliases, roles, statuses, times and counts. Never printed: the target, a
 * gateway or a source address.
 */
#ifndef WP_CLI_DUMP_PING_H
#define WP_CLI_DUMP_PING_H

#include "cli/dump_args.h"
#include "core/ping.h"

#define DUMP_PING_RUN_CAP_US (60u * 1000000u)
#define DUMP_PING_IFACE_MAX 8u

extern const char *const ping_keys[];
extern const size_t ping_key_count;

wp_status dump_ping_run(dump_ctx *ctx, const ping_ops *ops);

#endif
