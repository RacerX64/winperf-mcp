/*
 * test_network_latency.c - the ping tool (Phase 11 item 1; DESIGN D21; owner's decisions in
 * build\p11-batch2.md) against fake ICMP calls and a fake clock: the gate (absent and refused
 * without it), statuses (ok only when every request was answered), the caps and their clamping,
 * round-robin, the 10 s deadline, no interface, an unknown alias, an on-link route, a lookup on
 * another interface, a handle that does not open, and no address in any answer. The fake's
 * addresses are documentation addresses (RFC 5737), searched for in every answer.
 */
#include <stdio.h>
#include <string.h>

#include <yyjson.h>

#include "core/arena.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_network_latency;

/* ---- the fake ICMP calls ------------------------------------------------------------------ */

#define IFACES_MAX 6
#define LOG_MAX 64

static struct {
    ping_gateway gw[IFACES_MAX];
    size_t ng;
    wp_status gw_status;
    uint64_t clock_us;
    uint64_t echo_us;                 /* how far the clock moves per request */
    uint32_t lose[IFACES_MAX][2];     /* per interface and role: the first N requests time out */
    uint32_t sent[IFACES_MAX][2];
    bool lookup_elsewhere;            /* source_for answers with another interface */
    bool open_fails;
    int opens, echoes;
    struct { size_t iface; int role; } log[LOG_MAX];
} fk;

static ping_addr v4(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    ping_addr x;
    memset(&x, 0, sizeof x);
    x.family = PING_IPV4;
    x.bytes[0] = a;
    x.bytes[1] = b;
    x.bytes[2] = c;
    x.bytes[3] = d;
    return x;
}

static void add_iface(const char *alias, uint8_t family, bool has_gateway, uint8_t gw_last)
{
    ping_gateway *g = &fk.gw[fk.ng];
    memset(g, 0, sizeof *g);
    g->luid = 100u + fk.ng;
    g->family = family;
    g->routes = 1;
    g->has_gateway = has_gateway;
    g->gateway = v4(198, 51, 100, gw_last);
    if (family == PING_IPV6) g->gateway.family = PING_IPV6;
    (void)snprintf(g->alias, sizeof g->alias, "%s", alias);
    fk.ng++;
}

static wp_status f_gateways(arena *a, ping_gateway **out, size_t *count, uint32_t *error)
{
    ping_gateway *g = arena_alloc(a, IFACES_MAX * sizeof g[0]);
    if (g == NULL) return WP_ERR_NOMEM;
    memcpy(g, fk.gw, sizeof fk.gw);
    *out = g;
    *count = fk.gw_status == WP_OK ? fk.ng : 0u;
    *error = fk.gw_status == WP_OK ? 0u : 1168u;
    return fk.gw_status;
}

/* The interface's own address: 198.51.100.(10 + index); its LUID is 100 + index. */
static wp_status f_source(uint64_t luid, const ping_addr *dest, ping_addr *src, uint64_t *route_luid, uint32_t *error)
{
    (void)dest;
    *error = 0;
    *src = v4(198, 51, 100, (uint8_t)(10u + (luid - 100u)));
    *route_luid = fk.lookup_elsewhere ? luid + 1u : luid;
    return WP_OK;
}

static wp_status f_open(uint8_t family, void **handle, uint32_t *error)
{
    static int h;
    fk.opens++;
    *handle = NULL;
    *error = 0;
    if (fk.open_fails || family != PING_IPV4) {
        *error = 5;
        return WP_ERR_IO;
    }
    *handle = &h;
    return WP_OK;
}

static void f_close(void *handle)
{
    (void)handle;
}

