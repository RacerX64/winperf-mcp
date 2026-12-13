/*
 * test_gpu_activity.c - the gpu_activity tool on fake collectors: the adapter and process
 * rows, the vendor block kept open across calls with its retry wait, --gpu-vendor off,
 * refused vendor fields, unknown adapters, unavailable counters, inputs, and the slot
 * opened before the window's first sample.
 */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/gpu_counters.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_gpu_activity;

#define NV "luid_0x00000000_0x20B788AF"
#define SW "luid_0x00000000_0x000140B2"

/* ---- the fake machine: an RTX playing a 4K video, and the Basic Render Driver ----------- */

static pdh_result results[GC_COUNT];
static pdh_item items[GC_COUNT][12]; /* static: 176 bytes each (C6262, see test_cpu_cores) */
static proc_entry procs[3];
static proc_snapshot snap;

static void add(gpu_counter c, const char *instance, double value)
{
    pdh_item *it = &items[c][results[c].count++];
    (void)snprintf(it->instance, sizeof it->instance, "%s", instance);
    it->value = value;
    it->valid = true;
}

static void adapter(size_t i, const char *name, uint32_t vendor, uint32_t low, bool software)
{
    gpu_adapter *g = &fake.gpu_adapters.items[i];
    (void)snprintf(g->name, sizeof g->name, "%s", name);
    g->vendor_id = vendor;
    g->luid_low = low;
    g->software = software;
    g->dedicated_video_bytes = software ? 0u : 16889413632u;
    fake.gpu_adapters.count = i + 1u;
}

static void setup(void)
{
    size_t c;
    fake_reset();
    memset(results, 0, sizeof results);
    memset(items, 0, sizeof items);
    for (c = 0; c < GC_COUNT; c++) {
        results[c].ok = true;
        results[c].path = gpu_counter_paths[c];
        results[c].items = items[c];
    }
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_2_engtype_VideoDecode", 29.2);
    add(GC_ENGINE_UTIL, "pid_44008_" NV "_phys_0_eng_0_engtype_3D", 13.7);
    add(GC_ENGINE_UTIL, "pid_1456_" NV "_phys_0_eng_0_engtype_3D", 2.4);
    add(GC_ENGINE_UTIL, "pid_4_" NV "_phys_0_eng_9_engtype_Copy", 0.4);
    add(GC_ENGINE_UTIL, "pid_77_" NV "_phys_0_eng_6_engtype_VideoEncode", 0.0);
    add(GC_ENGINE_UTIL, "pid_1456_" SW "_phys_0_eng_4_engtype_3D", 5.0); /* software: left out */
    add(GC_ENGINE_UTIL, "pid_7508_" NV "_phys_0_eng_0_engtype_3D", 0.04);   /* rounds to 0.0: not listed */
    add(GC_ENGINE_UTIL, "pid_36196_" NV "_phys_0_eng_0_engtype_3D", 0.3);
    add(GC_PROC_DEDICATED, "pid_36196_" NV "_phys_0", 3453719130112.0);    /* 3.45 TB: seen live, a fault */
    add(GC_PROC_DEDICATED, "pid_44008_" NV "_phys_0", 500e6);
    add(GC_PROC_SHARED, "pid_44008_" NV "_phys_0", 20e6);
    add(GC_ADAPTER_DEDICATED, NV "_phys_0", 3936550912.0);
    add(GC_ADAPTER_SHARED, NV "_phys_0", 135852032.0);
    fake.pdh_results = results;

    memset(procs, 0, sizeof procs);
    procs[0].pid = 4;     (void)snprintf(procs[0].name, sizeof procs[0].name, "System");
    procs[1].pid = 1456;  (void)snprintf(procs[1].name, sizeof procs[1].name, "dwm.exe");
    procs[2].pid = 44008; (void)snprintf(procs[2].name, sizeof procs[2].name, "chrome\x1b[31m.exe"); /* hostile */
    memset(&snap, 0, sizeof snap);
    snap.procs = procs;
    snap.proc_count = 3;
    fake.snaps[0] = &snap;
    fake.snap_count = 1;

    adapter(0, "NVIDIA GeForce RTX 4060 Ti", 0x10DEu, 0x20B788AFu, false);
    adapter(1, "Microsoft Basic Render Driver", 0x1414u, 0x000140B2u, true);
    fake.gpu_vendor_pci = 0x10DEu;
    fake.vendor_reading.temp_ok = true;  fake.vendor_reading.temp_c = 45;
    fake.vendor_reading.fan_ok = true;   fake.vendor_reading.fan_pct = 0;
    fake.vendor_reading.power_ok = true; fake.vendor_reading.power_w = 31.24;
    fake.vendor_reading.clock_core_ok = true; fake.vendor_reading.clock_core_mhz = 2535;
    fake.vendor_reading.clock_mem_ok = true;  fake.vendor_reading.clock_mem_mhz = 9001;
}

/* ---- calling the tool ---------------------------------------------------------------------- */

typedef struct run {
    arena a;
    tool_call call;
    wp_status st;
} run;

