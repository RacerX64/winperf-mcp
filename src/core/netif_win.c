/*
 * netif_win.c - netif.h on GetIfTable2 (Iphlpapi.lib). Sources (Microsoft Learn, read
 * 2026-11-28): GetIfTable2 ("enumerating the logical and physical interfaces on the local
 * system"; the table is freed with FreeMibTable), MIB_IF_ROW2.
 */
#include "core/netif.h"

#include <winsock2.h> /* before windows.h: iphlpapi needs the socket definitions */
#include <ws2ipdef.h> /* the IPv6 and interface types netioapi.h uses */
#include <windows.h>
#include <iphlpapi.h>

#include <string.h>

#include "core/platform.h"
#include "core/text.h"

static void copy_text(char *dst, size_t cap, const WCHAR *src)
{
    char utf8[NETIF_TEXT_MAX * 3];
    size_t wlen = wcsnlen(src, IF_MAX_STRING_SIZE + 1);
    int n;
    if (wlen > NETIF_TEXT_MAX - 1u) {
        wlen = NETIF_TEXT_MAX - 1u;
    }
    n = wlen > 0 ? WideCharToMultiByte(CP_UTF8, 0, src, (int)wlen, utf8, (int)sizeof utf8, NULL, NULL) : 0;
    /* names an administrator or a driver chose: text from other software, cleaned */
    (void)text_clean(dst, cap, utf8, n > 0 ? (size_t)n : 0u, NETIF_TEXT_MAX - 1u, 0u);
}

_Static_assert(sizeof(GUID) == 16, "InterfaceGuid copies into netif_row.guid");

wp_status netif_read(arena *a, netif_list *out)
{
    PMIB_IF_TABLE2 t = NULL;
    DWORD r;
    ULONG i;

    memset(out, 0, sizeof *out);
    r = GetIfTable2(&t);
    out->steady_us = platform_steady_us(); /* the counters are as of this call */
    if (r != NO_ERROR) {
        out->error = r;
        return WP_ERR_IO;
    }
    out->rows = arena_alloc(a, (t->NumEntries > 0 ? t->NumEntries : 1u) * sizeof out->rows[0]);
    if (out->rows == NULL) {
        FreeMibTable(t);
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < t->NumEntries; i++) {
        const MIB_IF_ROW2 *s = &t->Table[i];
        netif_row *d = &out->rows[out->count++];
        d->luid = s->InterfaceLuid.Value;
        d->index = s->InterfaceIndex;
        copy_text(d->alias, sizeof d->alias, s->Alias);
        copy_text(d->description, sizeof d->description, s->Description);
        d->type = s->Type;
        d->oper_status = (uint32_t)s->OperStatus;
        d->media_state = (uint32_t)s->MediaConnectState;
        d->hardware = s->InterfaceAndOperStatusFlags.HardwareInterface != 0;
        d->filter = s->InterfaceAndOperStatusFlags.FilterInterface != 0;
        d->connector = s->InterfaceAndOperStatusFlags.ConnectorPresent != 0;
        d->rx_link_bps = s->ReceiveLinkSpeed;
        memcpy(d->guid, &s->InterfaceGuid, sizeof d->guid); /* a GUID is 16 bytes (checked below) */
        d->tx_link_bps = s->TransmitLinkSpeed;
        d->in_octets = s->InOctets;
        d->out_octets = s->OutOctets;
    }
    FreeMibTable(t);
    return WP_OK;
}
