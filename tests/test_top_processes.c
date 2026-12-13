/* test_top_processes.c - the top_processes tool against hand-made snapshots (collector_ops_fake). */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_top_processes;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull
#define SELF_PID 4242u /* tests/support/platform_fake.c */

/* ---- hand-made snapshots ----------------------------------------------------------------- */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[16];
    proc_thread threads[32];
} snap;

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

static proc_entry *proc(snap *f, uint32_t pid, const char *name, uint64_t created)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    p->pid = pid;
    p->create_time_100ns = created;
    p->first_thread = f->s.thread_count;
    p->private_ws_bytes = (uint64_t)pid * 1000u;
    p->handle_count = 10;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    return p;
}

/* A thread of the last process, with `cpu` ticks of CPU so far. */
static proc_thread *thread(snap *f, uint32_t tid, uint64_t cpu)
{
    proc_entry *p = &f->procs[f->s.proc_count - 1];
    proc_thread *t = &f->threads[f->s.thread_count++];
    t->tid = tid;
    t->create_time_100ns = p->create_time_100ns;
    t->user_100ns = cpu;
    t->state = 2;
    p->user_100ns += cpu;
    p->thread_count++;
    return t;
}

static snap before, after;

/* A machine three seconds apart (CPU figures: share of one core over the 3 s). */
static void build_machine(void)
{
    const uint64_t old = T0 - 100 * SECOND;
    int i;
    snap_init(&before, 0, T0);
    snap_init(&after, 3u * FREQ, T0 + 3 * SECOND);
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &before : &after;
        uint64_t k = (uint64_t)i; /* 0 before, 1 after: CPU used during the window */
        proc_thread *t;
        proc(f, 100, "spinner.exe", old);           /* one thread at 100% */
        thread(f, 101, 5 * SECOND + k * 3 * SECOND);
        thread(f, 102, 0);
        proc(f, 200, "busy.exe", old);              /* four threads at 60% each */
        thread(f, 201, k * 18 * SECOND / 10);
        thread(f, 202, k * 18 * SECOND / 10);
        thread(f, 203, k * 18 * SECOND / 10);
        thread(f, 204, k * 18 * SECOND / 10);
        proc(f, 300, "chrome.exe", old);            /* 10%, 20%, 30% */
        thread(f, 301, k * 3 * SECOND / 10);
        proc(f, 310, "Chrome.exe", old);
        thread(f, 311, k * 6 * SECOND / 10);
        proc(f, 320, "chrome.exe", old);
        thread(f, 321, k * 9 * SECOND / 10);
        proc(f, 400, "svchost.exe", old);
        thread(f, 401, 0);
        proc(f, 500, "frozen.exe", old);            /* suspended */
        t = thread(f, 501, 0);
        t->state = PROC_THREAD_WAITING;
        t->wait_reason = PROC_WAIT_SUSPENDED;
        proc(f, 600, "photo\xe2\x80\xae" "gnp.exe\x1b[1m", old); /* a reversed, escaped name */
        thread(f, 601, 0);
        if (i == 0) {
            proc(f, 700, "gone.exe", old);          /* exits during the window */
            thread(f, 701, 0);
        } else {
            proc(f, 800, "new.exe", T0 + SECOND);   /* starts during the window */
            thread(f, 801, SECOND / 10);
        }
        proc(f, SELF_PID, "winperf-mcp.exe", old);
        thread(f, 4243, 0);
        proc(f, 0, "System Idle Process", 0);       /* the idle time: no row */
        thread(f, 0, k * 60 * SECOND);
        proc_snapshot_sort(&f->s);
    }
}

static void setup_fake(void)
{
    fake_reset();
    build_machine();
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
    fake.services[0].pid = 400; fake.services[0].name = "Dnscache";
    fake.services[1].pid = 400; fake.services[1].name = "Dhcp";
    fake.service_count = 2;
    fake.foreground = 100;
}

/* ---- calling the tool --------------------------------------------------------------------- */

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const char *json_args, bool with_ctx)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = with_ctx ? &x->ctx : NULL;
    x->st = tool_top_processes.handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k)
{
    return yyjson_mut_obj_get(o, k);
}

static yyjson_mut_val *rows(run *x)
{
    return get(get(x->call.structured, "data"), "processes");
}

static yyjson_mut_val *row_at(run *x, size_t i)
{
    return yyjson_mut_arr_get(rows(x), i);
}

static yyjson_mut_val *row_pid(run *x, uint32_t pid)
{
    yyjson_mut_val *r;
    size_t i, max;
    yyjson_mut_arr_foreach(rows(x), i, max, r) {
        if (yyjson_mut_get_uint(get(r, "pid")) == pid) return r;
    }
    return NULL;
}

