/*
 * endpoints_win.c - endpoints.h on GetExtendedTcpTable / GetExtendedUdpTable
 * (Iphlpapi.lib). Sources (Microsoft Learn, read 2026-11-28): both functions, TCP_TABLE_CLASS,
 * MIB_TCPROW_OWNER_PID ("dwLocalPort ... in network byte order"; addresses "in the same
 * format as the in_addr structure"; dwState MIB_TCP_STATE 1-12), MIB_TCP6ROW_OWNER_PID,
 * MIB_UDPROW_OWNER_PID, MIB_UDP6ROW_OWNER_PID. Neither function opens a process.
 */
#include "core/endpoints.h"

#include <winsock2.h> /* AF_INET, AF_INET6; before windows.h */
#include <ws2ipdef.h> /* the IPv6 and interface types netioapi.h uses */
#include <windows.h>
#include <iphlpapi.h>

#include <string.h>

#include "core/platform.h"

/* A port in network byte order in the low 16 bits of a DWORD, to host order. On x86 the
 * DWORD's lowest byte is the port's high byte. */
static uint16_t port(DWORD v)
{
    return (uint16_t)(((v & 0xFFu) << 8) | ((v >> 8) & 0xFFu));
}

/* First buffer: room for a few hundred rows, so most machines need one call. */
#define FETCH_FIRST_BYTES (16u * 1024u)
/* The largest of the four table headers. The functions' SAL annotations require the size
 * passed to be at least a header, so we never call with less (/analyze C28020). */
#define FETCH_MIN_BYTES                                                                    \
    (sizeof(MIB_TCP6TABLE_OWNER_PID) > sizeof(MIB_UDP6TABLE_OWNER_PID) ? sizeof(MIB_TCP6TABLE_OWNER_PID) \
                                                                       : sizeof(MIB_UDP6TABLE_OWNER_PID))

/* Ask for a table. When the buffer is too small Windows says how big it must be; we grow
 * it and ask again, a few times, because endpoints come and go between the calls. */
static DWORD fetch(arena *a, bool tcp, ULONG af, void **out)
{
    DWORD size = FETCH_FIRST_BYTES, r = ERROR_INSUFFICIENT_BUFFER;
    void *buf = arena_alloc(a, size);
    int tries;
    *out = NULL;
    for (tries = 0; tries < 4; tries++) {
        if (buf == NULL) {
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        if (size < FETCH_MIN_BYTES || size < sizeof(MIB_TCPTABLE)) {
            return ERROR_INVALID_PARAMETER; /* cannot happen; tells the analyzer the size is enough */
        }
        r = tcp ? GetExtendedTcpTable(buf, &size, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0)
                : GetExtendedUdpTable(buf, &size, FALSE, af, UDP_TABLE_OWNER_PID, 0);
        if (r == NO_ERROR) {
            *out = buf;
            return NO_ERROR;
        }
        if (r != ERROR_INSUFFICIENT_BUFFER) {
            return r;
        }
        if (size > 0x10000000u) {
            return ERROR_NOT_ENOUGH_MEMORY; /* over 256 MiB: something is wrong, stop */
        }
        size += size / 4u + 1024u; /* Windows set size to what it needs; add room */
        buf = arena_alloc(a, size);
    }
    return r;
}

wp_status ep_read(arena *a, ep_list *out)
{
    void *t[4];
    size_t total = 0, k;
    DWORD i;

    memset(out, 0, sizeof *out);
    for (k = 0; k < 4u; k++) {
        uint64_t t0 = platform_steady_us();
        out->errors[k] = fetch(a, k < 2u, (k % 2u) == 0 ? AF_INET : AF_INET6, &t[k]);
        out->read_us[k] = platform_steady_us() - t0;
        if (out->errors[k] == ERROR_NOT_ENOUGH_MEMORY) {
            return WP_ERR_NOMEM;
        }
        if (out->errors[k] == NO_ERROR) {
            total += *(const DWORD *)t[k]; /* every table starts with dwNumEntries */
        }
    }
    out->rows = arena_alloc(a, (total > 0 ? total : 1u) * sizeof out->rows[0]);
    if (out->rows == NULL) {
        return WP_ERR_NOMEM;
    }
    if (t[0] != NULL) {
        const MIB_TCPTABLE_OWNER_PID *tb = t[0];
        for (i = 0; i < tb->dwNumEntries; i++) {
            const MIB_TCPROW_OWNER_PID *s = &tb->table[i];
            ep_row *d = &out->rows[out->count++];
            d->proto = EP_TCP; d->family = 4; d->state = (uint8_t)s->dwState; d->pid = s->dwOwningPid;
            memcpy(d->local, &s->dwLocalAddr, 4);
            memcpy(d->remote, &s->dwRemoteAddr, 4);
            d->local_port = port(s->dwLocalPort);
            d->remote_port = port(s->dwRemotePort);
        }
    }
    if (t[1] != NULL) {
        const MIB_TCP6TABLE_OWNER_PID *tb = t[1];
        for (i = 0; i < tb->dwNumEntries; i++) {
            const MIB_TCP6ROW_OWNER_PID *s = &tb->table[i];
            ep_row *d = &out->rows[out->count++];
            d->proto = EP_TCP; d->family = 6; d->state = (uint8_t)s->dwState; d->pid = s->dwOwningPid;
            memcpy(d->local, s->ucLocalAddr, 16);
            memcpy(d->remote, s->ucRemoteAddr, 16);
            d->local_port = port(s->dwLocalPort);
            d->remote_port = port(s->dwRemotePort);
        }
    }
    if (t[2] != NULL) {
        const MIB_UDPTABLE_OWNER_PID *tb = t[2];
        for (i = 0; i < tb->dwNumEntries; i++) {
            const MIB_UDPROW_OWNER_PID *s = &tb->table[i];
            ep_row *d = &out->rows[out->count++];
            d->proto = EP_UDP; d->family = 4; d->pid = s->dwOwningPid;
            memcpy(d->local, &s->dwLocalAddr, 4);
            d->local_port = port(s->dwLocalPort);
        }
    }
    if (t[3] != NULL) {
        const MIB_UDP6TABLE_OWNER_PID *tb = t[3];
        for (i = 0; i < tb->dwNumEntries; i++) {
            const MIB_UDP6ROW_OWNER_PID *s = &tb->table[i];
            ep_row *d = &out->rows[out->count++];
            d->proto = EP_UDP; d->family = 6; d->pid = s->dwOwningPid;
            memcpy(d->local, s->ucLocalAddr, 16);
            d->local_port = port(s->dwLocalPort);
        }
    }
    return WP_OK;
}
