/*
 * latency_run.c - network_latency's sending (latency_parts.h): round-robin, so that a cut by the
 * deadline leaves every series with about the same number of requests, and a deadline checked
 * before each request, never after. Tests: test_network_latency (a fake clock and fake replies).
 */
#include "tools/latency_parts.h"

void lat_send(const ping_ops *ops, void *handle, lat_run *run)
{
    uint64_t t0 = ops->now_us();
    uint64_t deadline = t0 + (uint64_t)LAT_DEADLINE_MS * 1000u;
    uint64_t one = (uint64_t)(LAT_TIMEOUT_MS + LAT_SLACK_MS) * 1000u; /* the longest a request takes */
    uint32_t planned = 0, sent = 0, round;
    size_t i;

    run->deadline_reached = false;
    for (i = 0; i < run->n; i++) {
        run->series[i].sent = 0;
        if (run->series[i].prep == LAT_SEND) planned += run->count;
    }
    for (round = 0; round < run->count && !run->deadline_reached; round++) {
        if (round > 0) {
            if (ops->now_us() + (uint64_t)LAT_INTERVAL_MS * 1000u + one > deadline) {
                run->deadline_reached = true;
                break;
            }
            ops->sleep_ms(LAT_INTERVAL_MS);
        }
        for (i = 0; i < run->n; i++) {
            lat_series *s = &run->series[i];
            if (s->prep != LAT_SEND || s->sent >= LAT_COUNT_MAX) continue; /* count <= LAT_COUNT_MAX */
            if (ops->now_us() + one > deadline) {
                run->deadline_reached = true;
                break;
            }
            /* Always from the interface's own address: unbound requests cannot be credited to an
             * interface when routes tie (COLLECTOR_NOTES 35). */
            ops->echo(handle, &s->src, &s->dest, LAT_TIMEOUT_MS, &s->echoes[s->sent]);
            s->sent++;
            sent++;
        }
    }
    run->not_sent = planned - sent;
    run->elapsed_us = ops->now_us() - t0;
}