static void f_echo(void *handle, const ping_addr *src, const ping_addr *dest, uint32_t timeout_ms, ping_echo *out)
{
    size_t k = (size_t)(src->bytes[3] - 10u);
    int role = dest->bytes[0] == 203 ? 1 : 0;
    (void)handle;
    (void)timeout_ms;
    memset(out, 0, sizeof *out);
    if (fk.echoes < LOG_MAX) {
        fk.log[fk.echoes].iface = k;
        fk.log[fk.echoes].role = role;
    }
    fk.echoes++;
    fk.clock_us += fk.echo_us;
    if (fk.sent[k][role]++ < fk.lose[k][role]) {
        out->status = PING_IP_REQ_TIMED_OUT;
        return;
    }
    out->replied = true;
    out->from_target = true;
    out->rtt_ms = role == 1 ? 11u + (uint32_t)k : (uint32_t)k;
}

static uint64_t f_now(void)
{
    return fk.clock_us;
}

static void f_sleep(uint32_t ms)
{
    fk.clock_us += (uint64_t)ms * 1000u;
}

static wp_status f_parse(const char *t, ping_addr *o, uint32_t *e)
{
    (void)t;
    (void)o;
    *e = 0;
    return WP_ERR_INVALID; /* the tool never parses: main.c does, at start */
}

static const ping_ops fake_ping = {f_parse, f_gateways, f_source, f_open, f_close, f_echo, f_now, f_sleep};

/* Two interfaces behind one router (gateway .1), both IPv4; routes tied, Ethernet preferred. */
static netif_row rows[2];
static netroute_entry routes[2];

static void setup(void)
{
    memset(&fk, 0, sizeof fk);
    fk.echo_us = 12000;
    add_iface("Ethernet 3", PING_IPV4, true, 1);
    add_iface("Wi-Fi 2", PING_IPV4, true, 1);
    fake_reset();
    memset(rows, 0, sizeof rows);
    rows[0].luid = 100;
    rows[0].type = 6;
    rows[0].rx_link_bps = 100000000u;
    (void)snprintf(rows[0].alias, sizeof rows[0].alias, "Ethernet 3");
    rows[1].luid = 101;
    rows[1].type = 71;
    rows[1].rx_link_bps = 540000000u;
    (void)snprintf(rows[1].alias, sizeof rows[1].alias, "Wi-Fi 2");
    fake.netifs[0].rows = rows;
    fake.netifs[0].count = 2;
    fake.netif_count = 1;
    memset(routes, 0, sizeof routes);
    routes[0].luid = 100;
    routes[0].family = NETROUTE_IPV4;
    routes[0].metric = 35;
    routes[0].preferred = true;
    routes[0].tied = true;
    routes[1] = routes[0];
    routes[1].luid = 101;
    routes[1].preferred = false;
    fake.routes.entries = routes;
    fake.routes.count = 2;
}

/* ---- calling the tool --------------------------------------------------------------------- */

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
    char *text; /* the whole answer as written */
} run;

static void call_tool(run *x, const char *json_args, bool public_set)
{
    yyjson_alc alc;
    yyjson_doc *d;
    size_t len = 0;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    x->ctx.gates = TOOL_GATE_PING;
    x->ctx.ping = &fake_ping;
    x->ctx.ping_public_set = public_set;
    x->ctx.ping_public = v4(203, 0, 113, 7);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    x->st = tool_network_latency.handler(&x->call);
    x->text = x->call.structured != NULL ? yyjson_mut_val_write_opts(x->call.structured, 0, &alc, &len, NULL) : NULL;
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return o != NULL ? yyjson_mut_obj_get(o, k) : NULL; }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static yyjson_mut_val *iface(run *x, size_t i) { return yyjson_mut_arr_get(get(data(x), "interfaces"), i); }
static yyjson_mut_val *target(run *x, size_t i, size_t t) { return yyjson_mut_arr_get(get(iface(x, i), "targets"), t); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static long long u(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_int(v) ? (long long)yyjson_mut_get_uint(v) : -1; }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }
static bool is_null(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_null(v); }

