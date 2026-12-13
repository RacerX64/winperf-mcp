/* test_cpu_cores.c - building the per-core table from synthetic PDH results. */
#include <string.h>

#include "core/arena.h"
#include "core/cpu_cores.h"
#include "support/check.h"

static void test_parse_instance(void)
{
    uint32_t g = 99, n = 99;
    CHECK(cpu_core_parse_instance("0,5", &g, &n) && g == 0 && n == 5);
    CHECK(cpu_core_parse_instance("1,63", &g, &n) && g == 1 && n == 63);
    CHECK(!cpu_core_parse_instance("_Total", &g, &n));
    CHECK(!cpu_core_parse_instance("0,_Total", &g, &n));   /* a group total */
    CHECK(!cpu_core_parse_instance("", &g, &n));
    CHECK(!cpu_core_parse_instance("3", &g, &n));
    CHECK(!cpu_core_parse_instance("0,5x", &g, &n));
    CHECK(!cpu_core_parse_instance(",5", &g, &n));
    CHECK(!cpu_core_parse_instance("1234567890,1", &g, &n)); /* more than 9 digits */
}

/* A fake result set: every counter has the same instances, in a shuffled order.
 *
 * C note: about 20 KB since Phase 4 (each pdh_item holds a 160-byte instance name), too
 * big for a local variable: /analyze warns above 16 KB of stack (C6262). The tests declare
 * it `static` inside the function instead, which gives it a fixed place in memory for the
 * whole run rather than space on the stack; fake_init clears it at the start of each test. */
typedef struct fake {
    pdh_result r[CM_COUNT];
    pdh_item items[CM_COUNT][8];
} fake;

static void set_item(fake *f, core_metric m, size_t i, const char *inst, double v, bool valid)
{
    pdh_item *it = &f->items[m][i];
    (void)snprintf(it->instance, sizeof it->instance, "%s", inst);
    it->value = v;
    it->valid = valid;
    if (f->r[m].count < i + 1u) {
        f->r[m].count = i + 1u;
    }
}

static void fake_init(fake *f)
{
    size_t m;
    memset(f, 0, sizeof *f);
    for (m = 0; m < CM_COUNT; m++) {
        f->r[m].ok = true;
        f->r[m].path = cpu_core_paths[m];
        f->r[m].items = f->items[m];
    }
}

static void test_build(void)
{
    static fake f;
    arena a;
    core_table t;
    size_t m;

    fake_init(&f);
    for (m = 0; m < CM_COUNT; m++) {
        /* order differs from sorted order on purpose; group totals mixed in */
        set_item(&f, (core_metric)m, 0, "0,2", 10.0 + (double)m, true);
        set_item(&f, (core_metric)m, 1, "_Total", 5.0, true);
        set_item(&f, (core_metric)m, 2, "0,0", 1.0, true);
        set_item(&f, (core_metric)m, 3, "0,_Total", 99.0, true);
        set_item(&f, (core_metric)m, 4, "0,1", 30.0, true);
    }
    f.items[CM_DPC_PCT][2].value = 57.5;         /* core 0,0 has the most DPC time */
    f.items[CM_INTERRUPT_PCT][2].valid = false;  /* one value PDH marked invalid */
    f.r[CM_C3_PCT].ok = false;                   /* a counter this CPU does not have */
    f.r[CM_C3_PCT].pdh_status = 0xC0000BB9u;

    arena_init(&a, 1u << 20);
    CHECK(cpu_cores_build(f.r, &a, &t) == WP_OK);
    CHECK(t.count == 3);
    CHECK(strcmp(t.rows[0].id, "0,0") == 0 && strcmp(t.rows[1].id, "0,1") == 0 &&
          strcmp(t.rows[2].id, "0,2") == 0);
    CHECK(t.has_total && t.total.valid[CM_TOTAL_PCT] && t.total.value[CM_TOTAL_PCT] == 5.0);
    CHECK(t.rows[2].value[CM_USER_PCT] == 10.0 + (double)CM_USER_PCT);
    CHECK(!t.rows[0].valid[CM_INTERRUPT_PCT] && t.rows[1].valid[CM_INTERRUPT_PCT]);
    for (m = 0; m < 3; m++) {
        CHECK(!t.rows[m].valid[CM_C3_PCT]);     /* missing counter: invalid everywhere */
    }
    CHECK(t.busiest == 1);                       /* "0,1" at 30 % */
    CHECK(t.max_dpc == 0);                       /* "0,0" at 57.5 %, ahead of 0,1 at 30 */
    CHECK(t.max_interrupt == 1);                 /* 0,0 invalid; 0,1 (30) beats 0,2 (14) */
    arena_free(&a);
}

/* A core present in one counter but not another; and nothing valid at all. */
static void test_ragged_and_empty(void)
{
    static fake f;
    arena a;
    core_table t;
    size_t m;

    fake_init(&f);
    for (m = 0; m < CM_COUNT; m++) {
        set_item(&f, (core_metric)m, 0, "0,0", 50.0, true);
    }
    set_item(&f, CM_TOTAL_PCT, 1, "0,1", 80.0, true); /* only in one counter */
    arena_init(&a, 1u << 20);
    CHECK(cpu_cores_build(f.r, &a, &t) == WP_OK);
    CHECK(t.count == 2);
    CHECK(t.rows[1].valid[CM_TOTAL_PCT] && !t.rows[1].valid[CM_DPC_PCT]);
    CHECK(!t.has_total);
    arena_free(&a);

    fake_init(&f);
    for (m = 0; m < CM_COUNT; m++) {
        f.r[m].ok = false;
    }
    arena_init(&a, 1u << 20);
    CHECK(cpu_cores_build(f.r, &a, &t) == WP_OK);
    CHECK(t.count == 0 && t.busiest == -1 && t.max_dpc == -1 && t.max_interrupt == -1);
    arena_free(&a);

    arena_init(&a, 8);                           /* arena too small: reported, no crash */
    fake_init(&f);
    CHECK(cpu_cores_build(f.r, &a, &t) == WP_ERR_NOMEM);
    arena_free(&a);
}

int main(void)
{
    test_parse_instance();
    test_build();
    test_ragged_and_empty();
    return CHECK_DONE();
}
