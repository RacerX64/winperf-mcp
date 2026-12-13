/*
 * test_process_detail_gpu_net.c - process_detail's Phase 4 fields on fake collectors: the
 * GPU set opened and sampled before the window; gpu_engines (busiest engine per type and
 * adapter, near-zero types left out, other processes ignored); gpu_dedicated_bytes summed
 * with a counter fault left out; endpoint_count; endpoints merged, filtered to the pid,
 * cut at 20; include_addresses; and each source failing on its own.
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

extern const tool_def tool_process_detail;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull
#define A "luid_0x00000000_0x0000AAAA"
#define B "luid_0x00000000_0x0000BBBB"

static pdh_result res[GC_COUNT];
static pdh_item items[GC_COUNT][10]; /* static (C6262) */
static ep_row eps[40];
static size_t ep_n;

typedef struct snap { proc_snapshot s; proc_entry procs[2]; proc_thread threads[2]; } snap;
static snap before, after;

static void add(gpu_counter c, const char *inst, double v)
{
    pdh_item *it = &items[c][res[c].count++];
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

static void ep(uint32_t pid, uint8_t proto, uint8_t state, int last, uint16_t rport)
{
    ep_row *r = &eps[ep_n++];
    memset(r, 0, sizeof *r);
    r->pid = pid; r->proto = proto; r->family = 4; r->state = state;
    r->local[0] = 192; r->local[1] = 168; r->local[2] = 1; r->local[3] = 5;
    r->local_port = (uint16_t)(50000u + ep_n);
    r->remote[0] = 203; r->remote[1] = 0; r->remote[2] = 113; r->remote[3] = (uint8_t)last;
    r->remote_port = rport;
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
    }
    fake.snaps[0] = &before.s; fake.snaps[1] = &after.s; fake.snap_count = 2;

    memset(res, 0, sizeof res); memset(items, 0, sizeof items);
    for (i = 0; i < GC_COUNT; i++) {
        res[i].ok = true; res[i].path = gpu_counter_paths[i]; res[i].items = items[i];
    }
    add(GC_ENGINE_UTIL, "pid_20_" A "_phys_0_eng_0_engtype_3D", 5.0);
    add(GC_ENGINE_UTIL, "pid_20_" A "_phys_0_eng_1_engtype_3D", 30.0);          /* busier 3D engine */
    add(GC_ENGINE_UTIL, "pid_20_" A "_phys_0_eng_3_engtype_VideoDecode", 12.0);
    add(GC_ENGINE_UTIL, "pid_20_" A "_phys_0_eng_5_engtype_Copy", 0.01);        /* rounds to 0: left out */
    add(GC_ENGINE_UTIL, "pid_10_" A "_phys_0_eng_0_engtype_3D", 80.0);          /* another process */
    add(GC_PROC_DEDICATED, "pid_20_" A "_phys_0", 100e6);
    add(GC_ADAPTER_DEDICATED, A "_phys_0", 3e9);
    fake.pdh_results = res;

    ep_n = 0;
    ep(20, EP_TCP, EP_TCP_ESTABLISHED, 9, 443);
    ep(20, EP_TCP, EP_TCP_ESTABLISHED, 10, 443);
    ep(20, EP_TCP, EP_TCP_ESTABLISHED, 11, 443);
    ep(20, EP_TCP, 3, 12, 443);                    /* SYN_SENT */
    ep(20, EP_UDP, 0, 0, 0);
    ep(20, EP_UDP, 0, 0, 0);
    ep(10, EP_TCP, EP_TCP_ESTABLISHED, 13, 443);   /* the game's: not this process */
    fake.endpoints.rows = eps;
    fake.endpoints.count = ep_n;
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
    x->st = tool_process_detail.handler(&x->call);
}

static void done(run *x) { tool_ctx_close(&x->ctx); arena_free(&x->a); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static yyjson_mut_val *get(yyjson_mut_val *o, const char *key) { return yyjson_mut_obj_get(o, key); }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static yyjson_mut_val *row(run *x, const char *list, size_t i) { return yyjson_mut_arr_get(get(data(x), list), i); }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }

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

