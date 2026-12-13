/*
 * ping_win.c - ping.h's ops on Windows (Phase 11 item 1a; Iphlpapi.lib, Ntdll.lib).
 *
 * Sources (Microsoft Learn, read 2026-12-04):
 *  - IcmpCreateFile / Icmp6CreateFile / IcmpCloseHandle; IcmpSendEcho2Ex and Icmp6SendEcho2:
 *    synchronous when Event and ApcRoutine are both NULL, returning the number of replies after
 *    at most Timeout ms; 0 means no reply or a failure, with the reason from GetLastError. The
 *    reply buffer must hold one reply structure, the request data, 8 more bytes (an ICMP error)
 *    and an IO_STATUS_BLOCK. SourceAddress picks the address the request is sent from.
 *  - ICMP_ECHO_REPLY: Address, Status (IP_STATUS), RoundTripTime in milliseconds; "on a 64-bit
 *    platform, ICMP_ECHO_REPLY32 should be used". The two forms differ only from the Data
 *    pointer on: the first three fields are 4-byte values at offsets 0, 4 and 8 in both, and
 *    those three are all this file reads.
 *  - GetBestRoute2: the best route and source address for a destination, given an interface by
 *    LUID; Learn does not say the answer is restricted to that interface (reported by the dump).
 *  - GetIpForwardTable2 / MIB_IPFORWARD_ROW2: a default route has prefix and length zero;
 *    NextHop is the gateway, zero for an on-link route.
 *  - RtlIpv4StringToAddressExA (Strict) / RtlIpv6StringToAddressExA: parse an address literal.
 *    They are parsers: no name is looked up.
 *
 * No address leaves this file except inside a ping_addr, which nothing that prints accepts.
 */
#include "core/ping.h"

#include <winsock2.h> /* before windows.h: the IP Helper headers need the socket definitions */
#include <ws2ipdef.h>
#include <windows.h>
#include <winternl.h> /* IO_STATUS_BLOCK, NTSTATUS, PIO_APC_ROUTINE */
#define PIO_APC_ROUTINE_DEFINED /* winternl.h defined the type; Learn: define this before icmpapi.h */
#include <iphlpapi.h>
#include <icmpapi.h>
#include <ip2string.h>

#include <string.h>

#include "core/netif.h"
#include "core/platform.h"

/* The pure side names statuses by number (ping.c); check that the numbers are Windows'. */
_Static_assert(IP_SUCCESS == PING_IP_SUCCESS && IP_REQ_TIMED_OUT == PING_IP_REQ_TIMED_OUT, "IP_STATUS values");
_Static_assert(IP_BUF_TOO_SMALL == 11001 && IP_DEST_HOST_UNREACHABLE == 11003 && IP_GENERAL_FAILURE == 11050,
               "IP_STATUS values");
_Static_assert(NETIF_TEXT_MAX == PING_ALIAS_MAX, "alias size");

/* The request data: 32 bytes, as ping.exe sends (the string's terminating zero is not sent). */
static const char payload[] = "abcdefghijklmnopqrstuvwabcdefghi";
#define PAYLOAD_LEN (sizeof payload - 1u)

#define REPLY_V4_BYTES (sizeof(ICMP_ECHO_REPLY) + PAYLOAD_LEN + 8u + sizeof(IO_STATUS_BLOCK))
#define REPLY_V6_BYTES (sizeof(ICMPV6_ECHO_REPLY) + PAYLOAD_LEN + 8u + sizeof(IO_STATUS_BLOCK))

static wp_status parse_literal(const char *text, ping_addr *out, uint32_t *error)
{
    struct in_addr a4;
    struct in6_addr a6;
    USHORT port = 0;
    ULONG scope = 0;

    memset(out, 0, sizeof *out);
    *error = 0;
    if (!ping_literal_chars_ok(text)) return WP_ERR_INVALID;
    /* Strict: exactly four decimal parts ("1.2.3.4"), so "1.2" or "0x01.2.3.4" is refused. */
    if (RtlIpv4StringToAddressExA(text, TRUE, &a4, &port) == 0 && port == 0) {
        out->family = PING_IPV4;
        memcpy(out->bytes, &a4, 4);
        return WP_OK;
    }
    port = 0;
    if (RtlIpv6StringToAddressExA(text, &a6, &scope, &port) == 0 && port == 0 && scope == 0) {
        out->family = PING_IPV6;
        memcpy(out->bytes, &a6, 16);
        return WP_OK;
    }
    return WP_ERR_INVALID;
}

