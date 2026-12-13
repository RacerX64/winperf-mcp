/*
 * test_system_snapshot_devices.c - system_snapshot's Phase 4 sections on fake collectors,
 * each counter set with its own data (fake.pdh_for): every slot opened before the first
 * sample; data.disks (_Total left out, busy clamped); data.net (physical interfaces only,
 * busiest named); data.gpu (software adapters left out, vendor reading, a memory counter
 * fault); top.gpu; and each source failing on its own.
 */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/disk_counters.h"
#include "core/gpu_counters.h"
#include "core/sys_counters.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_system_snapshot;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull
#define A "luid_0x00000000_0x0000AAAA"   /* the hardware GPU */
#define SW "luid_0x00000000_0x0000CCCC"  /* Microsoft Basic Render Driver */

static pdh_result disk_res[DM_COUNT], gpu_res[GC_COUNT];
static pdh_item disk_items[DM_COUNT][2], gpu_items[GC_COUNT][4]; /* static (C6262) */
static netif_row nets[2][3];

typedef struct snap { proc_snapshot s; proc_entry procs[3]; proc_thread threads[3]; } snap;
static snap before, after;

static void item(pdh_result *r, pdh_item *items, const char *inst, double v)
{
    pdh_item *it = &items[r->count++];
    (void)snprintf(it->instance, sizeof it->instance, "%s", inst);
    it->value = v;
    it->valid = true;
}

static void proc(snap *f, uint32_t pid, const char *name)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count++];
    p->pid = pid; p->create_time_100ns = T0 - 1000u * SECOND;
    p->first_thread = f->s.thread_count - 1u; p->thread_count = 1;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1u; t->create_time_100ns = p->create_time_100ns; t->state = 5;
}

static void net(size_t end, size_t i, uint64_t luid, const char *alias, bool filter, uint64_t in)
{
    netif_row *r = &nets[end][i];
    memset(r, 0, sizeof *r);
    r->luid = luid;
    (void)snprintf(r->alias, sizeof r->alias, "%s", alias);
    r->hardware = !filter; r->connector = !filter; r->filter = filter;
    r->oper_status = 1; r->rx_link_bps = r->tx_link_bps = 1000000000u;
    r->in_octets = in;
}

static void setup(void)
{
    snap *f[2] = {&before, &after};
    size_t i;
    gpu_adapter *g;
    fake_reset();
    for (i = 0; i < 2; i++) {
        memset(f[i], 0, sizeof *f[i]);
        f[i]->s.qpc = 100u * SECOND + i * 2u * SECOND;
        f[i]->s.qpc_frequency = FREQ; f[i]->s.system_time_100ns = T0 + i * 2u * SECOND;
        f[i]->s.logical_processors = 4; f[i]->s.procs = f[i]->procs; f[i]->s.threads = f[i]->threads;
        proc(f[i], 10, "game.exe");
        proc(f[i], 20, "chrome.exe");
        /* 20 MB over 2 s on Ethernet = 10 MB/s = 8% of 1 Gbit/s; its filter row repeats it */
        net(i, 0, 1, "Ethernet", false, i * 20000000u);
        net(i, 1, 2, "Ethernet-WFP Native MAC Layer LightWeight Filter-0000", true, i * 20000000u);
        net(i, 2, 3, "Wi-Fi", false, i * 2000000u);   /* 1 MB/s */
        fake.netifs[i].rows = nets[i]; fake.netifs[i].count = 3;
        fake.netifs[i].steady_us = 1000000u + i * 2000000u;
        fake.sys[i].logical_processors = 4;
    }
    fake.snaps[0] = &before.s; fake.snaps[1] = &after.s; fake.snap_count = 2;
    fake.netif_count = 2;
    fake.sys_count = 2;

    memset(disk_res, 0, sizeof disk_res); memset(disk_items, 0, sizeof disk_items);
    for (i = 0; i < DM_COUNT; i++) {
        disk_res[i].ok = true; disk_res[i].path = disk_counter_paths[i]; disk_res[i].items = disk_items[i];
        item(&disk_res[i], disk_items[i], "0 C:", i == DM_IDLE_PCT ? 60.0 : 0.012);
        item(&disk_res[i], disk_items[i], "_Total", 1.0);
    }
    memset(gpu_res, 0, sizeof gpu_res); memset(gpu_items, 0, sizeof gpu_items);
    for (i = 0; i < GC_COUNT; i++) {
        gpu_res[i].ok = true; gpu_res[i].path = gpu_counter_paths[i]; gpu_res[i].items = gpu_items[i];
    }
    item(&gpu_res[GC_ENGINE_UTIL], gpu_items[GC_ENGINE_UTIL], "pid_10_" A "_phys_0_eng_0_engtype_3D", 80.0);
    item(&gpu_res[GC_ENGINE_UTIL], gpu_items[GC_ENGINE_UTIL], "pid_20_" A "_phys_0_eng_3_engtype_VideoDecode", 12.0);
    item(&gpu_res[GC_ENGINE_UTIL], gpu_items[GC_ENGINE_UTIL], "pid_20_" SW "_phys_0_eng_0_engtype_3D", 50.0);
    item(&gpu_res[GC_ADAPTER_DEDICATED], gpu_items[GC_ADAPTER_DEDICATED], A "_phys_0", 3e9);
    fake.pdh_for[0].paths = disk_counter_paths; fake.pdh_for[0].results = disk_res;
    fake.pdh_for[1].paths = gpu_counter_paths;  fake.pdh_for[1].results = gpu_res;

    g = &fake.gpu_adapters.items[0];
    (void)snprintf(g->name, sizeof g->name, "Test GPU");
    g->vendor_id = 0x10DE; g->luid_low = 0xAAAA; g->dedicated_video_bytes = 8000000000u;
    g = &fake.gpu_adapters.items[1];
    (void)snprintf(g->name, sizeof g->name, "Microsoft Basic Render Driver");
    g->luid_low = 0xCCCC; g->software = true;
    fake.gpu_adapters.count = 2;
    fake.gpu_vendor_pci = 0x10DE;
    fake.vendor_reading.temp_ok = true; fake.vendor_reading.temp_c = 55;
    fake.vendor_reading.power_ok = true; fake.vendor_reading.power_w = 120.0;
}

