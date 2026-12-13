/*
 * dump_ping_run.c - the body of `--dump ping` (dump_ping.h). Every Windows call goes through
 * the ping_ops table, so test_dump_ping runs this file against a fake: the argument limits,
 * the 60 s cap, and that no address reaches the output.
 *
 * Per interface with a default route in the target's family (at most 8), four series:
 * gateway bound, gateway unbound, public bound, public unbound. "Bound" sends from the
 * address GetBestRoute2 gives for that interface; "unbound" lets Windows choose. Which adapter
 * each series really left through is read from the packet capture's counters, not here.
 */
#include "cli/dump_ping.h"

#include <stdio.h>
#include <string.h>

const char *const ping_keys[] = {"target", "count", "timeout_ms", "interval_ms", "mode", "calls"};
const size_t ping_key_count = sizeof ping_keys / sizeof ping_keys[0];

static const char *const mode_names[] = {"echo", "lookups"};
enum { MODE_ECHO, MODE_LOOKUPS };

#define ECHO_MAX 10u

typedef struct run {
    dump_ctx *ctx;
    const ping_ops *ops;
    uint32_t count, timeout_ms, interval_ms, calls;
    ping_addr target;
    uint64_t t0;
    bool stopped_at_cap;
} run;

static const char *family_name(uint8_t f)
{
    return f == PING_IPV4 ? "ipv4" : "ipv6";
}

static double ms_of(uint64_t us)
{
    return dump_round((double)us / 1000.0, 1);
}

static wp_status invalid(dump_ctx *ctx, const char *why)
{
    (void)snprintf(ctx->error, sizeof ctx->error, "%s", why);
    return WP_ERR_INVALID;
}

/* ---- one echo, one series ---------------------------------------------------------------- */

static yyjson_mut_val *echo_json(yyjson_mut_doc *doc, const ping_echo *e)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    const char *name = ping_status_name(e->status);
    bool has_status = e->replied || e->status != 0u;
    bool ok;
    if (o == NULL) return NULL;
    if (!has_status) {
        ok = yyjson_mut_obj_add_null(doc, o, "status");
    } else if (name != NULL) {
        ok = yyjson_mut_obj_add_str(doc, o, "status", name);
    } else {
        ok = yyjson_mut_obj_add_uint(doc, o, "status", e->status);
    }
    ok = ok && (e->replied && e->status == PING_IP_SUCCESS ? yyjson_mut_obj_add_uint(doc, o, "rtt_ms", e->rtt_ms)
                                                           : yyjson_mut_obj_add_null(doc, o, "rtt_ms"));
    ok = ok && yyjson_mut_obj_add_bool(doc, o, "from_target", e->from_target) &&
         yyjson_mut_obj_add_real(doc, o, "call_ms", ms_of(e->call_us));
    if (ok && e->error != 0u) ok = yyjson_mut_obj_add_uint(doc, o, "error", e->error);
    return ok ? o : NULL;
}

static yyjson_mut_val *stats_json(yyjson_mut_doc *doc, const ping_stats *s)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    bool any = s->received > 0u;
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "sent", s->sent) ||
        !yyjson_mut_obj_add_uint(doc, o, "received", s->received) ||
        !(any ? yyjson_mut_obj_add_uint(doc, o, "min_ms", s->min_ms) : yyjson_mut_obj_add_null(doc, o, "min_ms")) ||
        !(any ? yyjson_mut_obj_add_real(doc, o, "median_ms", s->median_ms) : yyjson_mut_obj_add_null(doc, o, "median_ms")) ||
        !(any ? yyjson_mut_obj_add_uint(doc, o, "max_ms", s->max_ms) : yyjson_mut_obj_add_null(doc, o, "max_ms")) ||
        !yyjson_mut_obj_add_real(doc, o, "loss_pct", dump_round(s->loss_pct, 1))) {
        return NULL;
    }
    return o;
}