wp_status ping_public_parse(const char *text, ping_addr *out)
{
    uint32_t error = 0;
    if (parse_literal(text, out, &error) != WP_OK || !ping_public_host_ok(out)) {
        memset(out, 0, sizeof *out);
        return WP_ERR_INVALID;
    }
    return WP_OK;
}

static bool is_link_local6(const uint8_t *b)
{
    return b[0] == 0xfe && (b[1] & 0xc0) == 0x80;
}

static void from_sockaddr(const SOCKADDR_INET *s, uint32_t if_index, ping_addr *out)
{
    memset(out, 0, sizeof *out);
    if (s->si_family == AF_INET) {
        out->family = PING_IPV4;
        memcpy(out->bytes, &s->Ipv4.sin_addr, 4);
    } else if (s->si_family == AF_INET6) {
        out->family = PING_IPV6;
        memcpy(out->bytes, &s->Ipv6.sin6_addr, 16);
        if (is_link_local6(out->bytes)) out->scope_id = s->Ipv6.sin6_scope_id != 0 ? s->Ipv6.sin6_scope_id : if_index;
    }
}

static void to_sockaddr(const ping_addr *a, SOCKADDR_INET *out)
{
    memset(out, 0, sizeof *out);
    if (a->family == PING_IPV4) {
        out->Ipv4.sin_family = AF_INET;
        memcpy(&out->Ipv4.sin_addr, a->bytes, 4);
    } else {
        out->Ipv6.sin6_family = AF_INET6;
        memcpy(&out->Ipv6.sin6_addr, a->bytes, 16);
        out->Ipv6.sin6_scope_id = a->scope_id;
    }
}

static bool is_zero(const SOCKADDR_INET *s)
{
    static const uint8_t zero[16] = {0};
    if (s->si_family == AF_INET) return s->Ipv4.sin_addr.s_addr == 0;
    if (s->si_family == AF_INET6) return memcmp(&s->Ipv6.sin6_addr, zero, 16) == 0;
    return true;
}

static wp_status read_gateways(arena *a, ping_gateway **out, size_t *count, uint32_t *error)
{
    PMIB_IPFORWARD_TABLE2 rt = NULL;
    netif_list n;
    bool have_names;
    ping_gateway *g;
    size_t ng = 0, k;
    ULONG i;
    DWORD r;

    *out = NULL;
    *count = 0;
    *error = 0;
    r = GetIpForwardTable2(AF_UNSPEC, &rt);
    if (r == ERROR_NOT_FOUND) return WP_OK;
    if (r != NO_ERROR) {
        *error = r;
        return WP_ERR_IO;
    }
    g = rt->NumEntries > 0 ? arena_alloc(a, rt->NumEntries * sizeof g[0]) : NULL;
    if (rt->NumEntries > 0 && g == NULL) {
        FreeMibTable(rt);
        return WP_ERR_NOMEM;
    }
    have_names = netif_read(a, &n) == WP_OK;
    for (i = 0; i < rt->NumEntries; i++) {
        const MIB_IPFORWARD_ROW2 *row = &rt->Table[i];
        uint8_t fam = row->DestinationPrefix.Prefix.si_family == AF_INET    ? PING_IPV4
                      : row->DestinationPrefix.Prefix.si_family == AF_INET6 ? PING_IPV6
                                                                            : 0u;
        if (fam == 0u || row->DestinationPrefix.PrefixLength != 0 || !is_zero(&row->DestinationPrefix.Prefix)) continue;
        for (k = 0; k < ng; k++) {
            if (g[k].luid == row->InterfaceLuid.Value && g[k].family == fam) break;
        }
        if (k == ng) {
            const netif_row *nr = have_names ? netif_find(&n, row->InterfaceLuid.Value) : NULL;
            memset(&g[k], 0, sizeof g[k]);
            g[k].luid = row->InterfaceLuid.Value;
            g[k].if_index = row->InterfaceIndex;
            g[k].family = fam;
            if (nr != NULL) (void)memcpy(g[k].alias, nr->alias, sizeof g[k].alias);
            ng++;
        }
        g[k].routes++;
        if (!g[k].has_gateway && !is_zero(&row->NextHop)) {
            from_sockaddr(&row->NextHop, row->InterfaceIndex, &g[k].gateway);
            g[k].has_gateway = true;
        }
    }
    FreeMibTable(rt);
    *out = g;
    *count = ng;
    return WP_OK;
}

