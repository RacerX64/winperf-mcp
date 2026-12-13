/* test_system_snapshot.c - system_snapshot against a fake PDH set, system snapshots, process
 * snapshots, volumes and power plan (collector_ops_fake); and sys_counters_build directly. */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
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
#define OLD (T0 - 1000u * SECOND)

/* ---- hand-made PDH results --------------------------------------------------------------- */

static pdh_item core_items[6];
static pdh_item single_items[SC_COUNT];
static pdh_result results[SC_COUNT];

static void item(pdh_item *it, const char *instance, double v, bool valid)
{
    (void)snprintf(it->instance, sizeof it->instance, "%s", instance);
    it->value = v;
    it->valid = valid;
}

static void build_results(void)
{
    static const double values[SC_COUNT] = {0, 0.31, 0.24, 231.04, 18400.4, 12.04, 96.0, 1e9, 2e9, 3e9};
    size_t i;
    memset(results, 0, sizeof results);
    item(&core_items[0], "0,0", 10.0, true);
    item(&core_items[1], "0,7", 99.2, true);
    item(&core_items[2], "0,3", 99.2, true);     /* a tie: the lower number wins */
    item(&core_items[3], "_Total", 50.0, true);  /* skipped */
    item(&core_items[4], "0,_Total", 99.9, true);/* a group total: skipped */
    item(&core_items[5], "0,5", 120.0, false);   /* not valid: skipped */
    results[SC_CORE_TIME].ok = true;
    results[SC_CORE_TIME].items = core_items;
    results[SC_CORE_TIME].count = 6;
    for (i = 1; i < SC_COUNT; i++) {
        item(&single_items[i], "", values[i], true);
        results[i].ok = true;
        results[i].items = &single_items[i];
        results[i].count = 1;
    }
}

/* ---- hand-made process snapshots ---------------------------------------------------------- */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[8];
    proc_thread threads[16];
} snap;

static snap pbefore, pafter;

static void snap_init(snap *f, uint64_t qpc, uint64_t wall)
{
    memset(f, 0, sizeof *f);
    f->s.qpc = qpc;
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = wall;
    f->s.logical_processors = 24;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
}

static void proc(snap *f, uint32_t pid, const char *name, uint64_t cpu, uint64_t ws, uint64_t io, int threads)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    int t;
    p->pid = pid;
    p->create_time_100ns = pid == 0 ? 0 : OLD;
    p->first_thread = f->s.thread_count;
    p->private_ws_bytes = ws;
    p->io_read_bytes = io;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    for (t = 0; t < threads; t++) {
        proc_thread *th = &f->threads[f->s.thread_count++];
        th->tid = pid == 0 ? 0 : pid + (uint32_t)t + 1u;   /* Idle: all tid 0 (shared identity) */
        th->create_time_100ns = p->create_time_100ns;
        th->user_100ns = cpu / (uint64_t)threads;
        th->state = 2;
        p->user_100ns += th->user_100ns;
        p->thread_count++;
    }
}

static void build_procs(void)
{
    int i;
    snap_init(&pbefore, 0, T0);
    snap_init(&pafter, 2u * FREQ, T0 + 2 * SECOND);
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &pbefore : &pafter;
        uint64_t k = (uint64_t)i;
        proc(f, 0, "System Idle Process", k * 40u * SECOND, 0, 0, 2); /* 2000% of one core */
        proc(f, 100, "spin.exe", k * 2u * SECOND, 1000, 0, 1);       /* one core: 100% */
        proc(f, 200, "busy\xe2\x80\xae.exe", k * 3u * SECOND, 2000, 0, 4); /* 150%, 37.5% per thread */
        proc(f, 300, "hog.exe", 0, 900000000, 0, 1);
        proc(f, 400, "disk.exe", 0, 5000, k * 4000000u, 1);          /* 2 MB/s read */
        proc(f, 500, "quiet.exe", 0, 100, 0, 1);
        proc_snapshot_sort(&f->s);
    }
}

/* ---- the machine ---------------------------------------------------------------------------- */

static char plan_text[] = "Balanced\xe2\x80\xae";
static char label_c[] = "Windows";
static char label_e[] = "";
static char fs_ntfs[] = "NTFS";