/* `src` NULL: unbound. `skip` non-NULL: the series is not sent, and says why. */
static yyjson_mut_val *series(run *x, void *handle, const char *role, const ping_addr *dest, const ping_addr *src,
                              const char *skip)
{
    yyjson_mut_doc *doc = x->ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *arr = yyjson_mut_arr(doc), *st;
    ping_echo echoes[ECHO_MAX];
    ping_stats stats;
    uint64_t s0 = x->ops->now_us();
    uint32_t i, n = 0;

    memset(echoes, 0, sizeof echoes);
    if (o == NULL || arr == NULL || !yyjson_mut_obj_add_str(doc, o, "target", role) ||
        !yyjson_mut_obj_add_str(doc, o, "mode", src != NULL ? "bound" : "unbound")) {
        return NULL;
    }
    if (skip != NULL || x->stopped_at_cap) {
        return yyjson_mut_obj_add_str(doc, o, "skipped", skip != NULL ? skip : "stopped at the 60 s cap") ? o : NULL;
    }
    for (i = 0; i < x->count; i++) {
        if (x->ops->now_us() - x->t0 + (uint64_t)x->timeout_ms * 1000u > DUMP_PING_RUN_CAP_US) {
            x->stopped_at_cap = true;
            break;
        }
        if (i > 0 && x->interval_ms > 0) x->ops->sleep_ms(x->interval_ms);
        x->ops->echo(handle, src, dest, x->timeout_ms, &echoes[n]);
        st = echo_json(doc, &echoes[n]);
        if (st == NULL || !yyjson_mut_arr_append(arr, st)) return NULL;
        n++;
    }
    ping_stats_compute(echoes, n, &stats);
    st = stats_json(doc, &stats);
    if (st == NULL || !yyjson_mut_obj_add_val(doc, o, "echoes", arr) || !yyjson_mut_obj_add_val(doc, o, "stats", st) ||
        !yyjson_mut_obj_add_real(doc, o, "series_ms", ms_of(x->ops->now_us() - s0))) {
        return NULL;
    }
    return o;
}

/* ---- per interface ----------------------------------------------------------------------- */

typedef struct lookup {
    bool ok, on_interface;
    uint32_t error;
    uint64_t us;
    ping_addr src;
} lookup;

static void look_up(run *x, const ping_gateway *g, const ping_addr *dest, lookup *l)
{
    uint64_t t, route_luid = 0;
    memset(l, 0, sizeof *l);
    t = x->ops->now_us();
    l->ok = x->ops->source_for(g->luid, dest, &l->src, &route_luid, &l->error) == WP_OK;
    l->us = x->ops->now_us() - t;
    l->on_interface = l->ok && route_luid == g->luid;
}

static yyjson_mut_val *lookup_json(yyjson_mut_doc *doc, const lookup *l)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_bool(doc, o, "ok", l->ok) ||
        !yyjson_mut_obj_add_uint(doc, o, "error", l->error) ||
        !yyjson_mut_obj_add_bool(doc, o, "route_on_interface", l->on_interface) ||
        !yyjson_mut_obj_add_real(doc, o, "ms", ms_of(l->us))) {
        return NULL;
    }
    return o;
}

static const char *bound_skip(const lookup *l)
{
    if (!l->ok) return "the source lookup failed";
    if (!l->on_interface) return "the source lookup returned a route on another interface";
    return NULL;
}

static bool add_alias(yyjson_mut_doc *doc, yyjson_mut_val *o, const ping_gateway *g)
{
    return g->alias[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "alias", g->alias)
                               : yyjson_mut_obj_add_null(doc, o, "alias");
}

