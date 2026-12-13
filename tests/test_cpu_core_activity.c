/*
 * test_cpu_core_activity.c - the cpu_core_activity tool on fake collectors: rows labelled
 * with physical core and efficiency class (a small hybrid CPU), the summary and the
 * GetSystemTimes cross-check, a missing C-state counter, a refused topology, unavailable
 * counters, inputs, and the slot opened before the window's first sample.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/cpu_cores.h"
#include "core/pdh_status.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/cores_parts.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_cpu_core_activity;

#define SECOND 10000000ull /* 100-ns ticks */

/* Three logical processors: 0,0 and 0,1 are the two threads of a performance core
 * (efficiency class 1); 0,2 is an efficiency core (class 0). Plus _Total and a group total. */
static pdh_result results[CM_COUNT];
static pdh_item items[CM_COUNT][5]; /* static: 176 bytes each (C6262) */
static cpu_lp lps[3];

static void item(core_metric m, size_t i, const char *inst, double v)
{
    pdh_item *it = &items[m][i];
    (void)snprintf(it->instance, sizeof it->instance, "%s", inst);
    it->value = v;
    it->valid = true;
    if (results[m].count < i + 1u) results[m].count = i + 1u;
}

static void setup(void)
{
    size_t m;
    sys_snapshot *s0 = &fake.sys[0], *s1 = &fake.sys[1];
    fake_reset();
    memset(results, 0, sizeof results);
    memset(items, 0, sizeof items);
    for (m = 0; m < CM_COUNT; m++) {
        double base = m == CM_FREQ_MHZ ? 2100.0 : (m == CM_PERF_PCT ? 230.0 : (m == CM_PARKING ? 0.0 : 10.0));
        if (m == CM_PERF_LIMIT_PCT) base = 100.0;  /* nothing limits these processors */
        if (m == CM_PERF_LIMIT_FLAGS) base = 0.0;
        results[m].ok = true;
        results[m].path = cpu_core_paths[m];
        results[m].items = items[m];
        item((core_metric)m, 0, "0,2", base);
        item((core_metric)m, 1, "0,0", base);
        item((core_metric)m, 2, "_Total", base);
        item((core_metric)m, 3, "0,1", base);
        item((core_metric)m, 4, "0,_Total", base);
    }
    items[CM_TOTAL_PCT][3].value = 99.4;   /* 0,1: one thread saturating */
    items[CM_DPC_PCT][1].value = 13.14159; /* 0,0: the DPC core (the others are at 10) */
    items[CM_PERF_PCT][0].value = 175.0;   /* the efficiency core runs slower */
    items[CM_PARKING][0].value = 1.0;      /* and is parked */
    items[CM_TOTAL_PCT][2].value = 37.0;
    fake.pdh_results = results;

    /* 3 processors x 2 s... the window is 5 s: 15 s of CPU time, 5.25 s busy = 35% */
    s0->logical_processors = s1->logical_processors = 3;
    s1->idle_100ns = s0->idle_100ns + 975u * SECOND / 100u;
    s1->kernel_100ns = s0->kernel_100ns + 1200u * SECOND / 100u; /* includes idle */
    s1->user_100ns = s0->user_100ns + 300u * SECOND / 100u;
    fake.sys_count = 2;

    memset(lps, 0, sizeof lps);
    lps[0].number = 0; lps[0].core = 0; lps[0].efficiency_class = 1; lps[0].smt = true;
    lps[1].number = 1; lps[1].core = 0; lps[1].efficiency_class = 1; lps[1].smt = true;
    lps[2].number = 2; lps[2].core = 1; lps[2].efficiency_class = 0;
    fake.topology.lps = lps;
    fake.topology.count = 3;
    fake.topology.core_count = 2;
    fake.topology.max_class = 1;
}

/* ---- calling the tool ---------------------------------------------------------------------- */

typedef struct run {
    arena a;
    tool_call call;
    wp_status st;
} run;

static wp_log the_log;
static tool_ctx the_ctx;

static void ctx_open(void)
{
    log_init(&the_log, LOG_ERROR);
    the_log.to_stderr = 0;
    tool_ctx_init(&the_ctx, &collector_ops_fake, &the_log);
}