static void setup_fake(void)
{
    sys_snapshot *s0, *s1;
    fake_reset();
    build_results();
    build_procs();
    fake.pdh_results = results;
    fake.snaps[0] = &pbefore.s;
    fake.snaps[1] = &pafter.s;
    fake.snap_count = 2;
    fake.netif_count = 2;   /* Phase 4: two empty interface lists (data.net all zero) */

    /* 24 processors x 2 s = 48 s of CPU time: 12 s busy (4 kernel, 8 user) = 25% */
    s0 = &fake.sys[0];
    s1 = &fake.sys[1];
    s0->logical_processors = s1->logical_processors = 24;
    s0->physical_cores = s1->physical_cores = 16;
    s1->uptime_ms = 86400500u;
    s0->idle_100ns = 1000u * SECOND;
    s0->kernel_100ns = 2000u * SECOND;
    s0->user_100ns = 500u * SECOND;
    s1->idle_100ns = s0->idle_100ns + 36u * SECOND;
    s1->kernel_100ns = s0->kernel_100ns + 40u * SECOND;
    s1->user_100ns = s0->user_100ns + 8u * SECOND;
    s1->physical_total_bytes = 32000000000u;
    s1->physical_available_bytes = 12000000000u;
    s1->commit_bytes = 20000000000u;
    s1->commit_limit_bytes = 40000000000u;
    s1->memory_load_pct = 62;
    s1->process_count = 77;
    fake.sys_count = 2;

    fake.volumes.count = 3;
    memcpy(fake.volumes.items[0].root, "C:\\", 4);
    fake.volumes.items[0].info_ok = true;
    fake.volumes.items[0].label = label_c;
    fake.volumes.items[0].file_system = fs_ntfs;
    fake.volumes.items[0].space_ok = true;
    fake.volumes.items[0].total_bytes = 1000;
    fake.volumes.items[0].free_bytes = 375;
    memcpy(fake.volumes.items[1].root, "D:\\", 4);       /* no size: left out */
    fake.volumes.items[1].info_ok = true;
    fake.volumes.items[1].label = label_c;
    fake.volumes.items[1].file_system = fs_ntfs;
    fake.volumes.items[1].space_error = 21;
    memcpy(fake.volumes.items[2].root, "E:\\", 4);       /* size, but no label or fs */
    fake.volumes.items[2].info_error = 1005;
    fake.volumes.items[2].label = label_e;
    fake.volumes.items[2].space_ok = true;
    fake.volumes.items[2].total_bytes = 0;
    fake.volumes.items[2].free_bytes = 0;
    fake.power_plan = plan_text;
}

/* ---- calling the tool ------------------------------------------------------------------------ */

typedef struct run {
    arena a;
    tool_call call;
    wp_status st;
} run;

static wp_log the_log;
static tool_ctx the_ctx; /* kept across calls where a test needs the long-lived PDH set */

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
    x->st = tool_system_snapshot.handler(&x->call);
}

static void done(run *x)
{
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k)
{
    return yyjson_mut_obj_get(o, k);
}

static yyjson_mut_val *section(run *x, const char *k)
{
    return get(get(x->call.structured, "data"), k);
}

static double num(yyjson_mut_val *o, const char *k)
{
    return yyjson_mut_get_real(get(o, k));
}

static bool near(double a, double b)
{
    return fabs(a - b) < 1e-6;
}

static bool ok_result(run *x)
{
    return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL;
}

/* The reason of the nth degraded[] entry whose `fields` list names `field`, or NULL. */
static const char *degraded_for(run *x, const char *field, size_t nth)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax, seen = 0;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field) && seen++ == nth) {
                return yyjson_mut_get_str(get(e, "reason"));
            }
        }
    }
    return NULL;
}

/* How many fields the degraded[] entries name in all. */
static size_t degraded_fields(run *x)
{
    yyjson_mut_val *e;
    size_t i, max, n = 0;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        n += yyjson_mut_arr_size(get(e, "fields"));
    }
    return n;
}

static size_t degraded_count(run *x)
{
    return yyjson_mut_arr_size(get(x->call.structured, "degraded"));
}

static uint64_t top_pid(run *x, const char *list, size_t i)
{
    return yyjson_mut_get_uint(get(yyjson_mut_arr_get(get(section(x, "top"), list), i), "pid"));
}