static yyjson_mut_val *iface_echo(run *x, void *handle, const ping_gateway *g, bool shared)
{
    yyjson_mut_doc *doc = x->ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *lk = yyjson_mut_obj(doc), *arr = yyjson_mut_arr(doc), *v;
    const char *no_gw = "no gateway (on-link default route)";
    lookup lg, lp;
    memset(&lg, 0, sizeof lg);
    if (o == NULL || lk == NULL || arr == NULL) return NULL;
    if (g->has_gateway) look_up(x, g, &g->gateway, &lg);
    look_up(x, g, &x->target, &lp);
    if (!add_alias(doc, o, g) || !yyjson_mut_obj_add_str(doc, o, "family", family_name(g->family)) ||
        !yyjson_mut_obj_add_uint(doc, o, "default_routes", g->routes) ||
        !yyjson_mut_obj_add_bool(doc, o, "has_gateway", g->has_gateway) ||
        !yyjson_mut_obj_add_bool(doc, o, "gateway_shared", shared)) {
        return NULL;
    }
    v = g->has_gateway ? lookup_json(doc, &lg) : yyjson_mut_null(doc);
    if (v == NULL || !yyjson_mut_obj_add_val(doc, lk, "gateway", v)) return NULL;
    v = lookup_json(doc, &lp);
    if (v == NULL || !yyjson_mut_obj_add_val(doc, lk, "public", v) || !yyjson_mut_obj_add_val(doc, o, "source_lookup", lk)) {
        return NULL;
    }
    v = series(x, handle, "gateway", &g->gateway, &lg.src, g->has_gateway ? bound_skip(&lg) : no_gw);
    if (v == NULL || !yyjson_mut_arr_append(arr, v)) return NULL;
    v = series(x, handle, "gateway", &g->gateway, NULL, g->has_gateway ? NULL : no_gw);
    if (v == NULL || !yyjson_mut_arr_append(arr, v)) return NULL;
    v = series(x, handle, "public", &x->target, &lp.src, bound_skip(&lp));
    if (v == NULL || !yyjson_mut_arr_append(arr, v)) return NULL;
    v = series(x, handle, "public", &x->target, NULL, NULL);
    if (v == NULL || !yyjson_mut_arr_append(arr, v)) return NULL;
    return yyjson_mut_obj_add_val(doc, o, "series", arr) ? o : NULL;
}

