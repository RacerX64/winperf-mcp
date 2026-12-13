/*
 * ping.c - the pure parts of ping.h (Phase 11 item 1a): status names, the literal pre-check,
 * address comparison and the statistics. No Windows calls; test_ping covers each.
 */
#include "core/ping.h"

#include <string.h>

/* The IP_STATUS values Learn lists for ICMP_ECHO_REPLY (read 2026-12-04). */
static const struct {
    uint32_t value;
    const char *name;
} status_names[] = {
    {0u, "success"},
    {11001u, "buf_too_small"},
    {11002u, "dest_net_unreachable"},
    {11003u, "dest_host_unreachable"},
    {11004u, "dest_prot_unreachable"},
    {11005u, "dest_port_unreachable"},
    {11006u, "no_resources"},
    {11007u, "bad_option"},
    {11008u, "hw_error"},
    {11009u, "packet_too_big"},
    {11010u, "timed_out"},
    {11011u, "bad_req"},
    {11012u, "bad_route"},
    {11013u, "ttl_expired_transit"},
    {11014u, "ttl_expired_reassem"},
    {11015u, "param_problem"},
    {11016u, "source_quench"},
    {11017u, "option_too_big"},
    {11018u, "bad_destination"},
    {11050u, "general_failure"},
};

const char *ping_status_name(uint32_t status)
{
    size_t i;
    for (i = 0; i < sizeof status_names / sizeof status_names[0]; i++) {
        if (status_names[i].value == status) return status_names[i].name;
    }
    return NULL;
}

bool ping_literal_chars_ok(const char *text)
{
    size_t i, n;
    bool sep = false;
    if (text == NULL) return false;
    n = strlen(text);
    if (n < 2u || n > PING_LITERAL_MAX) return false;
    for (i = 0; i < n; i++) {
        char c = text[i];
        bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (c == '.' || c == ':') {
            sep = true;
        } else if (!hex) {
            return false;
        }
    }
    return sep;
}

bool ping_addr_equal(const ping_addr *a, const ping_addr *b)
{
    size_t len;
    if (a->family != b->family) return false;
    len = a->family == PING_IPV4 ? 4u : 16u;
    return memcmp(a->bytes, b->bytes, len) == 0;
}

/* Insertion sort: at most a few tens of values (the dump's count is at most 10). */
static void sort_u32(uint32_t *v, size_t n)
{
    size_t i, j;
    for (i = 1; i < n; i++) {
        uint32_t x = v[i];
        for (j = i; j > 0 && v[j - 1u] > x; j--) v[j] = v[j - 1u];
        v[j] = x;
    }
}

bool ping_public_host_ok(const ping_addr *a)
{
    uint8_t first;
    if (a->family != PING_IPV4) return false;
    first = a->bytes[0];
    return first != 0u && first != 127u && first < 224u;
}

const char *ping_target_status(const ping_stats *s)
{
    if (s->received == 0u) return "no_reply";
    return s->received == s->sent ? "ok" : "partial_loss";
}

#define STATS_MAX 64u

void ping_stats_compute(const ping_echo *echoes, size_t n, ping_stats *out)
{
    uint32_t rtt[STATS_MAX];
    size_t i, k = 0;

    memset(out, 0, sizeof *out);
    for (i = 0; i < n; i++) {
        const ping_echo *e = &echoes[i];
        out->sent++;
        if (e->replied && e->status == PING_IP_SUCCESS && e->from_target && k < STATS_MAX) {
            rtt[k++] = e->rtt_ms;
        }
    }
    out->received = (uint32_t)k;
    out->loss_pct = out->sent > 0u ? 100.0 * (double)(out->sent - out->received) / (double)out->sent : 0.0;
    if (k == 0) return;
    sort_u32(rtt, k);
    out->min_ms = rtt[0];
    out->max_ms = rtt[k - 1u];
    /* The two middle positions: equal when k is odd. (k - 1) / 2 cannot go below zero, since
     * k >= 1 here; written this way the analyser can see it too (C6385). */
    {
        size_t lo = (k - 1u) / 2u, hi = k / 2u;
        out->median_ms = ((double)rtt[lo] + (double)rtt[hi]) / 2.0;
    }
}