static double num(yyjson_mut_val *o, const char *k)
{
    return yyjson_mut_get_real(get(o, k));
}

static bool ok_result(run *x)
{
    return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL;
}

/* ---- tests -------------------------------------------------------------------------------- */

static void test_sort_cpu_and_core_peg(void)
{
    run x;
    setup_fake();
    call_tool(&x, "{}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(yyjson_mut_get_uint(row_at(&x, 0) ? get(row_at(&x, 0), "pid") : NULL), 200); /* 240% */
    CHECK_EQ_INT(yyjson_mut_get_uint(get(row_at(&x, 1), "pid")), 100);
    CHECK(fabs(num(row_at(&x, 0), "cpu_pct_of_one_core") - 240.0) < 0.01);
    CHECK(fabs(num(row_at(&x, 1), "cpu_pct_total") - 100.0 / 24.0) < 0.001);
    CHECK_EQ_INT(fake.slept_ms, 3000);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(x.call.structured, "window_ms_actual")), 3000);
    CHECK(strcmp(yyjson_mut_get_str(get(get(x.call.structured, "data"), "sort_by")), "cpu") == 0);
    done(&x);

    /* the point of the tool: one saturated thread at a low total comes first */
    setup_fake();
    call_tool(&x, "{\"sort_by\":\"core_peg\"}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(yyjson_mut_get_uint(get(row_at(&x, 0), "pid")), 100);
    CHECK(fabs(num(row_at(&x, 0), "hottest_thread_pct") - 100.0) < 0.01);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(row_at(&x, 1), "pid")), 200);
    CHECK(fabs(num(row_at(&x, 1), "hottest_thread_pct") - 60.0) < 0.01);
    done(&x);
}

static void test_flags_services_and_names(void)
{
    run x;
    yyjson_mut_val *r;
    setup_fake();
    call_tool(&x, "{\"top_n\":25}", true);
    CHECK(ok_result(&x));
    r = row_pid(&x, 400);
    CHECK(r != NULL && yyjson_mut_arr_size(get(r, "services")) == 2);
    CHECK(strcmp(yyjson_mut_get_str(yyjson_mut_arr_get(get(r, "services"), 0)), "Dhcp") == 0);
    CHECK(yyjson_mut_get_bool(get(row_pid(&x, 100), "is_foreground")));
    CHECK(!yyjson_mut_get_bool(get(row_pid(&x, 200), "is_foreground")));
    CHECK(yyjson_mut_get_bool(get(row_pid(&x, 500), "suspended")));
    CHECK(!yyjson_mut_get_bool(get(row_pid(&x, 100), "suspended")));
    CHECK(yyjson_mut_get_bool(get(row_pid(&x, SELF_PID), "is_self")));
    CHECK(strcmp(yyjson_mut_get_str(get(row_pid(&x, 600), "name")), "photo?gnp.exe?[1m") == 0);
    CHECK(strcmp(yyjson_mut_get_str(get(row_pid(&x, 800), "window_status")), "started") == 0);
    CHECK(yyjson_mut_arr_size(get(get(x.call.structured, "data"), "exited_in_window")) == 1);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(get(get(x.call.structured, "data"),
                                                                 "exited_in_window"), 0), "pid")), 700);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(get(x.call.structured, "data"), "process_count")), 11);
    CHECK(row_pid(&x, 0) == NULL); /* the Idle process is counted but never ranked */
    CHECK(yyjson_mut_arr_size(rows(&x)) == 10);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(get(row_pid(&x, 100), "process_count") == NULL); /* only grouped rows have it */
    done(&x);
}

static void test_group_by_name(void)
{
    run x;
    yyjson_mut_val *r;
    size_t i, max;
    yyjson_mut_val *p;
    bool seen[3] = {false, false, false};
    setup_fake();
    call_tool(&x, "{\"group_by\":\"name\",\"top_n\":25}", true);
    CHECK(ok_result(&x));
    r = row_pid(&x, 320); /* named after the busiest chrome */
    CHECK(r != NULL);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(r, "process_count")), 3);
    CHECK(fabs(num(r, "cpu_pct_of_one_core") - 60.0) < 0.01);
    CHECK(fabs(num(r, "hottest_thread_pct") - 30.0) < 0.01);
    yyjson_mut_arr_foreach(get(r, "pids"), i, max, p) {
        uint32_t v = (uint32_t)yyjson_mut_get_uint(p);
        if (v == 300) seen[0] = true;
        if (v == 310) seen[1] = true; /* "Chrome.exe": same name without regard to case */
        if (v == 320) seen[2] = true;
    }
    CHECK(seen[0] && seen[1] && seen[2]);
    CHECK(row_pid(&x, 300) == NULL && row_pid(&x, 310) == NULL);
    CHECK(strcmp(yyjson_mut_get_str(get(get(x.call.structured, "data"), "group_by")), "name") == 0);
    done(&x);
}