/* No address of the fake, in any spelling, in the answer or a tool error. */
static bool address_free(run *x)
{
    static const char *const bad[] = {"198.51.100", "203.0.113"};
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        if (x->text != NULL && strstr(x->text, bad[i]) != NULL) return false;
        if (strstr(x->call.error_text, bad[i]) != NULL) return false;
    }
    return true;
}

/* ---- the cases ---------------------------------------------------------------------------- */

static void test_gate(void)
{
    tool_ctx off, on;
    wp_log log;
    log_init(&log, LOG_ERROR);
    log.to_stderr = 0;
    tool_ctx_init(&off, &collector_ops_fake, &log);
    tool_ctx_init(&on, &collector_ops_fake, &log);
    on.gates = TOOL_GATE_PING;
    CHECK(!tool_listed(&tool_network_latency, NULL));
    CHECK(!tool_listed(&tool_network_latency, &off));
    CHECK(tool_listed(&tool_network_latency, &on));
    CHECK(tool_find_listed("network_latency", 15, &off) == NULL); /* same as an unknown name */
    CHECK(tool_find_listed("network_latency", 15, &on) == &tool_network_latency);
    CHECK(tool_find("network_latency", 15) == &tool_network_latency);
    CHECK(tool_find_listed("server_info", 11, &off) != NULL);    /* ungated tools unaffected */
    CHECK(tool_network_latency.gate == TOOL_GATE_PING);
    tool_ctx_close(&off);
    tool_ctx_close(&on);
}

static void test_all_answered(void)
{
    run x;
    int i;
    setup();
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && address_free(&x));
    CHECK(yyjson_mut_is_false(get(x.call.structured, "via_service")));
    CHECK(str(get(data(&x), "public_target"), "configured"));
    CHECK(yyjson_mut_is_true(get(data(&x), "same_gateway")));
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "interfaces")), 2);
    CHECK(str(get(iface(&x, 0), "alias"), "Ethernet 3") && str(get(iface(&x, 0), "medium"), "wired"));
    CHECK_EQ_INT(u(get(iface(&x, 0), "link_mbps")), 100);
    CHECK(yyjson_mut_is_true(get(iface(&x, 0), "preferred")) && yyjson_mut_is_true(get(iface(&x, 0), "tied")));
    CHECK(str(get(iface(&x, 1), "medium"), "wireless") && yyjson_mut_is_false(get(iface(&x, 1), "preferred")));
    CHECK(str(get(target(&x, 0, 0), "target"), "gateway") && str(get(target(&x, 0, 1), "target"), "public"));
    CHECK(str(get(target(&x, 1, 1), "status"), "ok"));
    CHECK_EQ_INT(u(get(target(&x, 1, 1), "sent")), 4);
    CHECK_EQ_INT(u(get(target(&x, 1, 1), "min_ms")), 12);
    CHECK_EQ_INT(yyjson_mut_obj_size(get(target(&x, 1, 1), "no_reply")), 0);
    CHECK_EQ_INT(fk.echoes, 16);                  /* 2 interfaces x 2 targets x 4 */
    CHECK_EQ_INT(fk.opens, 1);
    for (i = 0; i < 4; i++) {                     /* round-robin: each series once per round */
        CHECK(fk.log[i].iface == (size_t)(i / 2) && fk.log[i].role == i % 2);
    }
    CHECK(yyjson_mut_is_false(get(data(&x), "deadline_reached")) && u(get(data(&x), "not_sent")) == 0);
    CHECK_EQ_INT(u(get(data(&x), "request_timeout_ms")), 1000);
    done(&x);
}

