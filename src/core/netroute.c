/* netroute.c - the pure part of netroute.h. */
#include "core/netroute.h"

#include <stdio.h>

static const netroute_ifmetric *find_if(const netroute_ifmetric *ifs, size_t n, uint64_t luid, uint8_t family)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (ifs[i].luid == luid && ifs[i].family == family) {
            return &ifs[i];
        }
    }
    return NULL;
}

size_t netroute_compute(const netroute_default *routes, size_t route_count,
                        const netroute_ifmetric *ifs, size_t if_count, netroute_entry *out)
{
    size_t n = 0, i, j;
    uint64_t best4 = UINT64_MAX, best6 = UINT64_MAX;

    for (i = 0; i < route_count; i++) {
        const netroute_default *r = &routes[i];
        const netroute_ifmetric *m = find_if(ifs, if_count, r->luid, r->family);
        uint64_t sum;
        bool merged = false;
        if (m == NULL || !m->connected) {
            continue; /* no IP settings for that family, or not connected: not a usable route */
        }
        sum = (uint64_t)r->route_metric + (uint64_t)m->metric;
        for (j = 0; j < n; j++) { /* a second default route on the same interface: keep the lower */
            if (out[j].luid == r->luid && out[j].family == r->family) {
                if (sum < out[j].metric) out[j].metric = sum;
                merged = true;
                break;
            }
        }
        if (!merged) {
            out[n].luid = r->luid;
            out[n].family = r->family;
            out[n].metric = sum;
            out[n].preferred = false;
            out[n].tied = false; /* every field set: `out` is the caller's memory, not zeroed */
            n++;
        }
    }
    for (i = 0; i < n; i++) {
        uint64_t *best = out[i].family == NETROUTE_IPV4 ? &best4 : &best6;
        if (out[i].metric < *best) *best = out[i].metric;
    }
    for (i = 0; i < n; i++) { /* how many share each family's lowest sum */
        size_t at_best = 0;
        uint64_t best = out[i].family == NETROUTE_IPV4 ? best4 : best6;
        if (out[i].metric != best) continue;
        for (j = 0; j < n; j++) {
            if (out[j].family == out[i].family && out[j].metric == best) at_best++;
        }
        out[i].tied = at_best > 1;
        out[i].preferred = at_best == 1; /* a tie waits for Windows' pick (netroute_settle_tie) */
    }
    return n;
}

static size_t fam_index(uint8_t family)
{
    return family == NETROUTE_IPV4 ? 0u : 1u;
}

bool netroute_has_tie(const netroute_result *r, uint8_t family)
{
    size_t i;
    for (i = 0; i < r->count; i++) {
        if (r->entries[i].family == family && r->entries[i].tied) return true;
    }
    return false;
}

void netroute_settle_tie(netroute_result *r, uint8_t family, bool ok, uint64_t pick, uint32_t error)
{
    netroute_tie *t = &r->ties[fam_index(family)];
    size_t i;
    if (!netroute_has_tie(r, family)) return;
    t->outcome = ok ? NETROUTE_TIE_OUTSIDE : NETROUTE_TIE_FAILED;
    t->error = ok ? 0u : error;
    for (i = 0; ok && i < r->count; i++) {
        netroute_entry *e = &r->entries[i];
        if (e->family == family && e->tied && e->luid == pick) {
            e->preferred = true;
            t->outcome = NETROUTE_TIE_PICKED;
        }
    }
}

bool netroute_tie_reason(const netroute_result *r, uint8_t family, char *buf, size_t cap)
{
    const netroute_tie *t = &r->ties[fam_index(family)];
    const char *fam = family == NETROUTE_IPV4 ? "IPv4" : "IPv6";
    int n = -1;
    if (cap == 0) return false;
    buf[0] = '\0';
    if (t->outcome == NETROUTE_TIE_FAILED) {
        n = snprintf(buf, cap, "%s default routes tie; which one Windows uses was not read (GetBestInterfaceEx, Win32 error %u)",
                     fam, (unsigned)t->error);
    } else if (t->outcome == NETROUTE_TIE_OUTSIDE) {
        n = snprintf(buf, cap, "%s default routes tie; Windows named an interface outside them, so none is marked preferred", fam);
    }
    return n > 0;
}

const netroute_entry *netroute_find(const netroute_result *r, uint64_t luid, uint8_t family)
{
    size_t i;
    for (i = 0; i < r->count; i++) {
        if (r->entries[i].luid == luid && r->entries[i].family == family) {
            return &r->entries[i];
        }
    }
    return NULL;
}
