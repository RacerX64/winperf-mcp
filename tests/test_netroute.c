/*
 * test_netroute.c - the pure part of core/netroute.h (Phase 10, item 1, Issue #42; owner's A1,
 * revised (a) 2026-12-04): the lowest route-plus-interface metric is preferred; on a tie every
 * tied route is marked and Windows' pick settles which is preferred; a failed lookup or a pick
 * outside the tied set leaves none preferred, with a reason; a route on an interface that is not
 * connected or has no metric is left out; two routes on one interface give one entry; IPv4 and
 * IPv6 are decided apart; no default route at all gives no entry and no reason.
 */
#include <string.h>

#include "core/netroute.h"
#include "support/check.h"

#define ETH 0x1111u
#define WIFI 0x2222u
#define VPN 0x3333u

static netroute_result as_result(netroute_entry *e, size_t n)
{
    netroute_result r;
    memset(&r, 0, sizeof r); /* every field, the tie outcomes included */
    r.entries = e;
    r.count = n;
    return r;
}

/* The owner's PC on 2026-12-04, as Antigravity read it: Wi-Fi 30, Ethernet 35 (each 0 + metric). */
static void test_lowest_wins(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 35u, true}, {WIFI, NETROUTE_IPV4, 30u, true}};
    netroute_entry out[2];
    size_t n = netroute_compute(rt, 2, im, 2, out);
    netroute_result r = as_result(out, n);
    const netroute_entry *e = netroute_find(&r, ETH, NETROUTE_IPV4);
    const netroute_entry *w = netroute_find(&r, WIFI, NETROUTE_IPV4);
    CHECK_EQ_INT(n, 2);
    CHECK(e != NULL && w != NULL);
    if (e == NULL || w == NULL) return;
    CHECK_EQ_INT(e->metric, 35);
    CHECK(!e->preferred);
    CHECK_EQ_INT(w->metric, 30);
    CHECK(w->preferred);
    CHECK(netroute_find(&r, ETH, NETROUTE_IPV6) == NULL); /* no IPv6 default route: null */
}

/* The route's own metric counts too: 25 + 10 beats 0 + 30. */
static void test_sum(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 10u}, {WIFI, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 25u, true}, {WIFI, NETROUTE_IPV4, 40u, true}};
    netroute_entry out[2];
    size_t n = netroute_compute(rt, 2, im, 2, out);
    CHECK_EQ_INT(n, 2);
    CHECK(out[0].luid == ETH && out[0].metric == 35u && out[0].preferred);
    CHECK(out[1].luid == WIFI && out[1].metric == 40u && !out[1].preferred);
}

/* The owner's PC at 14:48 UTC on 2026-12-04: Wi-Fi 2 and Ethernet 3 both 0 + 35. */
static netroute_result tie_pc(netroute_entry *out)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 35u, true}, {WIFI, NETROUTE_IPV4, 35u, true}};
    netroute_result r;
    memset(&r, 0, sizeof r);
    r.entries = out;
    r.count = netroute_compute(rt, 2, im, 2, out);
    return r;
}

/* Owner's test 1: a clear winner (the same PC at 14:47, Wi-Fi 30): no tie, no lookup needed. */
static void test_clear_winner(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 35u, true}, {WIFI, NETROUTE_IPV4, 30u, true}};
    netroute_entry out[2];
    netroute_result r;
    char buf[200];
    memset(out, 0xA5, sizeof out); /* non-zero bytes, as a stack array can hold (MSVC found it) */
    memset(&r, 0, sizeof r);
    r.entries = out;
    r.count = netroute_compute(rt, 2, im, 2, out);
    CHECK(!netroute_has_tie(&r, NETROUTE_IPV4));
    CHECK(!out[0].tied && !out[1].tied);
    CHECK(!out[0].preferred && out[1].preferred);
    netroute_settle_tie(&r, NETROUTE_IPV4, true, ETH, 0u); /* no tie: a pick changes nothing */
    CHECK(!out[0].preferred && out[1].preferred);
    CHECK(r.ties[0].outcome == NETROUTE_NO_TIE);
    CHECK(!netroute_tie_reason(&r, NETROUTE_IPV4, buf, sizeof buf));
}