static void test_statuses(void)
{
    run x;
    setup();
    fk.lose[1][1] = 1;  /* Wi-Fi to public: 1 of 4 lost */
    fk.lose[0][1] = 3;  /* Ethernet to public: 3 of 4 lost: must not read ok (owner) */
    fk.lose[1][0] = 4;  /* Wi-Fi to the gateway: all lost */
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && address_free(&x));
    CHECK(str(get(target(&x, 1, 1), "status"), "partial_loss"));
    CHECK_EQ_INT(u(get(get(target(&x, 1, 1), "no_reply"), "timed_out")), 1);
    CHECK(str(get(target(&x, 0, 1), "status"), "partial_loss"));
    CHECK(yyjson_mut_get_real(get(target(&x, 0, 1), "loss_pct")) == 75.0);
    CHECK(str(get(target(&x, 1, 0), "status"), "no_reply"));
    CHECK(is_null(get(target(&x, 1, 0), "min_ms")) && is_null(get(target(&x, 1, 0), "median_ms")));
    CHECK(yyjson_mut_get_real(get(target(&x, 1, 0), "loss_pct")) == 100.0);
    CHECK(str(get(target(&x, 0, 0), "status"), "ok"));
    done(&x);
}

static void test_no_public_and_clamping(void)
{
    run x;
    setup();
    call_tool(&x, "{\"count\":9}", false);
    CHECK(ok_result(&x) && address_free(&x));
    CHECK(str(get(data(&x), "public_target"), "not_configured"));
    CHECK_EQ_INT(yyjson_mut_arr_size(get(iface(&x, 0), "targets")), 1); /* the gateway only */
    CHECK_EQ_INT(fk.echoes, 10);                                         /* clamped to 5, x 2 */
    CHECK_EQ_INT(u(get(yyjson_mut_arr_get(get(x.call.structured, "clamped"), 0), "used")), 5);
    done(&x);
    setup();
    call_tool(&x, "{\"count\":0}", false);
    CHECK(ok_result(&x) && fk.echoes == 2);
    done(&x);
    setup();
    call_tool(&x, "{\"count\":\"4\"}", false);                          /* wrong type: a tool error */
    CHECK(x.st == WP_OK && x.call.is_error && fk.opens == 0);
    done(&x);
}

static void test_deadline(void)
{
    run x;
    size_t k;
    setup();
    fk.ng = 0;
    for (k = 0; k < IFACES_MAX; k++) {
        char alias[16];
        (void)snprintf(alias, sizeof alias, "Eth %u", (unsigned)k);
        add_iface(alias, PING_IPV4, true, (uint8_t)(1u + k));
    }
    fk.echo_us = 1000000u; /* every request takes its whole timeout */
    for (k = 0; k < IFACES_MAX; k++) fk.lose[k][0] = fk.lose[k][1] = 5;
    call_tool(&x, "{\"count\":5}", true);
    CHECK(ok_result(&x) && address_free(&x));
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "interfaces")), 4);
    CHECK_EQ_INT(u(get(data(&x), "interfaces_not_tested")), 2);
    CHECK(yyjson_mut_is_true(get(data(&x), "deadline_reached")));
    CHECK(fk.clock_us <= 10000000u);                                     /* within 10 s */
    CHECK_EQ_INT(u(get(data(&x), "not_sent")), 40 - fk.echoes);
    for (k = 0; k < 4; k++) {                                            /* every series sent at least once */
        CHECK(u(get(target(&x, k, 0), "sent")) >= 1 && u(get(target(&x, k, 1), "sent")) >= 1);
        CHECK(str(get(target(&x, k, 0), "status"), "no_reply"));
    }
    CHECK(yyjson_mut_is_false(get(data(&x), "same_gateway")));           /* six different gateways */
    done(&x);
}

static void test_no_interface(void)
{
    run x;
    setup();
    fk.ng = 0;
    add_iface("Ethernet 3", PING_IPV6, true, 1); /* an IPv6 default route only */
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && address_free(&x));     /* a defined answer, not a tool error (owner) */
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "interfaces")), 0);
    CHECK_EQ_INT(yyjson_mut_arr_size(get(x.call.structured, "degraded")), 1);
    CHECK(fk.opens == 0 && fk.echoes == 0);
    done(&x);
    setup();
    fk.gw_status = WP_ERR_IO;                     /* the routing table refused */
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "interfaces")) == 0 && fk.echoes == 0);
    CHECK_EQ_INT(yyjson_mut_arr_size(get(x.call.structured, "degraded")), 1);
    done(&x);
}