/* ---- calling the tool ---------------------------------------------------------------------- */

typedef struct run { arena a; wp_log log; tool_ctx ctx; tool_call call; wp_status st; } run;

static void call_tool(run *x, const char *json_args)
{
    yyjson_alc alc; yyjson_doc *d;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR); x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a; x->call.doc = yyjson_mut_doc_new(&alc); x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log; x->call.ctx = &x->ctx;
    x->st = tool_system_snapshot.handler(&x->call);
}

static void done(run *x) { tool_ctx_close(&x->ctx); arena_free(&x->a); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static yyjson_mut_val *get(yyjson_mut_val *o, const char *key) { return yyjson_mut_obj_get(o, key); }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }
static bool near(double a, double b) { return fabs(a - b) < 1e-6; }

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f; size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) return yyjson_mut_get_str(get(e, "reason"));
        }
    }
    return NULL;
}

/* ---- tests ----------------------------------------------------------------------------------- */

static void test_sections(void)
{
    run x;
    yyjson_mut_val *d, *n, *b, *g, *top;
    setup();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    d = data(&x);
    CHECK(strncmp(fake.call_log, "OOOC", 4) == 0);         /* all three sets open before any sample */

    CHECK(yyjson_mut_arr_size(get(d, "disks")) == 1);        /* _Total is not a row */
    CHECK(yyjson_mut_equals_str(get(yyjson_mut_arr_get(get(d, "disks"), 0), "name"), "0 C:"));
    CHECK(near(num(get(yyjson_mut_arr_get(get(d, "disks"), 0), "busy_pct")), 40.0));
    CHECK(near(num(get(yyjson_mut_arr_get(get(d, "disks"), 0), "latency_ms")), 12.0));

    n = get(d, "net");
    CHECK(near(num(get(n, "rx_bytes_per_s")), 11000000.0));  /* Ethernet + Wi-Fi, not the filter row */
    b = get(n, "busiest_interface");
    CHECK(yyjson_mut_equals_str(get(b, "name"), "Ethernet") && near(num(get(b, "utilization_pct")), 8.0));

    CHECK(yyjson_mut_arr_size(get(d, "gpu")) == 1);          /* the software adapter is left out */
    g = yyjson_mut_arr_get(get(d, "gpu"), 0);
    CHECK(yyjson_mut_equals_str(get(g, "name"), "Test GPU") && near(num(get(g, "busiest_engine_pct")), 80.0));
    CHECK(num(get(g, "dedicated_used_bytes")) == 3e9 && num(get(g, "dedicated_total_bytes")) == 8e9);
    CHECK(num(get(get(g, "vendor"), "temp_c")) == 55.0 && near(num(get(get(g, "vendor"), "power_w")), 120.0));

    top = get(get(d, "top"), "gpu");
    CHECK(yyjson_mut_arr_size(top) == 2);
    CHECK(num(get(yyjson_mut_arr_get(top, 0), "pid")) == 10.0 && near(num(get(yyjson_mut_arr_get(top, 0), "gpu_pct")), 80.0));
    CHECK(num(get(yyjson_mut_arr_get(top, 1), "pid")) == 20.0);   /* 50% on the software adapter counts */
    CHECK(near(num(get(yyjson_mut_arr_get(top, 1), "gpu_pct")), 50.0));
    CHECK(degraded_for(&x, "disks") == NULL && degraded_for(&x, "net") == NULL && degraded_for(&x, "gpu") == NULL);
    done(&x);
}

static void test_failures(void)
{
    run x;
    setup();
    fake.netif_count = 0;                                    /* GetIfTable2 fails */
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(data(&x), "net")));
    CHECK(degraded_for(&x, "net") != NULL && strstr(degraded_for(&x, "net"), "error 50") != NULL);
    CHECK(yyjson_mut_arr_size(get(data(&x), "gpu")) == 1);   /* the others unaffected */
    done(&x);

    setup();
    fake.fail_open = true;                                   /* no counter set opens */
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "disks")) == 0 && degraded_for(&x, "disks") != NULL);
    CHECK(yyjson_mut_arr_size(get(data(&x), "gpu")) == 0 && degraded_for(&x, "gpu") != NULL);
    CHECK(yyjson_mut_arr_size(get(get(data(&x), "top"), "gpu")) == 0 && degraded_for(&x, "top.gpu") != NULL);
    CHECK(get(data(&x), "net") != NULL && !yyjson_mut_is_null(get(data(&x), "net")));
    done(&x);

    setup();
    gpu_items[GC_ADAPTER_DEDICATED][0].value = 3.4e12;      /* more than the card holds */
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(yyjson_mut_arr_get(get(data(&x), "gpu"), 0), "dedicated_used_bytes")));
    CHECK(degraded_for(&x, "gpu[0].dedicated_used_bytes") != NULL);
    done(&x);
}

int main(void)
{
    test_sections();
    test_failures();
    return CHECK_DONE();
}
