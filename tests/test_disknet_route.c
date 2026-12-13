/*
 * test_disknet_route.c - disk_net_activity's default_route, default_route_elsewhere and
 * speed_duplex (tools/disknet_route.c; Phase 10 item 1, owner's A1-A3 and B1, 2026-12-04), on
 * fake interfaces, a fake routing answer and fake driver settings:
 *  - the preferred route marked with its metric, a row without a default route null; a tie with
 *    Windows' pick (tied on both, preferred on one), a tie unsettled (a reason per family), no
 *    IPv6 default route (ipv6 null, no entry);
 *  - a preferred route on an unlisted interface (a VPN) named in default_route_elsewhere, its
 *    alias as read; the routing table refused: nulls and one degraded[] entry;
 *  - speed_duplex: auto with 2.5 Gbps offered, forced 100, a value not in the table, no such
 *    setting (null, no entry), an unreadable key (null with an entry); null on Wi-Fi rows,
 *    whose driver is never asked.
 *  - driver (Phase 10 item 6a, owner's A1): Realtek's provider, version, its four numbers, date and
 *    last install; a version that is not four numbers (parts null); a property absent (that field
 *    null); no device (null, no entry); the device list refused and a property refused (null with
 *    an entry).
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/disknet_parts.h"
#include "tools/tool_ctx.h"

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    envelope env;
} run;

static netif_row r0[3], r1[3];
static netif_list n0, n1;
static netroute_entry entries[4];

#define LUID_ETH 100u
#define LUID_WIFI 101u
#define LUID_VPN 102u

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return o != NULL ? yyjson_mut_obj_get(o, k) : NULL; }
static bool is_null(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_null(v); }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }
static long long u(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_int(v) ? (long long)yyjson_mut_get_uint(v) : -1; }

static void put_row(size_t i, uint64_t luid, const char *alias, uint32_t type, bool physical, uint8_t guid_byte)
{
    netif_row *a = &r0[i];
    memset(a, 0, sizeof *a);
    a->luid = luid;
    (void)snprintf(a->alias, sizeof a->alias, "%s", alias);
    (void)snprintf(a->description, sizeof a->description, "%s adapter", alias);
    a->type = type;
    a->hardware = a->connector = physical;
    a->oper_status = 1u;
    a->rx_link_bps = a->tx_link_bps = 100000000u;
    memset(a->guid, guid_byte, sizeof a->guid);
    r1[i] = *a;
}

/* Ethernet (wired), Wi-Fi, and a VPN that is not a physical interface. */
static void setup(void)
{
    fake_reset();
    put_row(0, LUID_ETH, "Ethernet 3", 6u, true, 0xE0);
    put_row(1, LUID_WIFI, "Wi-Fi 2", 71u, true, 0xA0);
    put_row(2, LUID_VPN, "Corp VPN", 53u, false, 0xB0);
    n0.rows = r0; n0.count = 3; n0.steady_us = 1000000u;
    n1.rows = r1; n1.count = 3; n1.steady_us = 3000000u;
    fake.routes.entries = entries;
}

static void route_t(size_t i, uint64_t luid, uint8_t fam, uint64_t metric, bool preferred, bool tied)
{
    entries[i].luid = luid;
    entries[i].family = fam;
    entries[i].metric = metric;
    entries[i].preferred = preferred;
    entries[i].tied = tied;
    if (fake.routes.count < i + 1u) fake.routes.count = i + 1u;
}

static void route(size_t i, uint64_t luid, uint8_t fam, uint64_t metric, bool preferred)
{
    route_t(i, luid, fam, metric, preferred, false);
}

static void start(run *x)
{
    yyjson_alc alc;
    arena_init(&x->a, 4u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    CHECK(envelope_begin(&x->env, &x->call, "disk_net_activity") == WP_OK);
    CHECK(dn_add_interfaces(&x->call, &x->env, &x->ctx, &n0, &n1, WP_OK) == WP_OK);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *row(run *x, size_t i) { return yyjson_mut_arr_get(get(x->env.data, "interfaces"), i); }

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(x->env.degraded, i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) return yyjson_mut_get_str(get(e, "reason"));
        }
    }
    return NULL;
}