static void test_interface_input(void)
{
    run x;
    setup();
    call_tool(&x, "{\"interface\":\"wi-fi 2\"}", true); /* A-Z case-insensitive, as Windows */
    CHECK(ok_result(&x) && address_free(&x));
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "interfaces")), 1);
    CHECK(str(get(iface(&x, 0), "alias"), "Wi-Fi 2"));
    CHECK(yyjson_mut_is_false(get(data(&x), "same_gateway")));   /* one interface: nothing shared */
    CHECK_EQ_INT(fk.echoes, 8);
    done(&x);
    setup();
    call_tool(&x, "{\"interface\":\"Bluetooth\"}", true);
    CHECK(x.st == WP_OK && x.call.is_error && address_free(&x));
    CHECK(strstr(x.call.error_text, "Ethernet 3, Wi-Fi 2") != NULL && fk.opens == 0);
    done(&x);
}

static void test_no_gateway_no_route_no_handle(void)
{
    run x;
    setup();
    fk.gw[1].has_gateway = false; /* Wi-Fi's default route is on-link */
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && address_free(&x));
    CHECK(str(get(target(&x, 1, 0), "status"), "no_gateway") && u(get(target(&x, 1, 0), "sent")) == 0);
    CHECK(is_null(get(target(&x, 1, 0), "loss_pct")));
    CHECK(str(get(target(&x, 1, 1), "status"), "ok"));          /* its public target still runs */
    CHECK_EQ_INT(fk.echoes, 12);
    done(&x);
    setup();
    fk.lookup_elsewhere = true;
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x) && address_free(&x) && fk.echoes == 0);
    CHECK(str(get(target(&x, 0, 0), "status"), "no_route") && str(get(target(&x, 1, 1), "status"), "no_route"));
    CHECK_EQ_INT(yyjson_mut_arr_size(get(x.call.structured, "degraded")), 1);
    done(&x);
    setup();
    fk.open_fails = true;
    call_tool(&x, "{}", true);
    CHECK(x.st == WP_OK && x.call.is_error && fk.echoes == 0 && strstr(x.call.error_text, "nothing was sent") != NULL);
    done(&x);
}

static void test_refused_without_ping_ops(void)
{
    run x;
    setup();
    arena_init(&x.a, 1u << 20);
    log_init(&x.log, LOG_ERROR);
    x.log.to_stderr = 0;
    tool_ctx_init(&x.ctx, &collector_ops_fake, &x.log); /* no gate, no ops: the service's state */
    memset(&x.call, 0, sizeof x.call);
    x.call.arena = &x.a;
    {
        yyjson_alc alc = json_arena_allocator(&x.a);
        x.call.doc = yyjson_mut_doc_new(&alc);
        x.call.args = yyjson_doc_get_root(yyjson_read_opts((char *)"{}", 2, 0, &alc, NULL));
    }
    x.call.log = &x.log;
    x.call.ctx = &x.ctx;
    fk.echoes = 0;
    x.st = tool_network_latency.handler(&x.call);
    CHECK(x.st == WP_OK && x.call.is_error && fk.echoes == 0);
    done(&x);
}

static void test_description(void)
{
    const char *d = tool_network_latency.description;
    CHECK(strstr(d, "steps of 25 %") != NULL && strstr(d, "repeat the call") != NULL);
    CHECK(strstr(d, "ok only when every request was answered") != NULL);
    CHECK(strstr(d, "No address is reported") != NULL);
    CHECK(strstr(d, "--enable-ping") != NULL);
}

int main(void)
{
    test_gate();
    test_all_answered();
    test_statuses();
    test_no_public_and_clamping();
    test_deadline();
    test_no_interface();
    test_interface_input();
    test_no_gateway_no_route_no_handle();
    test_refused_without_ping_ops();
    test_description();
    return CHECK_DONE();
}
