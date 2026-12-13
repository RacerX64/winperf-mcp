/*
 * test_dump_ping.c - `--dump ping`'s run (cli/dump_ping_run.c) against fake ops (Phase 11 item
 * 1a, build\p11-batch1.md): the target is required and must be a literal (a name never reaches
 * the parser); the limits clamp; the 60 s cap stops the run; a lookup that lands on another
 * interface skips the bound series; mode=lookups opens nothing and sends nothing; and no
 * address reaches the output. The fake's addresses are documentation addresses (RFC 5737,
 * RFC 3849), each searched for in the printed JSON.
 */
#include <string.h>

#include <yyjson.h>

#include "cli/dump_ping.h"
#include "support/check.h"

/* ---- the fake ---------------------------------------------------------------------------- */

static struct {
    uint64_t clock_us;
    uint64_t echo_cost_us;    /* how far the clock moves per echo */
    bool lookup_elsewhere;    /* source_for returns a route on another interface */
    int parse_calls, open_calls, echo_calls, lookup_calls;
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

static wp_status f_parse(const char *text, ping_addr *out, uint32_t *error)
{
    fk.parse_calls++;
    *error = 0;
    memset(out, 0, sizeof *out);
    if (strcmp(text, "203.0.113.77") == 0) {
        *out = v4(203, 0, 113, 77);
        return WP_OK;
    }
    if (strcmp(text, "2001:db8::77") == 0) {
        out->family = PING_IPV6;
        out->bytes[0] = 0x20;
        out->bytes[1] = 0x01;
        out->bytes[2] = 0x0d;
        out->bytes[3] = 0xb8;
        out->bytes[15] = 0x77;
        return WP_OK;
    }
    return WP_ERR_INVALID;
}

static void gw(ping_gateway *g, uint64_t luid, uint8_t family, const char *alias, bool has, ping_addr a)
{
    memset(g, 0, sizeof *g);
    g->luid = luid;
    g->family = family;
    g->routes = 1;
    g->has_gateway = has;
    g->gateway = a;
    (void)memcpy(g->alias, alias, strlen(alias) + 1u); /* the fake's aliases are short */
}

/* Two IPv4 interfaces behind one router, an IPv4 interface with an on-link default route, and
 * one IPv6 interface. */
static wp_status f_gateways(arena *a, ping_gateway **out, size_t *count, uint32_t *error)
{
    ping_gateway *g = arena_alloc(a, 4 * sizeof g[0]);
    ping_addr none;
    if (g == NULL) return WP_ERR_NOMEM;
    memset(&none, 0, sizeof none);
    gw(&g[0], 101, PING_IPV4, "Ethernet 3", true, v4(198, 51, 100, 1));
    gw(&g[1], 102, PING_IPV4, "Wi-Fi 2", true, v4(198, 51, 100, 1));
    gw(&g[2], 103, PING_IPV4, "VPN", false, none);
    gw(&g[3], 104, PING_IPV6, "Ethernet 3", true, none);
    g[3].gateway.family = PING_IPV6;
    *out = g;
    *count = 4;
    *error = 0;
    return WP_OK;
}

static wp_status f_source(uint64_t luid, const ping_addr *dest, ping_addr *src, uint64_t *route_luid, uint32_t *error)
{
    fk.lookup_calls++;
    *error = 0;
    *src = dest->family == PING_IPV4 ? v4(198, 51, 100, (uint8_t)(20u + luid % 100u)) : *dest;
    *route_luid = fk.lookup_elsewhere ? luid + 1u : luid;
    return WP_OK;
}

static wp_status f_open(uint8_t family, void **handle, uint32_t *error)
{
    static int h4, h6;
    fk.open_calls++;
    *error = 0;
    *handle = family == PING_IPV4 ? (void *)&h4 : (void *)&h6;
    return WP_OK;
}

static void f_close(void *handle)
{
    (void)handle;
}

/* Replies from the target in 12 ms, except that unbound requests to "public" time out. */
static void f_echo(void *handle, const ping_addr *src, const ping_addr *dest, uint32_t timeout_ms, ping_echo *out)
{
    (void)handle;
    fk.echo_calls++;
    memset(out, 0, sizeof *out);
    fk.clock_us += fk.echo_cost_us;
    if (src == NULL && dest->bytes[0] == 203) {
        out->status = PING_IP_REQ_TIMED_OUT;
        out->call_us = (uint64_t)timeout_ms * 1000u;
        return;
    }
    out->replied = true;
    out->from_target = true;
    out->rtt_ms = 12;
    out->call_us = 12000;
}

static uint64_t f_now(void)
{
    return fk.clock_us;
}

static void f_sleep(uint32_t ms)
{
    fk.clock_us += (uint64_t)ms * 1000u;
}

static const ping_ops fake = {f_parse, f_gateways, f_source, f_open, f_close, f_echo, f_now, f_sleep};

/* ---- running the dump -------------------------------------------------------------------- */

typedef struct result {
    wp_status st;
    char error[256];
    char *text; /* the whole output as JSON, in the arena */
    yyjson_doc *doc;
} result;

static void run_dump(arena *a, int argc, char **argv, result *r)
{
    yyjson_alc alc = json_arena_allocator(a);
    dump_ctx ctx;
    size_t len = 0;

    memset(r, 0, sizeof *r);
    memset(&ctx, 0, sizeof ctx);
    fk.parse_calls = fk.open_calls = fk.echo_calls = fk.lookup_calls = 0;
    ctx.arena = a;
    r->st = dump_parse_args(argc, argv, a, &ctx.args);
    CHECK(r->st == WP_OK);
    CHECK(dump_check_keys(ctx.args, ping_keys, ping_key_count));
    ctx.doc = yyjson_mut_doc_new(&alc);
    ctx.root = yyjson_mut_obj(ctx.doc);
    ctx.clamped = yyjson_mut_arr(ctx.doc);
    ctx.degraded = yyjson_mut_arr(ctx.doc);
    yyjson_mut_doc_set_root(ctx.doc, ctx.root);
    r->st = dump_ping_run(&ctx, &fake);
    (void)memcpy(r->error, ctx.error, sizeof r->error);
    (void)yyjson_mut_obj_add_val(ctx.doc, ctx.root, "clamped", ctx.clamped);
    r->text = yyjson_mut_write_opts(ctx.doc, 0, &alc, &len, NULL);
    r->doc = r->text != NULL ? yyjson_read_opts(r->text, len, 0, &alc, NULL) : NULL;
}

static yyjson_val *at(const result *r, const char *ptr)
{
    return r->doc != NULL ? yyjson_doc_ptr_get(r->doc, ptr) : NULL;
}

/* No address of the fake, in any spelling the code could produce, appears in the output. */
static bool address_free(const result *r)
{
    static const char *const bad[] = {"203.0.113", "198.51.100", "2001:db8", "2001:0db8", "db8::"};
    size_t i;
    if (r->text == NULL) return false;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        if (strstr(r->text, bad[i]) != NULL) return false;
    }
    return true;
}

