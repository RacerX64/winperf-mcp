/* netif.c - the pure part of netif.h. */
#include "core/netif.h"

bool netif_is_physical(const netif_row *r)
{
    return r->hardware && r->connector && !r->filter;
}

const netif_row *netif_find(const netif_list *l, uint64_t luid)
{
    size_t i;
    for (i = 0; i < l->count; i++) {
        if (l->rows[i].luid == luid) {
            return &l->rows[i];
        }
    }
    return NULL;
}

bool netif_rate(const netif_row *before, const netif_row *after, uint64_t elapsed_us, double *rx_bps,
                double *tx_bps)
{
    if (elapsed_us == 0 || after->in_octets < before->in_octets || after->out_octets < before->out_octets) {
        return false;
    }
    *rx_bps = (double)(after->in_octets - before->in_octets) * 1e6 / (double)elapsed_us;
    *tx_bps = (double)(after->out_octets - before->out_octets) * 1e6 / (double)elapsed_us;
    return true;
}

const char *netif_medium(uint32_t type)
{
    return type == 6u ? "wired" : type == 71u ? "wireless" : "other";
}

bool netif_connected(const netif_row *r)
{
    return r->oper_status == 1u; /* IfOperStatusUp */
}

bool netif_utilization(const netif_row *r, double rx_Bps, double tx_Bps, double *pct)
{
    double ru, tu;
    if (!netif_connected(r) || r->rx_link_bps == 0u || r->tx_link_bps == 0u) return false;
    ru = rx_Bps * 8.0 * 100.0 / (double)r->rx_link_bps;
    tu = tx_Bps * 8.0 * 100.0 / (double)r->tx_link_bps;
    *pct = ru > tu ? ru : tu;
    return true;
}