/* Owner's test 2: a tie with Windows' pick (Ethernet 3, as Find-NetRoute chose). */
static void test_tie_with_pick(void)
{
    netroute_entry out[2];
    netroute_result r = tie_pc(out);
    char buf[200];
    CHECK(netroute_has_tie(&r, NETROUTE_IPV4));
    CHECK(out[0].tied && out[1].tied);
    CHECK(!out[0].preferred && !out[1].preferred); /* nothing claimed before the pick */
    netroute_settle_tie(&r, NETROUTE_IPV4, true, ETH, 0u);
    CHECK(out[0].luid == ETH && out[0].preferred && out[0].tied);
    CHECK(out[1].luid == WIFI && !out[1].preferred && out[1].tied);
    CHECK(r.ties[0].outcome == NETROUTE_TIE_PICKED);
    CHECK(!netroute_tie_reason(&r, NETROUTE_IPV4, buf, sizeof buf));
}

/* Owner's test 3: a tie where the lookup fails: none preferred, a reason with the error. */
static void test_tie_call_fails(void)
{
    netroute_entry out[2];
    netroute_result r = tie_pc(out);
    char buf[200];
    netroute_settle_tie(&r, NETROUTE_IPV4, false, 0u, 1231u);
    CHECK(!out[0].preferred && !out[1].preferred && out[0].tied && out[1].tied);
    CHECK(r.ties[0].outcome == NETROUTE_TIE_FAILED);
    CHECK(netroute_tie_reason(&r, NETROUTE_IPV4, buf, sizeof buf));
    CHECK(strstr(buf, "GetBestInterfaceEx") != NULL && strstr(buf, "1231") != NULL);
    CHECK(strstr(buf, "IPv4") != NULL);
}

/* Owner's test 4: Windows picks an interface outside the tied set: none preferred, a reason. */
static void test_pick_outside(void)
{
    netroute_entry out[2];
    netroute_result r = tie_pc(out);
    char buf[200];
    netroute_settle_tie(&r, NETROUTE_IPV4, true, VPN, 0u);
    CHECK(!out[0].preferred && !out[1].preferred && out[0].tied && out[1].tied);
    CHECK(r.ties[0].outcome == NETROUTE_TIE_OUTSIDE);
    CHECK(netroute_tie_reason(&r, NETROUTE_IPV4, buf, sizeof buf));
    CHECK(strstr(buf, "outside") != NULL);
}

/* Owner's test 5: no default route at all (and none for IPv6, as on the owner's PC): no entry,
 * no tie, no reason. */
static void test_no_default_route(void)
{
    netroute_entry out[1];
    netroute_result r;
    char buf[200];
    memset(&r, 0, sizeof r);
    r.entries = out;
    r.count = netroute_compute(NULL, 0, NULL, 0, out);
    CHECK_EQ_INT(r.count, 0);
    CHECK(netroute_find(&r, ETH, NETROUTE_IPV4) == NULL && netroute_find(&r, ETH, NETROUTE_IPV6) == NULL);
    CHECK(!netroute_has_tie(&r, NETROUTE_IPV4) && !netroute_has_tie(&r, NETROUTE_IPV6));
    netroute_settle_tie(&r, NETROUTE_IPV6, false, 0u, 1231u); /* the lookup's error with no route */
    CHECK(r.ties[1].outcome == NETROUTE_NO_TIE);
    CHECK(!netroute_tie_reason(&r, NETROUTE_IPV6, buf, sizeof buf));
}