/* Each top list names its value with its unit (schema_version 2). */
static double top_value(run *x, const char *list, size_t i)
{
    const char *field = strcmp(list, "cpu") == 0        ? "cpu_pct_total"
                        : strcmp(list, "core_peg") == 0 ? "hottest_thread_pct"
                        : strcmp(list, "memory") == 0   ? "private_ws_bytes"
                                                        : "io_bytes_per_s";
    yyjson_mut_val *e = yyjson_mut_arr_get(get(section(x, "top"), list), i);
    yyjson_mut_val *v = get(e, field);
    CHECK(get(e, "value") == NULL); /* the Phase 3 name is gone */
    return yyjson_mut_is_uint(v) ? (double)yyjson_mut_get_uint(v) : yyjson_mut_get_real(v);
}

/* ---- tests ----------------------------------------------------------------------------------- */

static void test_counters_direct(void)
{
    sys_counters c;
    build_results();
    sys_counters_build(results, &c);
    CHECK(c.max_core_pct.ok && near(c.max_core_pct.value, 99.2));
    CHECK_EQ_INT(c.max_core_group, 0);
    CHECK_EQ_INT(c.max_core_number, 3);
    CHECK(c.standby_bytes.ok && near(c.standby_bytes.value, 6e9));
    CHECK(c.perf_pct.ok && near(c.perf_pct.value, 231.04));

    /* no per-core value: unknown, the counter named */
    core_items[0].valid = core_items[1].valid = core_items[2].valid = false;
    results[SC_STANDBY_RESERVE].ok = false;
    results[SC_STANDBY_RESERVE].pdh_status = 0xC0000BB8u;
    single_items[SC_PAGE_READS].valid = false;
    sys_counters_build(results, &c);
    CHECK(!c.max_core_pct.ok && c.max_core_pct.source == SC_CORE_TIME && c.max_core_pct.pdh_status == 0);
    CHECK(!c.standby_bytes.ok && c.standby_bytes.source == SC_STANDBY_RESERVE &&
          c.standby_bytes.pdh_status == 0xC0000BB8u);
    CHECK(!c.hard_faults_per_s.ok && c.pages_input_per_s.ok);

    sys_counters_unknown(&c);
    CHECK(!c.max_core_pct.ok && !c.dpc_pct.ok && !c.standby_bytes.ok && !c.pages_input_per_s.ok);
}

