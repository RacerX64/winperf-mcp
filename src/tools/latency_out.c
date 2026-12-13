/*
 * latency_out.c - network_latency's interfaces[] entries (latency_parts.h; fields in
 * docs/TOOLS.md and docs/schemas/network_latency.output.json). Never an address: an interface by
 * its alias, a target by its role.
 */
#include "tools/latency_parts.h"

#include <stdio.h>
#include <string.h>

#include "mcp/json.h"

/* Why a request brought no good reply, as a no_reply key: the IP_STATUS name; other_address
 * when a success came from another address; call_failed when the call itself failed. */
static const char *lost_reason(const ping_echo *e, char *buf, size_t cap)
{
    const char *name;
    if (!e->replied && e->status == 0u) return "call_failed";
    if (e->status == PING_IP_SUCCESS) return "other_address";
    name = ping_status_name(e->status);
    if (name != NULL) return name;
    (void)snprintf(buf, cap, "status_%u", (unsigned)e->status);
    return buf;
}

static bool good(const ping_echo *e)
{
    return e->replied && e->status == PING_IP_SUCCESS && e->from_target;
}

/* {reason: count} for the requests without a good reply, reasons in first-seen order. */
static yyjson_mut_val *no_reply_json(yyjson_mut_doc *doc, const lat_series *s)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    uint32_t i;
    if (o == NULL) return NULL;
    for (i = 0; i < s->sent && i < LAT_COUNT_MAX; i++) {
        char buf[24];
        const char *why;
        yyjson_mut_val *have;
        if (good(&s->echoes[i])) continue;
        why = lost_reason(&s->echoes[i], buf, sizeof buf);
        have = yyjson_mut_obj_get(o, why);
        if (have != NULL) {
            (void)yyjson_mut_set_uint(have, yyjson_mut_get_uint(have) + 1u);
        } else {
            /* the key is copied: `why` may point at `buf`, which this loop reuses */
            yyjson_mut_val *key = yyjson_mut_strcpy(doc, why), *one = yyjson_mut_uint(doc, 1u);
            if (key == NULL || one == NULL || !yyjson_mut_obj_add(o, key, one)) return NULL;
        }
    }
    return o;
}

static yyjson_mut_val *target_json(yyjson_mut_doc *doc, const lat_series *s)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *lost;
    ping_stats st;
    bool sent = s->prep == LAT_SEND && s->sent > 0u, any;
    const char *status = s->prep == LAT_NO_GATEWAY ? "no_gateway" : s->prep == LAT_NO_ROUTE ? "no_route" : NULL;

    if (o == NULL) return NULL;
    ping_stats_compute(s->echoes, s->prep == LAT_SEND ? s->sent : 0u, &st);
    if (status == NULL) status = sent ? ping_target_status(&st) : "no_route";
    any = st.received > 0u;
    lost = no_reply_json(doc, s);
    if (lost == NULL || !yyjson_mut_obj_add_str(doc, o, "target", s->role == LAT_GATEWAY ? "gateway" : "public") ||
        !yyjson_mut_obj_add_str(doc, o, "status", status) || !yyjson_mut_obj_add_uint(doc, o, "sent", st.sent) ||
        !yyjson_mut_obj_add_uint(doc, o, "received", st.received) ||
        !(sent ? yyjson_mut_obj_add_real(doc, o, "loss_pct", st.loss_pct) : yyjson_mut_obj_add_null(doc, o, "loss_pct")) ||
        !(any ? yyjson_mut_obj_add_uint(doc, o, "min_ms", st.min_ms) : yyjson_mut_obj_add_null(doc, o, "min_ms")) ||
        !(any ? yyjson_mut_obj_add_real(doc, o, "median_ms", st.median_ms) : yyjson_mut_obj_add_null(doc, o, "median_ms")) ||
        !(any ? yyjson_mut_obj_add_uint(doc, o, "max_ms", st.max_ms) : yyjson_mut_obj_add_null(doc, o, "max_ms")) ||
        !yyjson_mut_obj_add_val(doc, o, "no_reply", lost)) {
        return NULL;
    }
    return o;
}

yyjson_mut_val *lat_iface_json(yyjson_mut_doc *doc, const lat_iface *f, const lat_run *run, size_t k, bool public_set)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *targets = yyjson_mut_arr(doc), *t;
    uint64_t mbps = f->row != NULL ? f->row->rx_link_bps / 1000000u : 0u;
    size_t i;

    if (o == NULL || targets == NULL) return NULL;
    if (!(f->gw->alias[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "alias", f->gw->alias)
                                   : yyjson_mut_obj_add_null(doc, o, "alias")) ||
        !(f->row != NULL ? yyjson_mut_obj_add_str(doc, o, "medium", netif_medium(f->row->type))
                         : yyjson_mut_obj_add_null(doc, o, "medium")) ||
        !(mbps > 0u ? yyjson_mut_obj_add_uint(doc, o, "link_mbps", mbps) : yyjson_mut_obj_add_null(doc, o, "link_mbps")) ||
        !(f->route != NULL ? yyjson_mut_obj_add_bool(doc, o, "preferred", f->route->preferred)
                           : yyjson_mut_obj_add_null(doc, o, "preferred")) ||
        !(f->route != NULL ? yyjson_mut_obj_add_bool(doc, o, "tied", f->route->tied)
                           : yyjson_mut_obj_add_null(doc, o, "tied"))) {
        return NULL;
    }
    for (i = 0; i < run->n; i++) {
        const lat_series *s = &run->series[i];
        if (s->iface != k || (s->role == LAT_PUBLIC && !public_set)) continue;
        if ((t = target_json(doc, s)) == NULL || !yyjson_mut_arr_append(targets, t)) return NULL;
    }
    return yyjson_mut_obj_add_val(doc, o, "targets", targets) ? o : NULL;
}