static void call_tool(run *x, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    fake.sys_calls = 0;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &the_log;
    x->call.ctx = &the_ctx;
    x->st = tool_cpu_core_activity.handler(&x->call);
}

static void done(run *x)
{
    arena_free(&x->a);
}

static bool ok_result(run *x)
{
    return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL;
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *key)
{
    return yyjson_mut_obj_get(o, key);
}

static yyjson_mut_val *data(run *x)
{
    return get(x->call.structured, "data");
}

static yyjson_mut_val *core(run *x, size_t i)
{
    return yyjson_mut_arr_get(get(data(x), "cores"), i);
}

static double num(yyjson_mut_val *v)
{
    return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v);
}

static bool near(double a, double b)
{
    return fabs(a - b) < 1e-9;
}

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) {
                return yyjson_mut_get_str(get(e, "reason"));
            }
        }
    }
    return NULL;
}

/* ---- tests ----------------------------------------------------------------------------------- */

static void test_full(void)
{
    run x;
    yyjson_mut_val *s, *c;

    setup();
    ctx_open();
    call_tool(&x, "{\"detail\":\"full\"}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "cores")) == 3);          /* totals are not rows */
    CHECK(num(get(data(&x), "logical_count")) == 3.0 && num(get(data(&x), "physical_count")) == 2.0);
    CHECK(get(data(&x), "notable") == NULL);                          /* summary view only */
    c = core(&x, 0);                                                  /* sorted: 0,0 first */
    CHECK(num(get(c, "number")) == 0.0 && num(get(c, "physical_core")) == 0.0 && num(get(c, "efficiency_class")) == 1.0);
    CHECK(near(num(get(c, "dpc_pct")), 13.14));                       /* 2 decimals */
    CHECK(get(c, "freq_mhz") == NULL && get(c, "id") == NULL);       /* summary only; no "0,0" id */
    c = core(&x, 1);
    CHECK(num(get(c, "physical_core")) == 0.0 && near(num(get(c, "total_pct")), 99.4)); /* same core as 0,0 */
    c = core(&x, 2);
    CHECK(num(get(c, "physical_core")) == 1.0 && num(get(c, "efficiency_class")) == 0.0);
    CHECK(near(num(get(c, "perf_pct")), 175.0) && yyjson_mut_get_bool(get(c, "parked")));
    CHECK(yyjson_mut_get_bool(get(data(&x), "hybrid")));
    s = get(data(&x), "summary");
    CHECK(num(get(get(s, "busiest"), "number")) == 1.0 && near(num(get(get(s, "busiest"), "pct")), 99.4));
    CHECK(num(get(get(s, "max_dpc"), "number")) == 0.0);
    CHECK(near(num(get(s, "nominal_mhz")), 2100.0) && near(num(get(s, "idle_residency_pct")), 30.0));
    CHECK(near(num(get(s, "total_pct")), 37.0));
    CHECK(near(num(get(s, "get_system_times_total_pct")), 35.0));    /* the cross-check */
    CHECK(yyjson_mut_is_null(get(data(&x), "driver_attribution")));
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 0);
    CHECK(fake.slept_ms == 5000u);
    CHECK(fake_first_call('O') < fake_first_call('C') && fake_first_call('O') < fake_first_call('S'));
    CHECK(fake_first_call('C') < fake_first_call('Z'));
    done(&x);

    /* a later call reuses the set */
    fake.call_log_len = 0;
    memset(fake.call_log, 0, sizeof fake.call_log);
    call_tool(&x, "{\"window_seconds\":2,\"detail\":\"full\"}");
    CHECK(ok_result(&x) && fake_first_call('O') == SIZE_MAX && fake.slept_ms == 7000u);
    done(&x);
    tool_ctx_close(&the_ctx);
    CHECK(fake.live_sets == 0);
}