/* The owner's PC as Antigravity read it on 2026-12-04: Wi-Fi 30 preferred, Ethernet 35. */
static void test_preferred(void)
{
    run x;
    yyjson_mut_val *eth, *wifi, *el;
    setup();
    route(0, LUID_ETH, NETROUTE_IPV4, 35u, false);
    route(1, LUID_WIFI, NETROUTE_IPV4, 30u, true);
    start(&x);
    CHECK_EQ_INT(yyjson_mut_arr_size(get(x.env.data, "interfaces")), 2); /* the VPN is not a row */
    eth = get(row(&x, 0), "default_route");
    wifi = get(row(&x, 1), "default_route");
    CHECK(yyjson_mut_is_false(get(get(eth, "ipv4"), "preferred")));
    CHECK_EQ_INT(u(get(get(eth, "ipv4"), "metric")), 35);
    CHECK(is_null(get(eth, "ipv6")));
    CHECK(yyjson_mut_is_true(get(get(wifi, "ipv4"), "preferred")));
    CHECK_EQ_INT(u(get(get(wifi, "ipv4"), "metric")), 30);
    el = get(x.env.data, "default_route_elsewhere");
    CHECK(is_null(get(el, "ipv4")) && is_null(get(el, "ipv6")));
    CHECK_EQ_INT(fake.routes_calls, 1); /* read once per call */
    CHECK(degraded_for(&x, "interfaces.default_route") == NULL); /* (the Wi-Fi row's own entry aside) */
    done(&x);
}

static void test_no_route_and_tie(void)
{
    run x;
    yyjson_mut_val *e4, *w4;
    setup(); /* the owner's PC at 14:48: a tie at 35, Windows picked Ethernet 3; no IPv6 route */
    route_t(0, LUID_ETH, NETROUTE_IPV4, 35u, true, true);
    route_t(1, LUID_WIFI, NETROUTE_IPV4, 35u, false, true);
    fake.routes.ties[0].outcome = NETROUTE_TIE_PICKED;
    start(&x);
    e4 = get(get(row(&x, 0), "default_route"), "ipv4");
    w4 = get(get(row(&x, 1), "default_route"), "ipv4");
    CHECK(yyjson_mut_is_true(get(e4, "preferred")) && yyjson_mut_is_true(get(e4, "tied")));
    CHECK(yyjson_mut_is_false(get(w4, "preferred")) && yyjson_mut_is_true(get(w4, "tied")));
    CHECK(is_null(get(get(row(&x, 0), "default_route"), "ipv6"))); /* no IPv6 route: null, */
    CHECK(degraded_for(&x, "interfaces.default_route.ipv6.preferred") == NULL); /* no entry */
    CHECK(degraded_for(&x, "interfaces.default_route.ipv4.preferred") == NULL);
    done(&x);

    setup(); /* the same tie, the lookup failed: none preferred, one reason */
    route_t(0, LUID_ETH, NETROUTE_IPV4, 35u, false, true);
    route_t(1, LUID_WIFI, NETROUTE_IPV4, 35u, false, true);
    fake.routes.ties[0].outcome = NETROUTE_TIE_FAILED;
    fake.routes.ties[0].error = 1231u;
    start(&x);
    CHECK(yyjson_mut_is_false(get(get(get(row(&x, 0), "default_route"), "ipv4"), "preferred")));
    CHECK(yyjson_mut_is_false(get(get(get(row(&x, 1), "default_route"), "ipv4"), "preferred")));
    {
        const char *reason = degraded_for(&x, "interfaces.default_route.ipv4.preferred");
        CHECK(reason != NULL && strstr(reason, "1231") != NULL);
    }
    CHECK(is_null(get(get(x.env.data, "default_route_elsewhere"), "ipv4"))); /* nothing preferred */
    done(&x);

    setup(); /* Windows named an interface outside the tie */
    route_t(0, LUID_ETH, NETROUTE_IPV4, 35u, false, true);
    route_t(1, LUID_WIFI, NETROUTE_IPV4, 35u, false, true);
    fake.routes.ties[0].outcome = NETROUTE_TIE_OUTSIDE;
    start(&x);
    {
        const char *reason = degraded_for(&x, "interfaces.default_route.ipv4.preferred");
        CHECK(reason != NULL && strstr(reason, "outside") != NULL);
    }
    done(&x);
    setup(); /* no default route at all: every row null */
    start(&x);
    CHECK(is_null(get(row(&x, 0), "default_route")) && is_null(get(row(&x, 1), "default_route")));
    done(&x);
}