/* ---- the cases --------------------------------------------------------------------------- */

static void test_target_required_and_literal(void)
{
    arena a;
    result r;
    char a0[] = "count=2", a1[] = "target=example.com", a2[] = "target=192.0.2.1.example", a3[] = "target=10.0.0.300x";
    char *none[] = {a0}, *name[] = {a1}, *mixed[] = {a2}, *junk[] = {a3};

    arena_init(&a, 1u << 20);
    run_dump(&a, 1, none, &r);
    CHECK(r.st == WP_ERR_INVALID && strstr(r.error, "required") != NULL && fk.parse_calls == 0);
    run_dump(&a, 1, name, &r);
    CHECK(r.st == WP_ERR_INVALID && strstr(r.error, "never looked up") != NULL);
    CHECK(fk.parse_calls == 0); /* a name never reaches the parser */
    run_dump(&a, 1, mixed, &r);
    CHECK(r.st == WP_ERR_INVALID && fk.parse_calls == 0);
    run_dump(&a, 1, junk, &r);
    CHECK(r.st == WP_ERR_INVALID && fk.parse_calls == 0);
    CHECK(strstr(r.error, "example") == NULL); /* the refused text is not echoed */
    arena_free(&a);
}

static void test_full_run(void)
{
    arena a;
    result r;
    char a0[] = "target=203.0.113.77", a1[] = "count=3";
    char *argv[] = {a0, a1};

    arena_init(&a, 1u << 20);
    fk.clock_us = 0;
    fk.echo_cost_us = 12000;
    fk.lookup_elsewhere = false;
    run_dump(&a, 2, argv, &r);
    CHECK(r.st == WP_OK && r.doc != NULL);
    CHECK(address_free(&r));
    CHECK(yyjson_equals_str(at(&r, "/target_family"), "ipv4"));
    CHECK(yyjson_arr_size(at(&r, "/interfaces")) == 3);         /* the IPv4 three */
    CHECK(yyjson_get_uint(at(&r, "/other_family_interfaces")) == 1);
    CHECK(fk.open_calls == 2);                                    /* both families tried */
    CHECK(yyjson_get_bool(at(&r, "/open/ipv4/ok")) && yyjson_get_bool(at(&r, "/open/ipv6/ok")));
    CHECK(yyjson_equals_str(at(&r, "/interfaces/0/alias"), "Ethernet 3"));
    CHECK(yyjson_get_bool(at(&r, "/interfaces/0/gateway_shared")));  /* same router as Wi-Fi 2 */
    CHECK(!yyjson_get_bool(at(&r, "/interfaces/2/gateway_shared")));
    CHECK(yyjson_arr_size(at(&r, "/interfaces/0/series")) == 4);
    CHECK(yyjson_equals_str(at(&r, "/interfaces/0/series/0/target"), "gateway"));
    CHECK(yyjson_equals_str(at(&r, "/interfaces/0/series/0/mode"), "bound"));
    CHECK(yyjson_get_uint(at(&r, "/interfaces/0/series/0/stats/received")) == 3);
    CHECK(yyjson_get_real(at(&r, "/interfaces/0/series/0/stats/median_ms")) == 12.0);
    /* unbound to public: every request timed out */
    CHECK(yyjson_equals_str(at(&r, "/interfaces/0/series/3/echoes/0/status"), "timed_out"));
    CHECK(yyjson_get_real(at(&r, "/interfaces/0/series/3/stats/loss_pct")) == 100.0);
    CHECK(yyjson_is_null(at(&r, "/interfaces/0/series/3/stats/min_ms")));
    /* the on-link interface: no gateway series, public series sent */
    CHECK(yyjson_is_null(at(&r, "/interfaces/2/source_lookup/gateway")));
    CHECK(at(&r, "/interfaces/2/series/0/skipped") != NULL && at(&r, "/interfaces/2/series/1/skipped") != NULL);
    CHECK(at(&r, "/interfaces/2/series/2/skipped") == NULL);
    CHECK(yyjson_get_bool(at(&r, "/interfaces/0/source_lookup/public/route_on_interface")));
    CHECK(!yyjson_get_bool(at(&r, "/stopped_at_cap")));
    arena_free(&a);
}