static void test_gpu_and_endpoints(void)
{
    run x;
    setup();
    call_tool(&x, "{\"pid\": 20}");
    CHECK(ok_result(&x));
    CHECK(strncmp(fake.call_log, "OCP", 3) == 0);             /* GPU set sampled before the window */
    CHECK(yyjson_mut_arr_size(get(data(&x), "gpu_engines")) == 2);
    CHECK(str(get(row(&x, "gpu_engines", 0), "type"), "3D") && num(get(row(&x, "gpu_engines", 0), "pct")) == 30.0);
    CHECK(str(get(row(&x, "gpu_engines", 0), "adapter_luid"), "0x00000000_0x0000AAAA"));
    CHECK(str(get(row(&x, "gpu_engines", 1), "type"), "VideoDecode"));
    CHECK(num(get(data(&x), "gpu_dedicated_bytes")) == 100e6);

    CHECK(num(get(get(data(&x), "endpoint_count"), "tcp")) == 4.0 && num(get(get(data(&x), "endpoint_count"), "udp")) == 2.0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "endpoints")) == 2 && num(get(data(&x), "endpoint_list_connections")) == 4.0);
    CHECK(num(get(row(&x, "endpoints", 0), "count")) == 3.0 && str(get(row(&x, "endpoints", 0), "state"), "ESTABLISHED"));
    CHECK(str(get(row(&x, "endpoints", 1), "state"), "SYN_SENT"));
    CHECK(get(row(&x, "endpoints", 0), "remote") == NULL);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);

    setup();
    call_tool(&x, "{\"pid\": 20, \"include_addresses\": true}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "endpoints")) == 4);
    CHECK(str(get(row(&x, "endpoints", 0), "remote"), "203.0.113.12:443"));     /* SYN_SENT sorts first */
    done(&x);

    setup();
    call_tool(&x, "{\"pid\": 10}");                       /* the game: its own figures only */
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "gpu_engines")) == 1);
    CHECK(num(get(data(&x), "gpu_dedicated_bytes")) == 0.0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "endpoints")) == 1);
    done(&x);
}

static void test_caps_and_faults(void)
{
    run x;
    size_t i;
    setup();
    ep_n = 0;
    for (i = 0; i < 25; i++) ep(20, EP_TCP, EP_TCP_ESTABLISHED, 9, (uint16_t)(1000u + i));
    fake.endpoints.count = ep_n;
    add(GC_PROC_DEDICATED, "pid_20_" B "_phys_0", 3.4e12);  /* seen live: more than the card */
    add(GC_ADAPTER_DEDICATED, B "_phys_0", 1e9);
    call_tool(&x, "{\"pid\": 20}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "endpoints")) == 20);
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "truncated")) && num(get(data(&x), "endpoint_list_connections")) == 25.0);
    CHECK(num(get(data(&x), "gpu_dedicated_bytes")) == 100e6);     /* the fault left out */
    CHECK(degraded_for(&x, "gpu_dedicated_bytes") != NULL);
    done(&x);
}

static void test_failures(void)
{
    run x;
    setup();
    fake.fail_open = true;
    fake.endpoints_status = WP_ERR_IO;
    call_tool(&x, "{\"pid\": 20}");
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(data(&x), "gpu_engines")) && yyjson_mut_is_null(get(data(&x), "gpu_dedicated_bytes")));
    CHECK(degraded_for(&x, "gpu_engines") != NULL);
    CHECK(yyjson_mut_is_null(get(data(&x), "endpoint_count")) && yyjson_mut_is_null(get(data(&x), "endpoints")));
    CHECK(degraded_for(&x, "endpoint_count") != NULL);
    CHECK(get(data(&x), "threads") != NULL);              /* the rest still works */
    done(&x);

    setup();
    fake.endpoints.errors[2] = 5;                         /* one table refused */
    call_tool(&x, "{\"pid\": 20}");
    CHECK(ok_result(&x) && strstr(degraded_for(&x, "endpoint_count"), "UDP over IPv4") != NULL);
    done(&x);

    setup();
    call_tool(&x, "{\"pid\": 20, \"include_addresses\": \"yes\"}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
}

int main(void)
{
    test_gpu_and_endpoints();
    test_caps_and_faults();
    test_failures();
    return CHECK_DONE();
}