static wp_status source_for(uint64_t luid, const ping_addr *dest, ping_addr *src, uint64_t *route_luid, uint32_t *error)
{
    SOCKADDR_INET d, best;
    MIB_IPFORWARD_ROW2 row;
    NET_LUID l;
    DWORD r;

    memset(src, 0, sizeof *src);
    memset(&best, 0, sizeof best);
    memset(&row, 0, sizeof row);
    *route_luid = 0;
    *error = 0;
    to_sockaddr(dest, &d);
    l.Value = luid;
    r = GetBestRoute2(&l, 0, NULL, &d, 0, &row, &best);
    if (r != NO_ERROR) {
        *error = r;
        return WP_ERR_IO;
    }
    *route_luid = row.InterfaceLuid.Value;
    from_sockaddr(&best, row.InterfaceIndex, src);
    return src->family == dest->family ? WP_OK : WP_ERR_IO;
}

static wp_status open_handle(uint8_t family, void **handle, uint32_t *error)
{
    HANDLE h = family == PING_IPV4 ? IcmpCreateFile() : Icmp6CreateFile();
    *error = 0;
    *handle = NULL;
    if (h == INVALID_HANDLE_VALUE) {
        *error = GetLastError();
        return WP_ERR_IO;
    }
    *handle = h;
    return WP_OK;
}

static void close_handle(void *handle)
{
    if (handle != NULL) (void)IcmpCloseHandle((HANDLE)handle);
}

/* A call that returned no reply: an IP_STATUS (11001-11050, e.g. timed out) is the request's
 * outcome; any other value is a failed call. */
static void no_reply(ping_echo *out)
{
    DWORD e = GetLastError();
    if (e >= 11000u && e <= 11050u) {
        out->status = e;
    } else {
        out->error = e;
    }
}

static void echo(void *handle, const ping_addr *src, const ping_addr *dest, uint32_t timeout_ms, ping_echo *out)
{
    /* ULONGLONG elements keep the buffer 8-byte aligned for the structures Windows writes. */
    ULONGLONG buf[(REPLY_V6_BYTES > REPLY_V4_BYTES ? REPLY_V6_BYTES : REPLY_V4_BYTES) / 8u + 1u];
    uint64_t t0;
    DWORD n;

    memset(out, 0, sizeof *out);
    memset(buf, 0, sizeof buf);
    t0 = platform_steady_us();
    if (dest->family == PING_IPV4) {
        IPAddr s = 0, d = 0; /* source 0: Windows chooses */
        ULONG fields[3];     /* Address, Status, RoundTripTime: the same offsets in both forms */
        if (src != NULL) memcpy(&s, src->bytes, 4);
        memcpy(&d, dest->bytes, 4);
        n = IcmpSendEcho2Ex((HANDLE)handle, NULL, NULL, NULL, s, d, (LPVOID)payload, (WORD)PAYLOAD_LEN, NULL, buf,
                            (DWORD)REPLY_V4_BYTES, timeout_ms);
        out->call_us = platform_steady_us() - t0;
        if (n == 0) {
            no_reply(out);
            return;
        }
        memcpy(fields, buf, sizeof fields);
        out->replied = true;
        out->from_target = fields[0] == d;
        out->status = fields[1];
        out->rtt_ms = fields[2];
    } else {
        struct sockaddr_in6 s6, d6;
        ICMPV6_ECHO_REPLY r;
        memset(&s6, 0, sizeof s6);
        memset(&d6, 0, sizeof d6);
        s6.sin6_family = AF_INET6; /* the unspecified address: Windows chooses */
        if (src != NULL) {
            memcpy(&s6.sin6_addr, src->bytes, 16);
            s6.sin6_scope_id = src->scope_id;
        }
        d6.sin6_family = AF_INET6;
        memcpy(&d6.sin6_addr, dest->bytes, 16);
        d6.sin6_scope_id = dest->scope_id;
        n = Icmp6SendEcho2((HANDLE)handle, NULL, NULL, NULL, &s6, &d6, (LPVOID)payload, (WORD)PAYLOAD_LEN, NULL, buf,
                           (DWORD)REPLY_V6_BYTES, timeout_ms);
        out->call_us = platform_steady_us() - t0;
        if (n == 0) {
            no_reply(out);
            return;
        }
        memcpy(&r, buf, sizeof r);
        out->replied = true;
        out->from_target = memcmp(r.Address.sin6_addr, dest->bytes, 16) == 0;
        out->status = r.Status;
        out->rtt_ms = r.RoundTripTime;
    }
}

static void sleep_ms(uint32_t ms)
{
    Sleep(ms);
}

const ping_ops ping_ops_win = {
    parse_literal, read_gateways, source_for, open_handle, close_handle, echo, platform_steady_us, sleep_ms,
};