static void test_full(void)
{
    run x;
    yyjson_mut_val *host, *cpu, *mem, *vols, *v;
    setup_fake();
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.slept_ms, 2000);
    CHECK_EQ_INT(fake.open_calls, 3);   /* system, disks, gpu (Phase 4) */
    CHECK_EQ_INT(fake.collect_calls, 6);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(x.call.structured, "window_ms_actual")), 2000);

    host = section(&x, "host");
    CHECK_EQ_INT(yyjson_mut_get_uint(get(host, "logical_cores")), 24);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(host, "physical_cores")), 16);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(host, "uptime_s")), 86400);
    CHECK(strcmp(yyjson_mut_get_str(get(host, "power_plan")), "Balanced?") == 0);
    /* Phase 12 item 2: the fake's defaults are a day up, never asleep, one full start at boot. */
    CHECK_EQ_INT(yyjson_mut_get_uint(get(host, "running_s")), 86400);
    CHECK(strcmp(yyjson_mut_get_str(get(get(host, "last_power_on"), "kind")), "full_start") == 0);
    CHECK(strcmp(yyjson_mut_get_str(get(get(host, "last_start_from_off"), "kind")), "full_start") == 0);
    CHECK(yyjson_mut_is_str(get(get(host, "last_power_on"), "utc")));
    CHECK(degraded_for(&x, "host.last_power_on", 0) == NULL);

    cpu = section(&x, "cpu");
    CHECK(near(num(cpu, "total_pct"), 25.0));
    CHECK(near(num(cpu, "max_core_pct"), 99.2));
    CHECK_EQ_INT(yyjson_mut_get_uint(get(cpu, "max_core_group")), 0);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(cpu, "max_core_number")), 3);
    CHECK(near(num(cpu, "dpc_pct"), 0.31) && near(num(cpu, "interrupt_pct"), 0.24));
    CHECK(near(num(cpu, "perf_pct"), 231.0));             /* 1 decimal */
    CHECK(near(num(cpu, "ctx_switches_per_s"), 18400.0)); /* whole */

    mem = section(&x, "memory");
    CHECK(yyjson_mut_get_uint(get(mem, "total_bytes")) == 32000000000u);
    CHECK(yyjson_mut_get_uint(get(mem, "available_bytes")) == 12000000000u);
    CHECK(yyjson_mut_get_uint(get(mem, "standby_bytes")) == 6000000000u);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(mem, "load_pct")), 62);
    CHECK(near(num(mem, "hard_faults_per_s"), 12.0) && near(num(mem, "pages_input_per_s"), 96.0));

    vols = section(&x, "volumes");
    CHECK(yyjson_mut_arr_size(vols) == 2);               /* D: had no size */
    v = yyjson_mut_arr_get(vols, 0);
    CHECK(strcmp(yyjson_mut_get_str(get(v, "root")), "C:\\") == 0);
    CHECK(strcmp(yyjson_mut_get_str(get(v, "label")), "Windows") == 0);
    CHECK(strcmp(yyjson_mut_get_str(get(v, "file_system")), "NTFS") == 0);
    CHECK(near(num(v, "free_pct"), 37.5));
    v = yyjson_mut_arr_get(vols, 1);
    CHECK(yyjson_mut_is_null(get(v, "label")) && yyjson_mut_is_null(get(v, "file_system")));
    CHECK(near(num(v, "free_pct"), 0.0));                /* a 0-byte volume: no division */
    CHECK(degraded_count(&x) == 2);
    CHECK(strstr(degraded_for(&x, "volumes", 0), "D:\\ left out") != NULL &&
          strstr(degraded_for(&x, "volumes", 0), "Win32 error 21") != NULL);
    CHECK(strstr(degraded_for(&x, "volumes", 1), "E:\\ label") != NULL);

    /* process_count from the process list (Idle included); top lists without Idle */
    CHECK_EQ_INT(yyjson_mut_get_uint(section(&x, "process_count")), 6);
    CHECK_EQ_INT(top_pid(&x, "cpu", 0), 200);
    CHECK(near(top_value(&x, "cpu", 0), 6.25));          /* 150% of one core / 24 */
    CHECK_EQ_INT(top_pid(&x, "cpu", 1), 100);
    CHECK(yyjson_mut_arr_size(get(section(&x, "top"), "cpu")) == 2); /* zero-CPU rows say nothing */
    CHECK_EQ_INT(top_pid(&x, "core_peg", 0), 100);       /* one saturated thread beats four at 37.5 */
    CHECK(near(top_value(&x, "core_peg", 0), 100.0));
    CHECK(strcmp(yyjson_mut_get_str(get(yyjson_mut_arr_get(get(section(&x, "top"), "cpu"), 0), "name")),
                 "busy?.exe") == 0);
    CHECK_EQ_INT(top_pid(&x, "memory", 0), 300);
    CHECK(top_value(&x, "memory", 0) == 900000000.0);
    CHECK(yyjson_mut_arr_size(get(section(&x, "top"), "memory")) == 3);
    CHECK_EQ_INT(top_pid(&x, "io", 0), 400);
    CHECK(near(top_value(&x, "io", 0), 2000000.0));
    CHECK(yyjson_mut_arr_size(get(section(&x, "top"), "io")) == 1);
    done(&x);

    /* the set stays open: a second call opens nothing */
    setup_fake();
    call_tool(&x, "{\"window_seconds\":1}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.open_calls, 0);
    CHECK_EQ_INT(fake.collect_calls, 6);
    CHECK_EQ_INT(fake.slept_ms, 1000);
    done(&x);
    tool_ctx_close(&the_ctx);
}

