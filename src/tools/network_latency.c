/*
 * network_latency.c - the ping tool (Phase 11 item 1; DESIGN D21; owner's decisions in
 * build\p11-batch2.md). Gated: listed and callable only when the front-end was started with
 * --enable-ping (tool.h, TOOL_GATE_PING), and always answered by the front-end (svc_policy.c).
 *
 * For each interface with an IPv4 default route (at most 4, or the one named by `interface`),
 * `count` requests to its gateway and, when --ping-public gave one, to the public address, each
 * sent from the interface's own address so it leaves through that interface (COLLECTOR_NOTES 35).
 * The parts: latency_run.c sends, latency_out.c writes the interfaces[] entries.
 */
#include "tools/latency_parts.h"

#include <stdio.h>
#include <string.h>

#include "tools/args.h"
#include "tools/schemas.h"

static const char *const keys[] = {"count", "interface"};

/* Windows compares interface aliases without regard to case; so does this, for A-Z. */
static bool alias_equal(const char *alias, const char *in, size_t len)
{
    size_t i;
    if (strlen(alias) != len) return false;
    for (i = 0; i < len; i++) {
        char a = alias[i], b = in[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

/* "Ethernet 3, Wi-Fi 2": the aliases with an IPv4 default route, for a tool error. */
static void alias_list(const ping_gateway *g, size_t n, char *out, size_t cap)
{
    size_t i, used = 0;
    out[0] = '\0';
    for (i = 0; i < n && used + 1u < cap; i++) {
        int w;
        if (g[i].family != PING_IPV4 || g[i].alias[0] == '\0') continue;
        w = snprintf(out + used, cap - used, "%s%s", used > 0 ? ", " : "", g[i].alias);
        if (w < 0) break;
        used += (size_t)w < cap - used ? (size_t)w : cap - used - 1u;
    }
}

/* Plan one series: its source from the interface's own route (GetBestRoute2 with the LUID). A
 * failed lookup, or one answered by another interface, is no_route, with the reason once in
 * degraded[] (the error number, never an address). */
static wp_status plan(tool_call *call, envelope *env, const ping_ops *ops, lat_series *s, size_t k,
                      const ping_gateway *gw, int role, const ping_addr *dest)
{
    uint64_t route_luid = 0;
    uint32_t error = 0;
    char reason[120];
    memset(s, 0, sizeof *s);
    s->iface = k;
    s->role = role;
    if (role == LAT_GATEWAY && !gw->has_gateway) {
        s->prep = LAT_NO_GATEWAY;
        return WP_OK;
    }
    s->dest = *dest;
    if (ops->source_for(gw->luid, dest, &s->src, &route_luid, &error) == WP_OK && route_luid == gw->luid) {
        s->prep = LAT_SEND;
        return WP_OK;
    }
    s->prep = LAT_NO_ROUTE;
    if (error != 0u) {
        (void)snprintf(reason, sizeof reason, "the interface's source address could not be found (Windows error %u)",
                       (unsigned)error);
    } else {
        (void)snprintf(reason, sizeof reason, "the interface's route to this target goes through another interface");
    }
    return envelope_degraded(env, call, "interfaces.targets", reason);
}

static bool same_gateway(const ping_gateway *const *picked, size_t n)
{
    size_t i, j;
    for (i = 0; i < n; i++) {
        for (j = i + 1u; j < n; j++) {
            if (picked[i]->has_gateway && picked[j]->has_gateway && ping_addr_equal(&picked[i]->gateway, &picked[j]->gateway)) {
                return true;
            }
        }
    }
    return false;
}

static wp_status degraded_fmt(tool_call *call, envelope *env, const char *field, const char *what, uint32_t error)
{
    char reason[120];
    (void)snprintf(reason, sizeof reason, "%s (Windows error %u)", what, (unsigned)error);
    return envelope_degraded(env, call, field, reason);
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    yyjson_mut_doc *doc = call->doc;
    const ping_gateway *picked[LAT_IFACE_MAX] = {NULL};
    yyjson_mut_val *list, *v;
    ping_gateway *g = NULL;
    netif_list nl;
    netroute_result rr;
    bool nl_ok, rr_ok, routes_ok;
    size_t ng = 0, npicked = 0, over = 0, matched = 0, total4 = 0, i;
    const char *want = NULL;
    size_t want_len = 0;
    uint32_t count, error = 0;
    void *handle = NULL;
    lat_run run;
    envelope env;
    arg_reader r;
    wp_status st;

    if (ctx == NULL || ctx->ping == NULL || ctx->ops == NULL || (ctx->gates & TOOL_GATE_PING) == 0u) {
        return tool_fail(call, "network_latency is not enabled in this server");
    }
    if ((st = envelope_begin(&env, call, "network_latency")) != WP_OK) return st;
    arg_reader_init(&r, doc, call->args, env.clamped);
    if ((st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0])) != WP_OK ||
        (st = arg_uint(&r, "count", LAT_COUNT_DEFAULT, 1u, LAT_COUNT_MAX, &count)) != WP_OK ||
        (st = arg_string(&r, "interface", NETIF_TEXT_MAX - 1u, &want, &want_len)) != WP_OK) {
        return st == WP_ERR_INVALID ? tool_fail(call, "%s", r.error) : st;
    }

    st = ctx->ping->read_gateways(call->arena, &g, &ng, &error);
    if (st == WP_ERR_NOMEM) return st;
    routes_ok = st == WP_OK;
    if (!routes_ok) {
        ng = 0;
        if ((st = degraded_fmt(call, &env, "interfaces", "the routing table could not be read", error)) != WP_OK) return st;
    }
    nl_ok = ctx->ops->netif_read(call->arena, &nl) == WP_OK;
    if (!nl_ok && ((st = envelope_degraded(&env, call, "interfaces.medium", "the interface list could not be read")) != WP_OK ||
                   (st = envelope_degraded(&env, call, "interfaces.link_mbps", "the interface list could not be read")) != WP_OK)) {
        return st;
    }
    rr_ok = ctx->ops->netroute_read(call->arena, &rr) == WP_OK;
    if (!rr_ok && ((st = envelope_degraded(&env, call, "interfaces.preferred", "the route metrics could not be read")) != WP_OK ||
                   (st = envelope_degraded(&env, call, "interfaces.tied", "the route metrics could not be read")) != WP_OK)) {
        return st;
    }

    for (i = 0; i < ng; i++) {
        if (g[i].family != PING_IPV4) continue;
        total4++;
        if (want != NULL && !alias_equal(g[i].alias, want, want_len)) continue;
        matched++;
        if (npicked < LAT_IFACE_MAX) {
            picked[npicked++] = &g[i];
        } else {
            over++;
        }
    }
    if (want != NULL && matched == 0u && total4 > 0u) {
        char names[300];
        alias_list(g, ng, names, sizeof names);
        return tool_fail(call, "no interface by that alias has an IPv4 default route; these do: %s", names);
    }
    if (npicked == 0u && routes_ok &&
        (st = envelope_degraded(&env, call, "interfaces", "no interface has an IPv4 default route, so there is no gateway to test")) != WP_OK) {
        return st;
    }

    memset(&run, 0, sizeof run);
    run.count = count;
    st = WP_OK;
    if (npicked > 0u) {
        if (ctx->ping->open(PING_IPV4, &handle, &error) != WP_OK) {
            return tool_fail(call, "the ICMP handle could not be opened (Windows error %u); nothing was sent", (unsigned)error);
        }
        run.series = arena_alloc(call->arena, npicked * 2u * sizeof run.series[0]);
        if (run.series == NULL) {
            ctx->ping->close(handle);
            return WP_ERR_NOMEM;
        }
        for (i = 0; i < npicked && st == WP_OK; i++) {
            st = plan(call, &env, ctx->ping, &run.series[run.n++], i, picked[i], LAT_GATEWAY, &picked[i]->gateway);
            if (st == WP_OK && ctx->ping_public_set) {
                st = plan(call, &env, ctx->ping, &run.series[run.n++], i, picked[i], LAT_PUBLIC, &ctx->ping_public);
            }
        }
        if (st == WP_OK) lat_send(ctx->ping, handle, &run);
        ctx->ping->close(handle);
        if (st != WP_OK) return st;
    }

    list = yyjson_mut_arr(doc);
    if (list == NULL || !yyjson_mut_obj_add_str(doc, env.data, "family", "ipv4") ||
        !yyjson_mut_obj_add_str(doc, env.data, "public_target", ctx->ping_public_set ? "configured" : "not_configured") ||
        !yyjson_mut_obj_add_bool(doc, env.data, "same_gateway", same_gateway(picked, npicked))) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < npicked; i++) {
        lat_iface f;
        f.gw = picked[i];
        f.row = nl_ok ? netif_find(&nl, picked[i]->luid) : NULL;
        f.route = rr_ok ? netroute_find(&rr, picked[i]->luid, NETROUTE_IPV4) : NULL;
        if ((v = lat_iface_json(doc, &f, &run, i, ctx->ping_public_set)) == NULL || !yyjson_mut_arr_append(list, v)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(doc, env.data, "interfaces", list) ||
        !yyjson_mut_obj_add_uint(doc, env.data, "interfaces_not_tested", over) ||
        !yyjson_mut_obj_add_uint(doc, env.data, "request_timeout_ms", LAT_TIMEOUT_MS) ||
        !yyjson_mut_obj_add_uint(doc, env.data, "interval_ms", LAT_INTERVAL_MS) ||
        !yyjson_mut_obj_add_bool(doc, env.data, "deadline_reached", run.deadline_reached) ||
        !yyjson_mut_obj_add_uint(doc, env.data, "not_sent", run.not_sent)) {
        return WP_ERR_NOMEM;
    }
    env.window_ms_actual = run.elapsed_us / 1000u;
    return envelope_finish(&env, call);
}

#define NETWORK_LATENCY_DESCRIPTION                                                                     \
    "Active test, enabled by the owner (--enable-ping): sends a few small ICMP echo requests (ping) "    \
    "from each interface with an IPv4 default route, or the one named by interface, over that "         \
    "interface's own link, to its default gateway and, when the owner configured one, to one public "   \
    "address. Per interface and target: sent, received, loss_pct and min/median/max round-trip ms "     \
    "(whole ms: 0 means under 1 ms). status is ok only when every request was answered, partial_loss "  \
    "when some were lost, no_reply when none came back, no_gateway or no_route when nothing could be "  \
    "sent; no_reply counts the lost by reason. A lossy or slow gateway points to the local link "       \
    "(Wi-Fi signal, cable, the router); a clean gateway with a slow or lossy public target points "     \
    "beyond the router (the provider). preferred marks the interface Windows uses for new "            \
    "connections. With 4 requests, loss shows in steps of 25 %, so a low loss rate (a few percent) "    \
    "usually reads as clean: repeat the call before ruling loss out. Requests are few and small, so a " \
    "link that fails only under heavy load can look clean: this measures latency and loss, not speed. " \
    "Takes up to 10 s. No address is reported: targets are named gateway and public."

const tool_def tool_network_latency = {
    "network_latency",
    "Latency and loss to the gateway and a public address, per interface",
    NETWORK_LATENCY_DESCRIPTION,
    wp_schema_network_latency_input,
    wp_schema_network_latency_output,
    handler,
    TOOL_GATE_PING,
};