static void test_elsewhere(void)
{
    run x;
    yyjson_mut_val *el;
    setup();
    route(0, LUID_VPN, NETROUTE_IPV4, 2u, true);
    route(1, LUID_WIFI, NETROUTE_IPV4, 30u, false);
    route(2, LUID_WIFI, NETROUTE_IPV6, 30u, true);
    start(&x);
    el = get(x.env.data, "default_route_elsewhere");
    CHECK(str(get(el, "ipv4"), "Corp VPN"));
    CHECK(is_null(get(el, "ipv6")));
    CHECK(yyjson_mut_is_false(get(get(get(row(&x, 1), "default_route"), "ipv4"), "preferred")));
    done(&x);
}

static void test_route_refused(void)
{
    run x;
    const char *reason;
    setup();
    fake.routes_status = WP_ERR_IO;
    fake.routes.error = 5u;
    fake.routes.failed_call = "GetIpForwardTable2";
    start(&x);
    CHECK(is_null(get(row(&x, 0), "default_route")) && is_null(get(row(&x, 1), "default_route")));
    CHECK(is_null(get(x.env.data, "default_route_elsewhere")));
    reason = degraded_for(&x, "interfaces.default_route");
    CHECK(reason != NULL && strstr(reason, "GetIpForwardTable2") != NULL && strstr(reason, "error 5") != NULL);
    done(&x);
}

static void sd_list(sd_raw *r, const char *setting)
{
    static const char *const list[] = {"0", "1", "2", "3", "4", "6", "2500"};
    size_t i;
    memset(r, 0, sizeof *r);
    r->has_keyword = true;
    if (setting != NULL) {
        r->has_setting = true;
        (void)snprintf(r->setting, sizeof r->setting, "%s", setting);
    }
    for (i = 0; i < sizeof list / sizeof list[0]; i++) {
        (void)snprintf(r->offered[r->offered_count++], sizeof r->offered[0], "%s", list[i]);
    }
}

static void use_sd(const sd_raw *r)
{
    memset(fake.sd[0].guid, 0xE0, 16);
    fake.sd[0].raw = *r;
    fake.sd_count = 1;
}

static void test_speed_duplex(void)
{
    run x;
    sd_raw r;
    yyjson_mut_val *sd;
    const char *reason;

    setup(); /* auto, 2.5 Gbps offered */
    sd_list(&r, "0");
    use_sd(&r);
    start(&x);
    sd = get(row(&x, 0), "speed_duplex");
    CHECK(str(get(sd, "setting"), "auto"));
    CHECK(is_null(get(sd, "setting_mbps")) && is_null(get(sd, "setting_duplex")));
    CHECK_EQ_INT(u(get(sd, "max_offered_mbps")), 2500);
    CHECK_EQ_INT(u(get(sd, "offered_unrecognised")), 0);
    CHECK(is_null(get(row(&x, 1), "speed_duplex"))); /* Wi-Fi: null, driver not asked */
    CHECK_EQ_INT(fake.sd_calls, 1);
    CHECK(degraded_for(&x, "interfaces.speed_duplex") == NULL);
    done(&x);

    setup(); /* forced 100 Mbps full duplex */
    sd_list(&r, "4");
    use_sd(&r);
    start(&x);
    sd = get(row(&x, 0), "speed_duplex");
    CHECK(str(get(sd, "setting"), "forced"));
    CHECK_EQ_INT(u(get(sd, "setting_mbps")), 100);
    CHECK(str(get(sd, "setting_duplex"), "full"));
    done(&x);

    setup(); /* a value not in the table, set and offered */
    sd_list(&r, "77");
    (void)snprintf(r.offered[r.offered_count++], sizeof r.offered[0], "%s", "77");
    use_sd(&r);
    start(&x);
    sd = get(row(&x, 0), "speed_duplex");
    CHECK(str(get(sd, "setting"), "unrecognised"));
    CHECK(is_null(get(sd, "setting_mbps")));
    CHECK_EQ_INT(u(get(sd, "offered_unrecognised")), 1);
    done(&x);

    setup(); /* no such setting: null, no degraded[] entry */
    start(&x);
    CHECK(is_null(get(row(&x, 0), "speed_duplex")));
    CHECK(degraded_for(&x, "interfaces.speed_duplex") == NULL);
    done(&x);

    setup(); /* an unreadable key: null with a reason */
    memset(&r, 0, sizeof r);
    r.state = SD_UNREADABLE;
    r.error = 5u;
    r.failed_call = "CM_Open_DevNode_Key";
    use_sd(&r);
    start(&x);
    CHECK(is_null(get(row(&x, 0), "speed_duplex")));
    reason = degraded_for(&x, "interfaces.speed_duplex");
    CHECK(reason != NULL && strstr(reason, "CM_Open_DevNode_Key") != NULL);
    done(&x);
}