static void test_cut_and_clamp(void)
{
    run x;
    yyjson_mut_val *c;
    setup_fake();
    call_tool(&x, "{\"top_n\":1}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(rows(&x)) == 1);
    /* the top_n cut is the request, not truncation (schema_version 2) */
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK_EQ_INT(yyjson_mut_get_uint(get(get(x.call.structured, "data"), "exited_count")), 1);
    done(&x);

    setup_fake();
    call_tool(&x, "{\"window_seconds\":30,\"top_n\":0}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.slept_ms, 10000);
    c = get(x.call.structured, "clamped");
    CHECK(yyjson_mut_arr_size(c) == 2);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(c, 0), "used")), 10);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(c, 1), "used")), 1);
    done(&x);
}

/* truncated is set by a server cap: here one svchost row with 33 services, over the 32
 * a row lists. */
static void test_caps(void)
{
    static const char *const names[33] = {
        "s00", "s01", "s02", "s03", "s04", "s05", "s06", "s07", "s08", "s09", "s10",
        "s11", "s12", "s13", "s14", "s15", "s16", "s17", "s18", "s19", "s20", "s21",
        "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30", "s31", "s32"};
    run x;
    size_t i;
    setup_fake();
    for (i = 0; i < 33; i++) {
        fake.services[i].pid = 400;
        fake.services[i].name = names[i];
    }
    fake.service_count = 33;
    call_tool(&x, "{\"top_n\":25}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(row_pid(&x, 400), "services")) == 32);
    CHECK(yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);

    /* the same machine with the svchost row cut away by top_n: nothing capped is shown */
    setup_fake();
    for (i = 0; i < 33; i++) {
        fake.services[i].pid = 400;
        fake.services[i].name = names[i];
    }
    fake.service_count = 33;
    call_tool(&x, "{\"top_n\":1}", true);
    CHECK(ok_result(&x));
    CHECK(row_pid(&x, 400) == NULL);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);
}

static void test_refused_inputs(void)
{
    static const struct { const char *args; const char *says; } bad[] = {
        {"{\"sort_by\":\"disk\"}", "must be one of: cpu, core_peg, memory, io, context_switches, gpu"},
        {"{\"group_by\":\"app\"}", "must be one of: process, name"},
        {"{\"include_command_line\":true}", "unknown input \"include_command_line\""},
        {"{\"window_seconds\":\"3\"}", "must be a whole number (got a string)"},
        {"{\"top_n\":2.5}", "must be a whole number"},
        {"{\"window_seconds\":null}", "(got null)"},
    };
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        run x;
        setup_fake();
        call_tool(&x, bad[i].args, true);
        if (!(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, bad[i].says) != NULL)) {
            (void)fprintf(stderr, "case %u: got \"%s\"\n", (unsigned)i, x.call.error_text);
            CHECK(0);
        }
        CHECK_EQ_INT(fake.snap_calls, 0); /* refused before any sampling */
        done(&x);
    }
}

static void test_failures(void)
{
    run x;
    yyjson_mut_val *deg;
    /* service list unavailable: rows still come, without services, and it says so */
    setup_fake();
    fake.services_status = WP_ERR_IO;
    fake.services_error = 1062;
    call_tool(&x, "{\"top_n\":25}", true);
    CHECK(ok_result(&x));
    deg = get(x.call.structured, "degraded");
    CHECK(yyjson_mut_arr_size(deg) == 1);
    CHECK(strstr(yyjson_mut_get_str(get(yyjson_mut_arr_get(deg, 0), "reason")), "Win32 error 1062") != NULL);
    CHECK(yyjson_mut_arr_size(get(row_pid(&x, 400), "services")) == 0);
    done(&x);

    /* the second snapshot fails: a tool error */
    setup_fake();
    fake.fail_snapshot_at = 2;
    call_tool(&x, "{}", true);
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "could not be read") != NULL);
    done(&x);

    /* no server context */
    setup_fake();
    call_tool(&x, "{}", false);
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "not available") != NULL);
    done(&x);

    /* a zero-length window: rates null, and degraded says why */
    setup_fake();
    after.s.qpc = before.s.qpc;
    call_tool(&x, "{\"top_n\":25}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(row_pid(&x, 100), "cpu_pct_total")));
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 1);
    done(&x);
}

int main(void)
{
    test_sort_cpu_and_core_peg();
    test_flags_services_and_names();
    test_group_by_name();
    test_cut_and_clamp();
    test_caps();
    test_refused_inputs();
    test_failures();
    return CHECK_DONE();
}