static yyjson_mut_val *lookups_json(run *x, const ping_gateway *g, const ping_addr *dest)
{
    yyjson_mut_doc *doc = x->ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    uint32_t i, ok = 0, on = 0, failed = 0, first_error = 0;
    uint64_t t0 = x->ops->now_us(), t1;
    lookup l;
    if (o == NULL) return NULL;
    for (i = 0; i < x->calls; i++) {
        look_up(x, g, dest, &l);
        if (l.ok) {
            ok++;
            if (l.on_interface) on++;
        } else if (failed++ == 0) {
            first_error = l.error;
        }
    }
    t1 = x->ops->now_us();
    if (!yyjson_mut_obj_add_uint(doc, o, "calls", x->calls) || !yyjson_mut_obj_add_uint(doc, o, "ok", ok) ||
        !yyjson_mut_obj_add_uint(doc, o, "route_on_interface", on) || !yyjson_mut_obj_add_uint(doc, o, "failed", failed) ||
        !yyjson_mut_obj_add_uint(doc, o, "first_error", first_error) ||
        !yyjson_mut_obj_add_real(doc, o, "us_per_call", dump_round((double)(t1 - t0) / (double)x->calls, 1))) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *iface_lookups(run *x, const ping_gateway *g)
{
    yyjson_mut_doc *doc = x->ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *v;
    if (o == NULL || !add_alias(doc, o, g) || !yyjson_mut_obj_add_str(doc, o, "family", family_name(g->family)) ||
        !yyjson_mut_obj_add_bool(doc, o, "has_gateway", g->has_gateway)) {
        return NULL;
    }
    v = g->has_gateway ? lookups_json(x, g, &g->gateway) : yyjson_mut_null(doc);
    if (v == NULL || !yyjson_mut_obj_add_val(doc, o, "gateway", v)) return NULL;
    v = lookups_json(x, g, &x->target);
    return v != NULL && yyjson_mut_obj_add_val(doc, o, "public", v) ? o : NULL;
}

/* ---- the run ----------------------------------------------------------------------------- */

static bool add_open(run *x, yyjson_mut_val *opens, uint8_t family, void **keep)
{
    yyjson_mut_doc *doc = x->ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    void *h = NULL;
    uint32_t error = 0;
    bool ok = x->ops->open(family, &h, &error) == WP_OK;
    if (ok && family == x->target.family) {
        *keep = h;
    } else if (ok) {
        x->ops->close(h); /* the other family: opened only to see whether it opens */
    }
    return o != NULL && yyjson_mut_obj_add_bool(doc, o, "ok", ok) && yyjson_mut_obj_add_uint(doc, o, "error", error) &&
           yyjson_mut_obj_add_val(doc, opens, family_name(family), o);
}

static bool shared_gateway(const ping_gateway *g, size_t n, size_t i)
{
    size_t k;
    if (!g[i].has_gateway) return false;
    for (k = 0; k < n; k++) {
        if (k != i && g[k].family == g[i].family && g[k].has_gateway && ping_addr_equal(&g[k].gateway, &g[i].gateway)) {
            return true;
        }
    }
    return false;
}

wp_status dump_ping_run(dump_ctx *ctx, const ping_ops *ops)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *ifaces = yyjson_mut_arr(doc), *opens = yyjson_mut_obj(doc), *v;
    ping_gateway *g = NULL;
    size_t ng = 0, i, mode, listed = 0, over = 0, other = 0;
    char **targets = NULL;
    size_t ntargets = 0;
    uint32_t error = 0;
    void *handle = NULL;
    run x;
    wp_status st;

    memset(&x, 0, sizeof x);
    x.ctx = ctx;
    x.ops = ops;
    if (ifaces == NULL || opens == NULL) return WP_ERR_NOMEM;
    if ((st = dump_arg_list(ctx, "target", 1, &targets, &ntargets)) != WP_OK) return st;
    if (ntargets == 0) return invalid(ctx, "target is required: an IPv4 or IPv6 address literal (there is no default)");
    if ((st = dump_arg_uint(ctx, "count", 4, 1, ECHO_MAX, &x.count)) != WP_OK ||
        (st = dump_arg_uint(ctx, "timeout_ms", 1000, 100, 2000, &x.timeout_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "interval_ms", 200, 0, 1000, &x.interval_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "calls", 300, 1, 10000, &x.calls)) != WP_OK ||
        (st = dump_arg_choice(ctx, "mode", mode_names, 2, MODE_ECHO, &mode)) != WP_OK) {
        return st;
    }
    /* The pre-check first: a name never reaches the parser, and nothing here resolves one. */
    if (!ping_literal_chars_ok(targets[0]) || ops->parse_literal(targets[0], &x.target, &error) != WP_OK) {
        return invalid(ctx, "target must be an IPv4 or IPv6 address literal; names are never looked up");
    }
    if (!yyjson_mut_obj_add_str(doc, ctx->root, "mode", mode_names[mode]) ||
        !yyjson_mut_obj_add_str(doc, ctx->root, "target_family", family_name(x.target.family))) {
        return WP_ERR_NOMEM;
    }
    st = ops->read_gateways(ctx->arena, &g, &ng, &error);
    if (st == WP_ERR_NOMEM) return st;
    if (!yyjson_mut_obj_add_uint(doc, ctx->root, "routes_error", st == WP_OK ? 0u : error)) return WP_ERR_NOMEM;
    if (st != WP_OK) ng = 0;

    x.t0 = ops->now_us();
    if (mode == MODE_ECHO) {
        if (!add_open(&x, opens, PING_IPV4, &handle) || !add_open(&x, opens, PING_IPV6, &handle) ||
            !yyjson_mut_obj_add_val(doc, ctx->root, "open", opens)) {
            ops->close(handle);
            return WP_ERR_NOMEM;
        }
    }
    for (i = 0; i < ng; i++) {
        if (g[i].family != x.target.family) {
            other++;
            continue;
        }
        if (listed == DUMP_PING_IFACE_MAX) {
            over++;
            continue;
        }
        listed++;
        if (mode == MODE_LOOKUPS) {
            v = iface_lookups(&x, &g[i]);
        } else if (handle == NULL) {
            v = yyjson_mut_obj(doc);
            if (v != NULL && (!add_alias(doc, v, &g[i]) ||
                              !yyjson_mut_obj_add_str(doc, v, "skipped", "the ICMP handle did not open"))) {
                v = NULL;
            }
        } else {
            v = iface_echo(&x, handle, &g[i], shared_gateway(g, ng, i));
        }
        if (v == NULL || !yyjson_mut_arr_append(ifaces, v)) {
            ops->close(handle);
            return WP_ERR_NOMEM;
        }
    }
    ops->close(handle);
    if (!yyjson_mut_obj_add_val(doc, ctx->root, "interfaces", ifaces) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "interfaces_over_limit", over) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "other_family_interfaces", other) ||
        !yyjson_mut_obj_add_real(doc, ctx->root, "total_ms", ms_of(ops->now_us() - x.t0)) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "stopped_at_cap", x.stopped_at_cap) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "run_cap_ms", DUMP_PING_RUN_CAP_US / 1000u)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