/* A three-way tie; and a tie in one family does not touch the other. */
static void test_three_way_and_families(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}, {VPN, NETROUTE_IPV4, 0u},
                             {ETH, NETROUTE_IPV6, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 20u, true}, {WIFI, NETROUTE_IPV4, 20u, true},
                              {VPN, NETROUTE_IPV4, 20u, true}, {ETH, NETROUTE_IPV6, 20u, true}};
    netroute_entry out[4];
    netroute_result r;
    size_t i, preferred = 0;
    memset(&r, 0, sizeof r);
    r.entries = out;
    r.count = netroute_compute(rt, 4, im, 4, out);
    netroute_settle_tie(&r, NETROUTE_IPV4, true, WIFI, 0u);
    for (i = 0; i < r.count; i++) {
        if (out[i].family == NETROUTE_IPV4) {
            CHECK(out[i].tied);
            if (out[i].preferred) preferred++;
        } else {
            CHECK(!out[i].tied && out[i].preferred); /* IPv6 alone: preferred by the metric */
        }
    }
    CHECK_EQ_INT(preferred, 1);
}

/* A disconnected interface, and one with no IP settings for the family, are not used. */
static void test_unusable(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}, {VPN, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 5u, false}, {WIFI, NETROUTE_IPV4, 30u, true},
                              {VPN, NETROUTE_IPV6, 1u, true}};
    netroute_entry out[3];
    size_t n = netroute_compute(rt, 3, im, 3, out);
    CHECK_EQ_INT(n, 1);
    CHECK(out[0].luid == WIFI && out[0].preferred);
}

/* Two gateways on one interface: one entry, the lower sum. */
static void test_two_routes_one_interface(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 20u}, {ETH, NETROUTE_IPV4, 0u}, {WIFI, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 35u, true}, {WIFI, NETROUTE_IPV4, 30u, true}};
    netroute_entry out[3];
    size_t n = netroute_compute(rt, 3, im, 2, out);
    CHECK_EQ_INT(n, 2);
    CHECK(out[0].luid == ETH && out[0].metric == 35u && !out[0].preferred);
}

/* IPv4 and IPv6 are decided apart; a VPN can win one family only. */
static void test_families(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0u}, {ETH, NETROUTE_IPV6, 0u}, {VPN, NETROUTE_IPV4, 0u}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 25u, true}, {ETH, NETROUTE_IPV6, 25u, true},
                              {VPN, NETROUTE_IPV4, 1u, true}};
    netroute_entry out[3];
    size_t n = netroute_compute(rt, 3, im, 3, out);
    netroute_result r = as_result(out, n);
    const netroute_entry *e4 = netroute_find(&r, ETH, NETROUTE_IPV4);
    const netroute_entry *e6 = netroute_find(&r, ETH, NETROUTE_IPV6);
    const netroute_entry *v4 = netroute_find(&r, VPN, NETROUTE_IPV4);
    CHECK(e4 != NULL && e6 != NULL && v4 != NULL);
    if (e4 == NULL || e6 == NULL || v4 == NULL) return;
    CHECK(!e4->preferred && e6->preferred && v4->preferred);
}

/* The largest metrics do not overflow: the sum is 64-bit. */
static void test_large(void)
{
    netroute_default rt[] = {{ETH, NETROUTE_IPV4, 0xFFFFFFFFu}};
    netroute_ifmetric im[] = {{ETH, NETROUTE_IPV4, 0xFFFFFFFFu, true}};
    netroute_entry out[1];
    size_t n = netroute_compute(rt, 1, im, 1, out);
    CHECK_EQ_INT(n, 1);
    CHECK(out[0].metric == 0x1FFFFFFFEull && out[0].preferred);
}

static void test_empty(void)
{
    netroute_entry out[1];
    CHECK_EQ_INT(netroute_compute(NULL, 0, NULL, 0, out), 0);
}

int main(void)
{
    test_lowest_wins();
    test_sum();
    test_clear_winner();
    test_tie_with_pick();
    test_tie_call_fails();
    test_pick_outside();
    test_no_default_route();
    test_three_way_and_families();
    test_unusable();
    test_two_routes_one_interface();
    test_families();
    test_large();
    test_empty();
    return CHECK_DONE();
}
