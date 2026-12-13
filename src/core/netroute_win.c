/*
 * netroute_win.c - netroute.h on the IP Helper routing calls (Iphlpapi.lib; Phase 10, item 1).
 * Sources (Microsoft Learn, read 2026-12-04): GetIpForwardTable2 ("retrieves the IP route
 * entries on the local computer"; AF_UNSPEC gives IPv4 and IPv6), MIB_IPFORWARD_ROW2 (a default
 * route has prefix and prefix length zero; the metric Windows ranks by is the route's plus the
 * interface's), GetIpInterfaceTable and MIB_IPINTERFACE_ROW (Metric, Connected); both tables are
 * freed with FreeMibTable, and ERROR_NOT_FOUND means the table is empty.
 *
 * Reads of the local stack only: no packet is sent, no name is resolved, no address is kept.
 */
#include "core/netroute.h"

#include <winsock2.h> /* before windows.h: iphlpapi needs the socket definitions */
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>

#include <string.h>

/* True for 0.0.0.0/0 and ::/0. A SOCKADDR_INET is a union: the same bytes read as IPv4 or IPv6
 * depending on si_family, so the family is checked before either view is used. */
static bool is_default(const IP_ADDRESS_PREFIX *p, uint8_t *family)
{
    static const IN6_ADDR zero6 = {{{0}}};
    if (p->PrefixLength != 0) return false;
    if (p->Prefix.si_family == AF_INET && p->Prefix.Ipv4.sin_addr.s_addr == 0) {
        *family = NETROUTE_IPV4;
        return true;
    }
    if (p->Prefix.si_family == AF_INET6 && memcmp(&p->Prefix.Ipv6.sin6_addr, &zero6, sizeof zero6) == 0) {
        *family = NETROUTE_IPV6;
        return true;
    }
    return false;
}

static uint8_t family_of(ADDRESS_FAMILY f)
{
    return f == AF_INET ? NETROUTE_IPV4 : f == AF_INET6 ? NETROUTE_IPV6 : 0u;
}

wp_status netroute_read(arena *a, netroute_result *out)
{
    PMIB_IPFORWARD_TABLE2 rt = NULL;
    PMIB_IPINTERFACE_TABLE it = NULL;
    netroute_default *routes = NULL;
    netroute_ifmetric *ifs = NULL;
    size_t nr = 0, ni = 0;
    ULONG i;
    DWORD r;

    memset(out, 0, sizeof *out);
    r = GetIpForwardTable2(AF_UNSPEC, &rt);
    if (r != NO_ERROR && r != ERROR_NOT_FOUND) {
        out->error = r;
        out->failed_call = "GetIpForwardTable2";
        return WP_ERR_IO;
    }
    r = GetIpInterfaceTable(AF_UNSPEC, &it);
    if (r != NO_ERROR && r != ERROR_NOT_FOUND) {
        if (rt != NULL) FreeMibTable(rt);
        out->error = r;
        out->failed_call = "GetIpInterfaceTable";
        return WP_ERR_IO;
    }
    if (rt != NULL && rt->NumEntries > 0) {
        routes = arena_alloc(a, rt->NumEntries * sizeof routes[0]);
        out->entries = arena_alloc(a, rt->NumEntries * sizeof out->entries[0]);
    }
    if (it != NULL && it->NumEntries > 0) {
        ifs = arena_alloc(a, it->NumEntries * sizeof ifs[0]);
    }
    if ((rt != NULL && rt->NumEntries > 0 && (routes == NULL || out->entries == NULL)) ||
        (it != NULL && it->NumEntries > 0 && ifs == NULL)) {
        if (rt != NULL) FreeMibTable(rt);
        if (it != NULL) FreeMibTable(it);
        return WP_ERR_NOMEM;
    }
    for (i = 0; rt != NULL && i < rt->NumEntries; i++) {
        const MIB_IPFORWARD_ROW2 *row = &rt->Table[i];
        uint8_t fam = 0;
        if (is_default(&row->DestinationPrefix, &fam)) {
            routes[nr].luid = row->InterfaceLuid.Value;
            routes[nr].family = fam;
            routes[nr].route_metric = row->Metric;
            nr++; /* the next hop (the gateway's address) is never copied */
        }
    }
    for (i = 0; it != NULL && i < it->NumEntries; i++) {
        const MIB_IPINTERFACE_ROW *row = &it->Table[i];
        uint8_t fam = family_of(row->Family);
        if (fam == 0u) continue;
        ifs[ni].luid = row->InterfaceLuid.Value;
        ifs[ni].family = fam;
        ifs[ni].metric = row->Metric;
        ifs[ni].connected = row->Connected != FALSE;
        ni++;
    }
    if (rt != NULL) FreeMibTable(rt);
    if (it != NULL) FreeMibTable(it);
    out->count = nr > 0 ? netroute_compute(routes, nr, ifs, ni, out->entries) : 0u;
    {
        static const uint8_t fams[2] = {NETROUTE_IPV4, NETROUTE_IPV6};
        size_t f;
        for (f = 0; f < 2; f++) { /* ask Windows only on a tie; no tie, no lookup */
            uint64_t pick;
            uint32_t index, error;
            if (!netroute_has_tie(out, fams[f])) continue;
            netroute_settle_tie(out, fams[f], netroute_best(fams[f], &pick, &index, &error) == WP_OK, pick, error);
        }
    }
    return WP_OK;
}

/* netroute_best is used above before its definition below: C needs a declaration first, which
 * netroute.h gives. */

wp_status netroute_best(uint8_t family, uint64_t *luid, uint32_t *if_index, uint32_t *error)
{
    /* SOCKADDR_INET holds either an IPv4 or an IPv6 socket address (a union, as above); the
     * documentation addresses are built from bytes, never parsed from text and never returned. */
    SOCKADDR_INET dest;
    DWORD index = 0, r;
    NET_LUID l;

    memset(&dest, 0, sizeof dest);
    *luid = 0;
    *if_index = 0;
    *error = 0;
    if (family == NETROUTE_IPV4) {
        static const unsigned char test_net_1[4] = {192, 0, 2, 1}; /* RFC 5737 TEST-NET-1 */
        dest.Ipv4.sin_family = AF_INET;
        memcpy(&dest.Ipv4.sin_addr, test_net_1, sizeof test_net_1);
    } else if (family == NETROUTE_IPV6) {
        static const unsigned char doc6[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}; /* RFC 3849 */
        dest.Ipv6.sin6_family = AF_INET6;
        memcpy(&dest.Ipv6.sin6_addr, doc6, sizeof doc6);
    } else {
        *error = ERROR_INVALID_PARAMETER;
        return WP_ERR_IO;
    }
    r = GetBestInterfaceEx((struct sockaddr *)&dest, &index);
    if (r != NO_ERROR) {
        *error = r;
        return WP_ERR_IO;
    }
    r = ConvertInterfaceIndexToLuid(index, &l);
    if (r != NO_ERROR) {
        *error = r;
        return WP_ERR_IO;
    }
    *luid = l.Value;
    *if_index = index;
    return WP_OK;
}
