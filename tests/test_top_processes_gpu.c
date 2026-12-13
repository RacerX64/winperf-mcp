/*
 * test_top_processes_gpu.c - top_processes' GPU columns (Phase 4) on fake collectors: the
 * GPU set sampled just outside both ends of the process window, gpu_pct as a process's
 * busiest engine over all its adapters, dedicated memory summed, sort_by=gpu, grouped
 * rows (busiest member, memory summed), and null + degraded[] when the counters fail.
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

extern const tool_def tool_top_processes;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull
#define A "luid_0x00000000_0x0000AAAA"  /* two adapters */
#define B "luid_0x00000000_0x0000BBBB"

static pdh_result results[GC_COUNT];
static pdh_item items[GC_COUNT][8]; /* static: 176 bytes each (C6262) */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[4];
    proc_thread threads[4];
} snap;
static snap before, after;

static void add(gpu_counter c, const char *instance, double value)
{
    pdh_item *it = &items[c][results[c].count++];
    (void)snprintf(it->instance, sizeof it->instance, "%s", instance);
    it->value = value;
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

static void setup(void)
{
    snap *f[2] = {&before, &after};
    size_t i;
    fake_reset();
    for (i = 0; i < 2; i++) {
        memset(f[i], 0, sizeof *f[i]);
        f[i]->s.qpc = 100u * SECOND + i * 3u * SECOND;
        f[i]->s.qpc_frequency = FREQ; f[i]->s.system_time_100ns = T0 + i * 3u * SECOND;
        f[i]->s.logical_processors = 4; f[i]->s.procs = f[i]->procs; f[i]->s.threads = f[i]->threads;
        proc(f[i], 10, "game.exe");
        proc(f[i], 20, "chrome.exe");
        proc(f[i], 21, "chrome.exe");
    }
    fake.snaps[0] = &before.s; fake.snaps[1] = &after.s; fake.snap_count = 2;

    memset(results, 0, sizeof results);
    memset(items, 0, sizeof items);
    for (i = 0; i < GC_COUNT; i++) {
        results[i].ok = true; results[i].path = gpu_counter_paths[i]; results[i].items = items[i];
    }
    add(GC_ENGINE_UTIL, "pid_10_" A "_phys_0_eng_0_engtype_3D", 80.0);          /* the game */
    add(GC_ENGINE_UTIL, "pid_20_" A "_phys_0_eng_3_engtype_VideoDecode", 12.0); /* a video tab */
    add(GC_ENGINE_UTIL, "pid_21_" A "_phys_0_eng_0_engtype_3D", 5.0);           /* two adapters: */
    add(GC_ENGINE_UTIL, "pid_21_" B "_phys_0_eng_0_engtype_3D", 30.0);          /* the busier counts */
    add(GC_PROC_DEDICATED, "pid_10_" A "_phys_0", 2000e6);
    add(GC_PROC_DEDICATED, "pid_20_" A "_phys_0", 100e6);
    add(GC_PROC_DEDICATED, "pid_21_" A "_phys_0", 50e6);                        /* summed over */
    add(GC_PROC_DEDICATED, "pid_21_" B "_phys_0", 300e6);                       /* adapters */
    fake.pdh_results = results;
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
    x->st = tool_top_processes.handler(&x->call);
}

static void done(run *x) { tool_ctx_close(&x->ctx); arena_free(&x->a); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static yyjson_mut_val *get(yyjson_mut_val *o, const char *key) { return yyjson_mut_obj_get(o, key); }
static yyjson_mut_val *row(run *x, size_t i) { return yyjson_mut_arr_get(get(get(x->call.structured, "data"), "processes"), i); }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }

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

static void test_sort_gpu(void)
{
    run x;
    setup();
    call_tool(&x, "{\"sort_by\":\"gpu\"}");
    CHECK(ok_result(&x));
    /* the set opens and samples before the first snapshot, and samples again after the last */
    CHECK(strcmp(fake.call_log, "OCPZPCR") == 0);
    CHECK(num(get(row(&x, 0), "pid")) == 10.0 && num(get(row(&x, 0), "gpu_pct")) == 80.0);
    CHECK(num(get(row(&x, 0), "gpu_dedicated_bytes")) == 2000e6);
    CHECK(num(get(row(&x, 1), "pid")) == 21.0 && num(get(row(&x, 1), "gpu_pct")) == 30.0); /* not 35 */
    CHECK(num(get(row(&x, 1), "gpu_dedicated_bytes")) == 350e6);
    CHECK(num(get(row(&x, 2), "pid")) == 20.0 && num(get(row(&x, 2), "gpu_pct")) == 12.0);
    CHECK(yyjson_mut_equals_str(get(get(x.call.structured, "data"), "sort_by"), "gpu"));
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 0);
    done(&x);
}

static void test_grouped(void)
{
    run x;
    setup();
    call_tool(&x, "{\"sort_by\":\"gpu\", \"group_by\":\"name\"}");
    CHECK(ok_result(&x));
    CHECK(num(get(row(&x, 1), "process_count")) == 2.0);
    CHECK(num(get(row(&x, 1), "gpu_pct")) == 30.0);                 /* the busiest member */
    CHECK(num(get(row(&x, 1), "gpu_dedicated_bytes")) == 450e6);    /* everyone's memory */
    done(&x);
}

static void test_default_sort_has_gpu(void)
{
    run x;
    setup();
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && num(get(row(&x, 0), "gpu_pct")) >= 0.0);
    CHECK(get(row(&x, 0), "gpu_dedicated_bytes") != NULL);
    done(&x);
}

static void test_counters_fail(void)
{
    run x;
    setup();
    fake.fail_open = true;
    call_tool(&x, "{\"sort_by\":\"gpu\"}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(row(&x, 0), "gpu_pct")) && yyjson_mut_is_null(get(row(&x, 0), "gpu_dedicated_bytes")));
    CHECK(degraded_for(&x, "processes.gpu_pct") != NULL && degraded_for(&x, "processes.gpu_dedicated_bytes") != NULL);
    CHECK(strstr(degraded_for(&x, "processes.gpu_pct"), "GPU counters unavailable") != NULL);
    CHECK(get(row(&x, 0), "cpu_pct_total") != NULL);                /* the rest still works */
    done(&x);

    setup();
    fake.fail_collect = true;                                        /* opened, then a sample fails */
    call_tool(&x, "{}");
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(row(&x, 0), "gpu_pct")));
    done(&x);
}

int main(void)
{
    test_sort_gpu();
    test_grouped();
    test_default_sort_has_gpu();
    test_counters_fail();
    return CHECK_DONE();
}