static void test_missing_and_failures(void)
{
    run x;
    const char *reason;

    /* a CPU without C3: null on every core, one entry, and no idle residency */
    setup();
    results[CM_C3_PCT].ok = false;
    results[CM_C3_PCT].pdh_status = 0xC0000BB9u;
    ctx_open();
    call_tool(&x, "{\"detail\":\"full\"}");
    reason = degraded_for(&x, "cores.c3_pct");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(core(&x, 2), "c3_pct")));
    CHECK(reason != NULL && strstr(reason, "% C3 Time") != NULL && strstr(reason, "0xC0000BB9") != NULL);
    CHECK(yyjson_mut_is_null(get(get(data(&x), "summary"), "idle_residency_pct")));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* the topology refused: rows unlabelled, said why; not hybrid */
    setup();
    fake.topology_status = WP_ERR_IO;
    fake.topology.error = 1784;
    ctx_open();
    call_tool(&x, "{\"detail\":\"full\"}");
    reason = degraded_for(&x, "cores.efficiency_class");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(core(&x, 0), "physical_core")));
    CHECK(reason != NULL && strstr(reason, "1784") != NULL && degraded_for(&x, "cores.physical_core") != NULL);
    CHECK(!yyjson_mut_get_bool(get(data(&x), "hybrid")));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* the counters cannot be opened: no rows, the cross-check still there */
    setup();
    fake.fail_open = true;
    ctx_open();
    call_tool(&x, "{\"detail\":\"full\"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "cores")) == 0 && num(get(data(&x), "logical_count")) == 0.0);
    CHECK(degraded_for(&x, "cores") != NULL);
    CHECK(near(num(get(get(data(&x), "summary"), "get_system_times_total_pct")), 35.0));
    CHECK(yyjson_mut_is_null(get(get(data(&x), "summary"), "busiest")));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* one processor's value marked invalid (Issue #14): the reason names the processor, PDH's
     * status and what it means; the other processors keep their values */
    setup();
    items[CM_TOTAL_PCT][3].valid = false; /* 0,1 */
    items[CM_TOTAL_PCT][3].cstatus = WP_PDH_CSTATUS_INVALID_DATA;
    ctx_open();
    call_tool(&x, "{\"detail\":\"full\"}");
    reason = degraded_for(&x, "cores.total_pct");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(core(&x, 1), "total_pct")));
    CHECK(near(num(get(core(&x, 0), "total_pct")), 10.0));
    CHECK(reason != NULL && strstr(reason, "% Processor Time invalid on 1 of 3 processors") != NULL);
    CHECK(reason != NULL && strstr(reason, "0,1 PDH_CSTATUS_INVALID_DATA") != NULL);
    CHECK(reason != NULL && strstr(reason, "lower than the previous one") != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* two processors, one with a status not in the table: the hex code is given */
    setup();
    items[CM_DPC_PCT][0].valid = false; /* 0,2 */
    items[CM_DPC_PCT][0].cstatus = 0xC0001234u;
    items[CM_DPC_PCT][1].valid = false; /* 0,0, no status recorded */
    ctx_open();
    call_tool(&x, "{}");
    reason = degraded_for(&x, "cores.dpc_pct");
    CHECK(reason != NULL && strstr(reason, "2 of 3") != NULL && strstr(reason, "0,0 no value; 0,2 status 0xC0001234") != NULL);
    CHECK(pdh_status_name(0xC0001234u) == NULL && pdh_status_meaning(WP_PDH_CSTATUS_INVALID_DATA) != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* inputs */
    setup();
    ctx_open();
    call_tool(&x, "{\"window_seconds\":0}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(x.call.structured, "clamped")) == 1 && fake.slept_ms == 1000u);
    done(&x);
    call_tool(&x, "{\"detail\":\"some\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "detail") != NULL);
    done(&x);
    call_tool(&x, "{\"cores\":[1]}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "unknown input") != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);
}

/* The default view (schema_version 3): no rows, one line per class, the unparked list, and
 * the notable rows with their reasons. */
static void test_summary(void)
{
    run x;
    yyjson_mut_val *d, *n, *c, *u;

    setup();
    items[CM_PERF_LIMIT_PCT][0].value = 72.0; /* 0,2: limited (heat, power budget) */
    items[CM_PERF_LIMIT_FLAGS][0].value = 2.0;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    d = data(&x);
    CHECK(yyjson_mut_is_null(get(d, "cores")) && num(get(d, "logical_count")) == 3.0);
    CHECK(yyjson_mut_get_bool(get(d, "hybrid")) && get(d, "summary") != NULL);
    /* by_class: the performance class (1, two threads) first, then the efficiency core */
    c = yyjson_mut_arr_get(get(d, "by_class"), 0);
    CHECK(yyjson_mut_arr_size(get(d, "by_class")) == 2);
    CHECK(num(get(c, "efficiency_class")) == 1.0 && num(get(c, "logical_count")) == 2.0);
    CHECK(near(num(get(c, "max_total_pct")), 99.4) && near(num(get(c, "mean_total_pct")), 54.7));
    c = yyjson_mut_arr_get(get(d, "by_class"), 1);
    CHECK(num(get(c, "efficiency_class")) == 0.0 && num(get(c, "parked_count")) == 1.0 && num(get(c, "throttled_count")) == 1.0);
    CHECK(near(num(get(c, "mean_perf_pct")), 175.0));
    /* unparked: 0,0 and 0,1 (0,2 is parked) */
    u = yyjson_mut_arr_get(get(d, "unparked"), 0);
    CHECK(yyjson_mut_arr_size(get(d, "unparked")) == 1 && num(get(u, "group")) == 0.0);
    CHECK(yyjson_mut_arr_size(get(u, "numbers")) == 2 && num(yyjson_mut_arr_get(get(u, "numbers"), 1)) == 1.0);
    /* notable: 0,1 busiest; 0,0 max_dpc (13.14 > 0.5); 0,2 throttled. max_interrupt is 10
     * on all three (ties go to the lowest index, 0,0), so 0,0 carries two reasons. */
    n = get(d, "notable");
    CHECK(yyjson_mut_arr_size(n) == 3 && num(get(d, "notable_omitted")) == 0.0);
    c = yyjson_mut_arr_get(n, 0);
    CHECK(num(get(c, "number")) == 1.0 && yyjson_mut_equals_str(yyjson_mut_arr_get(get(c, "why"), 0), "busiest"));
    CHECK(near(num(get(c, "total_pct")), 99.4) && near(num(get(c, "perf_limit_pct")), 100.0));
    c = yyjson_mut_arr_get(n, 1);
    CHECK(num(get(c, "number")) == 0.0 && yyjson_mut_arr_size(get(c, "why")) == 2);
    CHECK(yyjson_mut_equals_str(yyjson_mut_arr_get(get(c, "why"), 0), "max_dpc") &&
          yyjson_mut_equals_str(yyjson_mut_arr_get(get(c, "why"), 1), "max_interrupt"));
    c = yyjson_mut_arr_get(n, 2);
    CHECK(num(get(c, "number")) == 2.0 && yyjson_mut_equals_str(yyjson_mut_arr_get(get(c, "why"), 0), "throttled"));
    CHECK(near(num(get(c, "perf_limit_flags")), 2.0));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* an invalid value on one row makes that row notable */
    setup();
    items[CM_C1_PCT][0].valid = false; /* 0,2 */
    items[CM_C1_PCT][0].cstatus = WP_PDH_CSTATUS_INVALID_DATA;
    ctx_open();
    call_tool(&x, "{}");
    n = get(data(&x), "notable");
    c = yyjson_mut_arr_get(n, yyjson_mut_arr_size(n) - 1u);
    CHECK(num(get(c, "number")) == 2.0 && yyjson_mut_equals_str(yyjson_mut_arr_get(get(c, "why"), 0), "invalid"));
    CHECK(yyjson_mut_is_null(get(c, "c1_pct")));
    done(&x);
    tool_ctx_close(&the_ctx);
}

/* ---- the worst case for the default view's size (owner's decision, 2026-11-28) -------------
 *
 * ROADMAP Phase 5: the default view stays under 1 000 tokens on the owner's 24-thread PC. The
 * longest it can be: 24 processors, none parked (the longest `unparked` list), every one
 * throttled (so all 24 qualify and the notable cap, CORES_NOTABLE_MAX = 6, is what stops
 * them), several reasons on the first rows, and wide numbers in every field.
 *
 * Tokens are estimated from characters at 3.42 characters per token: the ratio of the
 * measurement in TOOLS.md (8 563 characters, about 2 500 tokens, this tool's own JSON). So
 * 1 000 tokens is 3 420 characters of compact JSON, the whole structured result. */
#define WORST_LPS 24u
#define WORST_INST (WORST_LPS + 2u) /* plus _Total and 0,_Total */
#define CHARS_PER_TOKEN 3.42
static pdh_result worst_results[CM_COUNT];
static pdh_item worst_items[CM_COUNT][WORST_INST]; /* static: about 73 KB (C6262) */
static cpu_lp worst_lps[WORST_LPS];

static void setup_worst(void)
{
    size_t m, i;
    sys_snapshot *s0 = &fake.sys[0], *s1 = &fake.sys[1];
    fake_reset();
    memset(worst_results, 0, sizeof worst_results);
    memset(worst_items, 0, sizeof worst_items);
    for (m = 0; m < CM_COUNT; m++) {
        worst_results[m].ok = true;
        worst_results[m].path = cpu_core_paths[m];
        worst_results[m].items = worst_items[m];
        worst_results[m].count = WORST_INST;
        for (i = 0; i < WORST_INST; i++) {
            pdh_item *it = &worst_items[m][i];
            double v;
            if (i < WORST_LPS) (void)snprintf(it->instance, sizeof it->instance, "0,%u", (unsigned)i);
            else (void)snprintf(it->instance, sizeof it->instance, "%s", i == WORST_LPS ? "_Total" : "0,_Total");
            switch ((core_metric)m) {
            case CM_TOTAL_PCT: v = 88.888 - (double)i; break;         /* all busy, the first most */
            case CM_PERF_PCT: v = 238.888; break;
            case CM_FREQ_MHZ: v = 2100.0; break;
            case CM_PARKING: v = 0.0; break;                           /* none parked */
            case CM_PERF_LIMIT_PCT: v = 72.888; break;                 /* all throttled */
            case CM_PERF_LIMIT_FLAGS: v = 2.0; break;
            case CM_INTERRUPTS_PER_S: v = 123456.0 + (double)i; break; /* six digits */
            case CM_DPCS_PER_S: v = 12345.0 + (double)i; break;
            default: v = 33.333 + (double)i / 7.0; break;              /* every other percentage */
            }
            it->value = v;
            it->valid = true;
        }
    }
    fake.pdh_results = worst_results;
    s0->logical_processors = s1->logical_processors = WORST_LPS;
    s1->idle_100ns = s0->idle_100ns + 50u * SECOND;
    s1->kernel_100ns = s0->kernel_100ns + 90u * SECOND;
    s1->user_100ns = s0->user_100ns + 30u * SECOND;
    fake.sys_count = 2;
    memset(worst_lps, 0, sizeof worst_lps);
    for (i = 0; i < WORST_LPS; i++) { /* 8 two-thread performance cores, then 8 efficiency cores */
        worst_lps[i].number = (uint32_t)i;
        worst_lps[i].core = i < 16u ? (uint32_t)(i / 2u) : (uint32_t)(i - 8u);
        worst_lps[i].efficiency_class = i < 16u ? 1u : 0u;
        worst_lps[i].smt = i < 16u;
    }
    fake.topology.lps = worst_lps;
    fake.topology.count = WORST_LPS;
    fake.topology.core_count = 16;
    fake.topology.max_class = 1;
}

static void test_worst_case_size(void)
{
    run x;
    yyjson_alc alc;
    size_t len = 0;
    char *json;

    setup_worst();
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "notable")) == 6u && CORES_NOTABLE_MAX == 6u);
    CHECK(num(get(data(&x), "notable_omitted")) == 18.0); /* the other 18 throttled processors */
    CHECK(yyjson_mut_arr_size(get(yyjson_mut_arr_get(get(data(&x), "unparked"), 0), "numbers")) == WORST_LPS);
    /* the whole structured result, written as compact JSON (the arena holds the text) */
    alc = json_arena_allocator(&x.a);
    json = yyjson_mut_val_write_opts(x.call.structured, 0, &alc, &len, NULL);
    CHECK(json != NULL);
    CHECK((double)len / CHARS_PER_TOKEN < 1000.0);
    /* printed every run, so the ctest log carries the figure ORACLE.md quotes */
    (void)printf("worst-case default view: %u characters, about %.0f tokens\n", (unsigned)len,
                 (double)len / CHARS_PER_TOKEN);
    done(&x);
    tool_ctx_close(&the_ctx);
}

int main(void)
{
    test_full();
    test_missing_and_failures();
    test_summary();
    test_worst_case_size();
    return CHECK_DONE();
}