static void test_limits_and_cap(void)
{
    arena a;
    result r;
    char a0[] = "target=203.0.113.77", a1[] = "count=50", a2[] = "timeout_ms=5000", a3[] = "interval_ms=0";
    char *argv[] = {a0, a1, a2, a3};

    arena_init(&a, 1u << 20);
    fk.clock_us = 0;
    fk.echo_cost_us = 5u * 1000000u; /* every request takes 5 s: the cap must stop the run */
    fk.lookup_elsewhere = false;
    run_dump(&a, 4, argv, &r);
    CHECK(r.st == WP_OK && address_free(&r));
    CHECK(yyjson_arr_size(at(&r, "/clamped")) == 2);       /* count to 10, timeout_ms to 2000 */
    CHECK(yyjson_get_uint(at(&r, "/clamped/0/used")) == 10);
    CHECK(yyjson_get_bool(at(&r, "/stopped_at_cap")));
    CHECK(fk.echo_calls > 0 && fk.echo_calls <= 12);       /* 60 s / 5 s, less the last timeout */
    CHECK(fk.clock_us <= DUMP_PING_RUN_CAP_US);
    CHECK(at(&r, "/interfaces/2/series/3/skipped") != NULL);
    arena_free(&a);
}

static void test_lookup_elsewhere(void)
{
    arena a;
    result r;
    char a0[] = "target=203.0.113.77", a1[] = "count=1";
    char *argv[] = {a0, a1};

    arena_init(&a, 1u << 20);
    fk.clock_us = 0;
    fk.echo_cost_us = 1000;
    fk.lookup_elsewhere = true;
    run_dump(&a, 2, argv, &r);
    CHECK(r.st == WP_OK && address_free(&r));
    CHECK(!yyjson_get_bool(at(&r, "/interfaces/0/source_lookup/public/route_on_interface")));
    CHECK(at(&r, "/interfaces/0/series/0/skipped") != NULL && at(&r, "/interfaces/0/series/2/skipped") != NULL);
    CHECK(at(&r, "/interfaces/0/series/3/skipped") == NULL); /* unbound still sent */
    arena_free(&a);
}

static void test_lookups_mode(void)
{
    arena a;
    result r;
    char a0[] = "target=2001:db8::77", a1[] = "mode=lookups", a2[] = "calls=5";
    char *argv[] = {a0, a1, a2};

    arena_init(&a, 1u << 20);
    fk.clock_us = 0;
    fk.lookup_elsewhere = false;
    run_dump(&a, 3, argv, &r);
    CHECK(r.st == WP_OK && address_free(&r));
    CHECK(fk.open_calls == 0 && fk.echo_calls == 0);         /* nothing opened, nothing sent */
    CHECK(yyjson_equals_str(at(&r, "/target_family"), "ipv6"));
    CHECK(yyjson_arr_size(at(&r, "/interfaces")) == 1);
    CHECK(yyjson_get_uint(at(&r, "/interfaces/0/public/calls")) == 5);
    CHECK(yyjson_get_uint(at(&r, "/interfaces/0/public/route_on_interface")) == 5);
    CHECK(fk.lookup_calls == 10);                            /* gateway and public, 5 each */
    CHECK(at(&r, "/open") == NULL);
    arena_free(&a);
}

int main(void)
{
    test_target_required_and_literal();
    test_full_run();
    test_limits_and_cap();
    test_lookup_elsewhere();
    test_lookups_mode();
    return CHECK_DONE();
}