static wp_log the_log;
static tool_ctx the_ctx;

static void ctx_open(bool vendor_off)
{
    log_init(&the_log, LOG_ERROR);
    the_log.to_stderr = 0;
    tool_ctx_init(&the_ctx, &collector_ops_fake, &the_log);
    the_ctx.gpu_vendor_off = vendor_off;
}

static void call_tool(run *x, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    fake.snap_calls = 0; /* each call takes one snapshot */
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
    x->st = tool_gpu_activity.handler(&x->call);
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

static yyjson_mut_val *adapter0(run *x)
{
    return yyjson_mut_arr_get(get(data(x), "adapters"), 0);
}

static double num(yyjson_mut_val *v)
{
    return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v);
}

static bool str_is(yyjson_mut_val *v, const char *s)
{
    return v != NULL && yyjson_mut_is_str(v) && strcmp(yyjson_mut_get_str(v), s) == 0;
}

/* The reason of the degraded[] entry naming `field`, or NULL. */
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
    yyjson_mut_val *a, *e, *p, *v;

    setup();
    ctx_open(false);
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "adapters")) == 1); /* the software adapter is left out */
    a = adapter0(&x);
    CHECK(str_is(get(a, "name"), "NVIDIA GeForce RTX 4060 Ti") && str_is(get(a, "luid"), "0x00000000_0x20B788AF"));
    CHECK(str_is(get(a, "pci_vendor"), "0x10DE"));
    CHECK(fabs(num(get(a, "busiest_engine_pct")) - 29.2) < 1e-9);   /* VideoDecode */
    e = yyjson_mut_arr_get(get(a, "engines"), 0);
    CHECK(str_is(get(e, "type"), "VideoDecode"));                    /* busiest first */
    e = yyjson_mut_arr_get(get(a, "engines"), 1);
    CHECK(str_is(get(e, "type"), "3D") && fabs(num(get(e, "pct")) - 16.4) < 1e-9); /* 13.7 + 2.4 + 0.3 + 0.04 */
    CHECK(yyjson_mut_arr_size(get(a, "engines")) == 4);              /* idle VideoEncode listed */
    CHECK(num(get(a, "dedicated_used_bytes")) == 3936550912.0 && num(get(a, "dedicated_total_bytes")) == 16889413632.0);
    v = get(a, "vendor");
    CHECK(str_is(get(v, "source"), "fakevendor") && num(get(v, "temp_c")) == 45.0 && num(get(v, "fan_pct")) == 0.0);
    CHECK(fabs(num(get(v, "power_w")) - 31.2) < 1e-9 && num(get(v, "clock_core_mhz")) == 2535.0);
    p = yyjson_mut_arr_get(get(data(&x), "processes"), 0);
    CHECK(num(get(p, "pid")) == 44008.0 && str_is(get(p, "name"), "chrome?[31m.exe")); /* cleaned */
    CHECK(str_is(get(p, "engine"), "VideoDecode") && fabs(num(get(p, "gpu_pct")) - 29.2) < 1e-9);
    CHECK(num(get(p, "dedicated_bytes")) == 500000000.0);
    /* 44008, 1456, 4, 36196; not 77 (0%) nor 7508 (0.04%, which would show as 0.0) */
    CHECK(num(get(data(&x), "gpu_process_count")) == 4.0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "processes")) == 4);
    /* 36196 (row 3): 3.45 TB of dedicated memory on a 16.9 GB card is a counter fault */
    p = yyjson_mut_arr_get(get(data(&x), "processes"), 3);
    CHECK(num(get(p, "pid")) == 36196.0 && yyjson_mut_is_null(get(p, "dedicated_bytes")));
    CHECK(degraded_for(&x, "processes[3].dedicated_bytes") != NULL &&
          strstr(degraded_for(&x, "processes[3].dedicated_bytes"), "counter fault") != NULL);
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 1);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(num(get(x.call.structured, "window_ms_actual")) == 2000.0);
    /* the slot was opened before the window's first sample */
    CHECK(fake_first_call('O') < fake_first_call('C') && fake_first_call('C') < fake_first_call('Z'));
    done(&x);

    /* a second call reuses the PDH set, the adapter list and the open vendor library */
    fake.call_log_len = 0;
    memset(fake.call_log, 0, sizeof fake.call_log);
    call_tool(&x, "{\"top_n\":1}");
    CHECK(ok_result(&x));
    CHECK(fake_first_call('O') == SIZE_MAX);
    CHECK(fake.gpu_adapters_calls == 1 && fake.vendor_opens == 1 && fake.vendor_reads == 2);
    CHECK(yyjson_mut_arr_size(get(data(&x), "processes")) == 1);
    CHECK(num(get(data(&x), "gpu_process_count")) == 4.0); /* the top_n cut is not truncation */
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 0); /* 36196 not listed: not judged */
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
    tool_ctx_close(&the_ctx);
    CHECK(fake.vendor_live == 0 && fake.live_sets == 0);   /* closed with the context */
}

