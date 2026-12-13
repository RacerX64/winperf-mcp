/* test_disknet.c - the pure parts of the disk and network collectors: building disk rows
 * from counter results, interface rates and the physical-interface filter, and address
 * scopes, TCP state names and address formatting for endpoints. */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/disk_counters.h"
#include "core/endpoints.h"
#include "core/netif.h"
#include "support/check.h"

static pdh_result results[DM_COUNT];
static pdh_item items[DM_COUNT][4]; /* static: 176 bytes each (C6262) */

static void item(disk_metric m, size_t i, const char *inst, double v, bool valid)
{
    pdh_item *it = &items[m][i];
    (void)snprintf(it->instance, sizeof it->instance, "%s", inst);
    it->value = v;
    it->valid = valid;
    if (results[m].count < i + 1u) results[m].count = i + 1u;
}

static void test_disk_table(void)
{
    arena a;
    disk_table t;
    size_t m;
    memset(results, 0, sizeof results);
    memset(items, 0, sizeof items);
    for (m = 0; m < DM_COUNT; m++) {
        results[m].ok = true;
        results[m].path = disk_counter_paths[m];
        results[m].items = items[m];
        item((disk_metric)m, 0, "0 C:", 1.0 + (double)m, true);
        item((disk_metric)m, 1, "_Total", 50.0, true);
        item((disk_metric)m, 2, "1 D: E:", 2.0, true);
    }
    items[DM_SEC_PER_WRITE][2].valid = false;   /* one value PDH marked invalid */
    item(DM_TRANSFERS, 3, "2", 7.0, true);      /* a disk only this counter names */
    results[DM_QUEUE].ok = false;               /* a refused counter */

    arena_init(&a, 1u << 20);
    CHECK(disk_table_build(results, &a, &t) == WP_OK);
    CHECK(t.count == 3 && t.has_total && t.total.value[DM_IDLE_PCT] == 50.0 && strcmp(t.total.name, "_Total") == 0);
    CHECK(strcmp(t.rows[0].name, "0 C:") == 0 && strcmp(t.rows[1].name, "1 D: E:") == 0 && strcmp(t.rows[2].name, "2") == 0);
    CHECK(t.rows[0].valid[DM_SEC_PER_TRANSFER] && t.rows[0].value[DM_READ_BYTES] == 1.0 + (double)DM_READ_BYTES);
    CHECK(!t.rows[1].valid[DM_SEC_PER_WRITE] && t.rows[1].valid[DM_SEC_PER_READ]);
    CHECK(!t.rows[0].valid[DM_QUEUE] && !t.rows[1].valid[DM_QUEUE]);
    CHECK(t.rows[2].valid[DM_TRANSFERS] && !t.rows[2].valid[DM_IDLE_PCT]);
    arena_free(&a);
}

static void test_netif(void)
{
    netif_row b, x;
    netif_list l;
    double rx = -1, tx = -1;
    memset(&b, 0, sizeof b);
    b.luid = 42; b.in_octets = 1000; b.out_octets = 500;
    b.hardware = true; b.connector = true;
    x = b;
    x.in_octets = 1000 + 3000000; x.out_octets = 500 + 100000;
    CHECK(netif_rate(&b, &x, 2000000u, &rx, &tx) && fabs(rx - 1500000.0) < 1e-6 && fabs(tx - 50000.0) < 1e-6);
    CHECK(!netif_rate(&b, &x, 0, &rx, &tx));            /* no time passed */
    x.in_octets = 10;
    CHECK(!netif_rate(&b, &x, 1000000u, &rx, &tx));     /* a counter went backwards: reset */
    CHECK(netif_is_physical(&b));
    b.filter = true;
    CHECK(!netif_is_physical(&b));                       /* a filter module's interface */
    b.filter = false; b.connector = false;
    CHECK(!netif_is_physical(&b));                       /* no physical adapter (a tunnel) */
    l.rows = &b; l.count = 1;
    CHECK(netif_find(&l, 42) == &b && netif_find(&l, 43) == NULL);
}