static void test_pdh_failures(void)
{
    static const char *const fields[] = {"cpu.max_core_pct", "cpu.dpc_pct", "cpu.interrupt_pct", "cpu.perf_pct",
                                         "cpu.ctx_switches_per_s", "memory.standby_bytes",
                                         "memory.hard_faults_per_s", "memory.pages_input_per_s"};
    run x;
    size_t i;
    const char *reason;

    /* the query cannot be opened: every PDH figure null, each with a reason; the rest stays */
    setup_fake();
    fake.volumes.count = 1;
    fake.fail_open = true;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    /* one reason, eight fields; plus disks and gpu + top.gpu, whose sets fail the same way */
    CHECK(degraded_count(&x) == 3);
    CHECK(degraded_fields(&x) == 11);
    for (i = 0; i < 8; i++) {
        reason = degraded_for(&x, fields[i], 0);
        CHECK(reason != NULL && strstr(reason, "PDH query unavailable") != NULL);
    }
    CHECK(yyjson_mut_is_null(get(section(&x, "cpu"), "max_core_group")));
    CHECK(yyjson_mut_is_null(get(section(&x, "memory"), "standby_bytes")));
    CHECK(near(num(section(&x, "cpu"), "total_pct"), 25.0));
    CHECK(yyjson_mut_arr_size(get(section(&x, "top"), "cpu")) == 2);
    done(&x);

    /* inside the retry wait: not opened again, same reasons */
    fake.fail_open = false;
    fake.open_calls = 0;
    fake.sys_calls = 0;
    fake.snap_calls = 0;
    fake.netif_calls = 0;
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.open_calls, 0);
    CHECK(degraded_count(&x) == 3 && degraded_fields(&x) == 11);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* one counter refused, one with no valid value */
    setup_fake();
    fake.volumes.count = 1;
    results[SC_PERF_PCT].ok = false;
    results[SC_PERF_PCT].pdh_status = 0xC0000BB8u;
    single_items[SC_STANDBY_NORMAL].valid = false;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(degraded_count(&x) == 2);
    reason = degraded_for(&x, "cpu.perf_pct", 0);
    CHECK(reason != NULL && strstr(reason, "% Processor Performance") != NULL && strstr(reason, "0xC0000BB8") != NULL);
    reason = degraded_for(&x, "memory.standby_bytes", 0);
    CHECK(reason != NULL && strstr(reason, "no valid value") != NULL && strstr(reason, "Normal Priority") != NULL);
    CHECK(yyjson_mut_is_null(get(section(&x, "cpu"), "perf_pct")));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* a collect fails: figures unknown, the set closed for the retry wait */
    setup_fake();
    fake.volumes.count = 1;
    ctx_open();
    fake.fail_collect = true;
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(degraded_count(&x) == 3 && degraded_fields(&x) == 11);
    CHECK_EQ_INT(fake.live_sets, 0);
    done(&x);
    tool_ctx_close(&the_ctx);
}

static void test_self_check_and_other_failures(void)
{
    run x;
    const char *reason;

    /* only half of the CPU time accounted for: the CPU figures are flagged */
    setup_fake();
    fake.volumes.count = 1;
    fake.sys[1].idle_100ns = fake.sys[0].idle_100ns + 12u * SECOND;
    fake.sys[1].kernel_100ns = fake.sys[0].kernel_100ns + 16u * SECOND;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    reason = degraded_for(&x, "cpu", 0);
    CHECK(reason != NULL && strstr(reason, "unreliable") != NULL && strstr(reason, "50.0%") != NULL);
    done(&x);

    /* a counter went backwards */
    setup_fake();
    fake.volumes.count = 1;
    fake.sys[1].user_100ns = fake.sys[0].user_100ns - 1u;
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    reason = degraded_for(&x, "cpu", 0);
    CHECK(reason != NULL && strstr(reason, "went backwards") != NULL);
    done(&x);

    /* the process list fails: top lists empty, process_count from the system figures */
    setup_fake();
    fake.volumes.count = 1;
    fake.fail_snapshot_at = 2;
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(degraded_for(&x, "top", 0) != NULL);
    CHECK(yyjson_mut_arr_size(get(section(&x, "top"), "core_peg")) == 0);
    CHECK_EQ_INT(yyjson_mut_get_uint(section(&x, "process_count")), 77);
    done(&x);

    /* power plan refused; physical cores unknown; no drive list */
    setup_fake();
    fake.volumes.count = 0;
    fake.volumes.list_error = 5;
    fake.power_plan = NULL;
    fake.power_plan_error = 2;
    fake.sys[1].physical_cores = 0;
    fake.power_error = 1502u;             /* Phase 12 item 2: the System log could not be read */
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(section(&x, "host"), "power_plan")));
    CHECK(strstr(degraded_for(&x, "host.power_plan", 0), "Win32 error 2") != NULL);
    CHECK(degraded_for(&x, "host.physical_cores", 0) != NULL);
    /* Phase 12 item 2: a log that cannot say gives nulls and one reason for both fields. */
    CHECK(yyjson_mut_is_null(get(section(&x, "host"), "last_power_on")) &&
          yyjson_mut_is_null(get(section(&x, "host"), "last_start_from_off")));
    CHECK(strstr(degraded_for(&x, "host.last_power_on", 0), "Win32 error 1502") != NULL &&
          strstr(degraded_for(&x, "host.last_start_from_off", 0), "could not be read") != NULL);
    CHECK(strstr(degraded_for(&x, "volumes", 0), "GetLogicalDriveStringsW") != NULL);
    CHECK(yyjson_mut_arr_size(section(&x, "volumes")) == 0);
    done(&x);

    /* the system snapshot fails: nothing to report, a tool error */
    setup_fake();
    fake.sys_fail_at = 2;
    call_tool(&x, "{}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "could not be read") != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);
}