static void test_vendor_paths(void)
{
    run x;
    const char *reason;

    /* --gpu-vendor off: null, and not a failure */
    setup();
    ctx_open(true);
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(adapter0(&x), "vendor")));
    CHECK(fake.vendor_opens == 0 && degraded_for(&x, "adapters[0].vendor") == NULL); /* not a failure */
    done(&x);
    tool_ctx_close(&the_ctx);

    /* the library does not open: null, said why; not retried inside the wait; retried after */
    setup();
    fake.vendor_open_fails = true;
    ctx_open(false);
    call_tool(&x, "{}");
    reason = degraded_for(&x, "adapters[0].vendor");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(adapter0(&x), "vendor")));
    CHECK(reason != NULL && strstr(reason, "refused to open") != NULL);
    done(&x);
    call_tool(&x, "{}");
    CHECK(fake.vendor_opens == 1 && degraded_for(&x, "adapters[0].vendor") != NULL);
    done(&x);
    fake.now_ms += PDH_SLOT_RETRY_MS;
    fake.vendor_open_fails = false;
    call_tool(&x, "{}");
    CHECK(fake.vendor_opens == 2 && !yyjson_mut_is_null(get(adapter0(&x), "vendor")));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* a refused field: null, named with the library's code */
    setup();
    fake.vendor_reading.fan_ok = false;
    fake.vendor_reading.failed_field[0] = "fan_pct";
    fake.vendor_reading.failed_code[0] = 3;
    fake.vendor_reading.failed_count = 1;
    ctx_open(false);
    call_tool(&x, "{}");
    reason = degraded_for(&x, "adapters[0].vendor.fan_pct");
    CHECK(yyjson_mut_is_null(get(get(adapter0(&x), "vendor"), "fan_pct")));
    CHECK(reason != NULL && strstr(reason, "NOT_SUPPORTED (3)") != NULL);
    CHECK(num(get(get(adapter0(&x), "vendor"), "temp_c")) == 45.0);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* no device matches: null, said why */
    setup();
    fake.vendor_match = -1;
    ctx_open(false);
    call_tool(&x, "{}");
    reason = degraded_for(&x, "adapters[0].vendor");
    CHECK(reason != NULL && strstr(reason, "no device matches") != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* a vendor with no library (an AMD card): null, and nothing to report */
    setup();
    fake.gpu_vendor_pci = 0x1002u;
    ctx_open(false);
    call_tool(&x, "{}");
    CHECK(yyjson_mut_is_null(get(adapter0(&x), "vendor")) && degraded_for(&x, "adapters[0].vendor") == NULL);
    done(&x);
    tool_ctx_close(&the_ctx);
}

static void test_failures_and_inputs(void)
{
    run x;
    yyjson_mut_val *c;

    /* the counters cannot be opened: the adapter still has its name and vendor reading */
    setup();
    fake.fail_open = true;
    ctx_open(false);
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(str_is(get(adapter0(&x), "name"), "NVIDIA GeForce RTX 4060 Ti"));
    CHECK(yyjson_mut_is_null(get(adapter0(&x), "busiest_engine_pct")));
    CHECK(!yyjson_mut_is_null(get(adapter0(&x), "vendor")));
    CHECK(degraded_for(&x, "adapters.engines") != NULL && degraded_for(&x, "processes") != NULL);
    CHECK(fake.slept_ms == 2000u); /* the window is still kept */
    done(&x);
    tool_ctx_close(&the_ctx);

    /* a counter names an adapter the known list lacks (a driver restart): the list is read
     * again, once per call; still unknown, the row has a null name and a reason. Rows follow
     * the LUIDs' order, so the new adapter (0x777) is row 0. */
    setup();
    ctx_open(false);
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && fake.gpu_adapters_calls == 1);
    done(&x);
    add(GC_ENGINE_UTIL, "pid_5_luid_0x00000000_0x00000777_phys_0_eng_0_engtype_3D", 1.0);
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && fake.gpu_adapters_calls == 2);
    CHECK(yyjson_mut_is_null(get(adapter0(&x), "name")) && degraded_for(&x, "adapters[0].name") != NULL);
    CHECK(yyjson_mut_arr_size(get(data(&x), "adapters")) == 2);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* names that do not parse are counted and said */
    setup();
    add(GC_ENGINE_UTIL, "something_new_from_a_driver", 3.0);
    ctx_open(false);
    call_tool(&x, "{}");
    CHECK(num(get(get(data(&x), "instance_counts"), "unparsed")) == 1.0);
    CHECK(degraded_for(&x, "instance_counts.unparsed") != NULL);
    done(&x);

    /* inputs: clamped, refused */
    call_tool(&x, "{\"window_seconds\":30,\"top_n\":0}");
    c = get(x.call.structured, "clamped");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(c) == 2);
    done(&x);
    call_tool(&x, "{\"vendor\":false}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "unknown input") != NULL);
    done(&x);
    call_tool(&x, "{\"top_n\":\"5\"}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
    tool_ctx_close(&the_ctx);
}

int main(void)
{
    test_full();
    test_vendor_paths();
    test_failures_and_inputs();
    return CHECK_DONE();
}