static void v4(uint8_t *a, int p, int q, int r, int s)
{
    memset(a, 0, 16);
    a[0] = (uint8_t)p; a[1] = (uint8_t)q; a[2] = (uint8_t)r; a[3] = (uint8_t)s;
}

static void test_scopes(void)
{
    static const struct { int a, b, c, d; ep_scope want; } cases4[] = {
        {0, 0, 0, 0, EP_SCOPE_UNSPECIFIED}, {127, 0, 0, 1, EP_SCOPE_LOOPBACK}, {10, 1, 2, 3, EP_SCOPE_PRIVATE},
        {172, 16, 0, 1, EP_SCOPE_PRIVATE}, {172, 31, 255, 1, EP_SCOPE_PRIVATE}, {172, 32, 0, 1, EP_SCOPE_PUBLIC},
        {192, 168, 1, 5, EP_SCOPE_PRIVATE}, {192, 169, 1, 5, EP_SCOPE_PUBLIC}, {100, 64, 0, 1, EP_SCOPE_PRIVATE},
        {100, 128, 0, 1, EP_SCOPE_PUBLIC}, {169, 254, 3, 4, EP_SCOPE_LINK_LOCAL}, {224, 0, 0, 251, EP_SCOPE_MULTICAST},
        {239, 255, 255, 250, EP_SCOPE_MULTICAST}, {255, 255, 255, 255, EP_SCOPE_MULTICAST}, {203, 0, 113, 9, EP_SCOPE_PUBLIC},
    };
    uint8_t a[16];
    size_t i;
    for (i = 0; i < sizeof cases4 / sizeof cases4[0]; i++) {
        v4(a, cases4[i].a, cases4[i].b, cases4[i].c, cases4[i].d);
        if (ep_address_scope(4, a) != cases4[i].want) {
            (void)fprintf(stderr, "scope case %u wrong\n", (unsigned)i);
            CHECK(0);
        }
    }
    memset(a, 0, 16);
    CHECK(ep_address_scope(6, a) == EP_SCOPE_UNSPECIFIED);
    a[15] = 1;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_LOOPBACK);
    memset(a, 0, 16); a[0] = 0xFE; a[1] = 0x80; a[15] = 7;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_LINK_LOCAL);
    a[0] = 0xFD; a[1] = 0x12;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_PRIVATE);
    a[0] = 0xFF; a[1] = 0x02;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_MULTICAST);
    a[0] = 0x26; a[1] = 0x06;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_PUBLIC);
    memset(a, 0, 16); a[10] = 0xFF; a[11] = 0xFF; a[12] = 192; a[13] = 168; a[14] = 1; a[15] = 1;
    CHECK(ep_address_scope(6, a) == EP_SCOPE_PRIVATE);    /* ::ffff:192.168.1.1 judged as IPv4 */
}

static void test_names_and_format(void)
{
    uint8_t a[16];
    char buf[64];
    CHECK(strcmp(ep_tcp_state_name(5), "ESTABLISHED") == 0 && strcmp(ep_tcp_state_name(2), "LISTEN") == 0);
    CHECK(strcmp(ep_tcp_state_name(12), "DELETE_TCB") == 0 && strcmp(ep_tcp_state_name(1), "CLOSED") == 0);
    CHECK(ep_tcp_state_name(0) == NULL && ep_tcp_state_name(13) == NULL);
    v4(a, 192, 168, 1, 5);
    ep_format_address(buf, sizeof buf, 4, a, 50123);
    CHECK(strcmp(buf, "192.168.1.5:50123") == 0);
    memset(a, 0, 16); a[0] = 0xFE; a[1] = 0x80; a[15] = 1;
    ep_format_address(buf, sizeof buf, 6, a, 443);
    CHECK(strcmp(buf, "[fe80:0:0:0:0:0:0:1]:443") == 0);
}

int main(void)
{
    test_disk_table();
    test_netif();
    test_scopes();
    test_names_and_format();
    return CHECK_DONE();
}