static void test_inputs(void)
{
    run x;
    yyjson_mut_val *c;
    setup_fake();
    fake.volumes.count = 1;
    ctx_open();
    call_tool(&x, "{\"window_seconds\":0}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.slept_ms, 1000);
    c = get(x.call.structured, "clamped");
    CHECK(yyjson_mut_arr_size(c) == 1 && yyjson_mut_get_uint(get(yyjson_mut_arr_get(c, 0), "used")) == 1);
    done(&x);

    setup_fake();
    call_tool(&x, "{\"top_n\":5}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "unknown input \"top_n\"") != NULL);
    CHECK_EQ_INT(fake.sys_calls, 0);
    done(&x);

    setup_fake();
    call_tool(&x, "{\"window_seconds\":\"2\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "(got a string)") != NULL);
    done(&x);
    tool_ctx_close(&the_ctx);

    /* no server context */
    setup_fake();
    {
        yyjson_alc alc;
        arena_init(&x.a, 1u << 20);
        alc = json_arena_allocator(&x.a);
        memset(&x.call, 0, sizeof x.call);
        x.call.arena = &x.a;
        x.call.doc = yyjson_mut_doc_new(&alc);
        x.call.args = yyjson_doc_get_root(yyjson_read_opts((char *)"{}", 2, 0, &alc, NULL));
        x.st = tool_system_snapshot.handler(&x.call);
        CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "not available") != NULL);
        arena_free(&x.a);
    }
}

/* The first sample of a window comes only after the slot has been opened, so a first call
 * never measures its own setup (owner's rule, Phase 4): O before any C, S or P. Checked on
 * the first call, on a later call (no open at all) and when the retry wait ends. */
static size_t first_sample(void)
{
    size_t c = fake_first_call('C'), s = fake_first_call('S'), p = fake_first_call('P');
    size_t m = c < s ? c : s;
    return m < p ? m : p;
}

static void test_slot_opened_before_window(void)
{
    run x;

    setup_fake();
    fake.volumes.count = 1;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(fake_first_call('O') != SIZE_MAX);
    CHECK(fake_first_call('O') < first_sample());
    CHECK(first_sample() < fake_first_call('Z'));
    if (!(fake_first_call('O') < first_sample())) {
        (void)fprintf(stderr, "call order: %s\n", fake.call_log);
    }
    done(&x);

    /* a later call reuses the set: no open anywhere in it */
    fake.sys_calls = 0;
    fake.snap_calls = 0;
    fake.call_log_len = 0;
    memset(fake.call_log, 0, sizeof fake.call_log);
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(fake_first_call('O') == SIZE_MAX);
    CHECK(fake_first_call('C') < fake_first_call('Z'));
    done(&x);
    tool_ctx_close(&the_ctx);

    /* the open fails, the retry wait passes, and the reopen still precedes the window */
    setup_fake();
    fake.volumes.count = 1;
    fake.fail_open = true;
    ctx_open();
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    done(&x);
    fake.fail_open = false;
    fake.now_ms += PDH_SLOT_RETRY_MS + 1000u;
    fake.sys_calls = 0;
    fake.snap_calls = 0;
    fake.call_log_len = 0;
    memset(fake.call_log, 0, sizeof fake.call_log);
    call_tool(&x, "{}");
    CHECK(ok_result(&x));
    CHECK(fake_first_call('O') != SIZE_MAX && fake_first_call('O') < first_sample());
    done(&x);
    tool_ctx_close(&the_ctx);
}

int main(void)
{
    test_counters_direct();
    test_full();
    test_pdh_failures();
    test_self_check_and_other_failures();
    test_inputs();
    test_slot_opened_before_window();
    return CHECK_DONE();
}