/* 2026-04-07 and 2026-08-22T14:36:34.233Z as FILETIMEs (100 ns since 1601-01-01 UTC). */
#define FT_2026_04_07 134199936000000000ull
#define FT_INSTALL 134318829942330000ull

static void use_driver(const char *provider, const char *version)
{
    dd_info *d = &fake.dd[0].info;
    memset(fake.dd[0].guid, 0xE0, 16);
    memset(d, 0, sizeof *d);
    d->state = DD_FOUND;
    (void)snprintf(d->provider, sizeof d->provider, "%s", provider);
    (void)snprintf(d->version, sizeof d->version, "%s", version);
    d->driver_date = FT_2026_04_07;
    d->install_date = FT_INSTALL;
    fake.dd_count = 1;
}

static void test_driver(void)
{
    run x;
    yyjson_mut_val *dr, *parts;
    const char *reason;

    setup();
    use_driver("Realtek", "10.80.20.407");
    start(&x);
    dr = get(row(&x, 0), "driver");
    CHECK(str(get(dr, "provider"), "Realtek") && str(get(dr, "version"), "10.80.20.407"));
    parts = get(dr, "version_parts");
    CHECK(parts != NULL && yyjson_mut_arr_size(parts) == 4u);
    CHECK_EQ_INT(u(yyjson_mut_arr_get(parts, 1)), 80);
    CHECK_EQ_INT(u(yyjson_mut_arr_get(parts, 3)), 407);
    CHECK(str(get(dr, "date"), "2026-04-07"));
    CHECK(str(get(dr, "installed_utc"), "2026-08-22T14:36:34.233Z"));
    CHECK(is_null(get(row(&x, 1), "driver")));     /* Wi-Fi: no device in the fake */
    CHECK(degraded_for(&x, "interfaces.driver") == NULL);
    CHECK_EQ_INT(fake.dd_calls, 2);               /* every physical row is asked, wired or not */
    done(&x);

    setup(); /* not four numbers: the text kept, the parts null; an absent date: null */
    use_driver("Contoso", "5.1 beta");
    fake.dd[0].info.outcome[DD_P_DATE] = DD_ABSENT;
    fake.dd[0].info.driver_date = 0u;
    start(&x);
    dr = get(row(&x, 0), "driver");
    CHECK(str(get(dr, "version"), "5.1 beta") && is_null(get(dr, "version_parts")) && is_null(get(dr, "date")));
    CHECK(degraded_for(&x, "interfaces.driver") == NULL);
    done(&x);

    setup(); /* the provider absent: that field null, the rest kept */
    use_driver("", "10.80.20.407");
    fake.dd[0].info.outcome[DD_P_PROVIDER] = DD_ABSENT;
    start(&x);
    dr = get(row(&x, 0), "driver");
    CHECK(is_null(get(dr, "provider")) && str(get(dr, "version"), "10.80.20.407"));
    done(&x);

    setup(); /* the device list refused: null with a reason */
    fake.dd_default.state = DD_UNREADABLE;
    fake.dd_default.failed_call = "CM_Get_Device_ID_ListW";
    fake.dd_default.list_error = 5u;
    start(&x);
    CHECK(is_null(get(row(&x, 0), "driver")));
    reason = degraded_for(&x, "interfaces.driver");
    CHECK(reason != NULL && strstr(reason, "CM_Get_Device_ID_ListW") != NULL && strstr(reason, "error 5") != NULL);
    done(&x);

    setup(); /* found, but the install date refused: null with a reason naming the property */
    use_driver("Realtek", "10.80.20.407");
    fake.dd[0].info.outcome[DD_P_INSTALL] = DD_FAILED;
    fake.dd[0].info.error[DD_P_INSTALL] = 5u;
    start(&x);
    CHECK(is_null(get(row(&x, 0), "driver")));
    reason = degraded_for(&x, "interfaces.driver");
    CHECK(reason != NULL && strstr(reason, "InstallDate") != NULL);
    done(&x);
}

int main(void)
{
    test_preferred();
    test_no_route_and_tie();
    test_elsewhere();
    test_route_refused();
    test_speed_duplex();
    test_driver();
    return CHECK_DONE();
}
