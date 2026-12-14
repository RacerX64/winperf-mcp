/* test_process_detail.c - the process_detail tool against hand-made snapshots and a fake
 * proc_info (collector_ops_fake). */
#include <math.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_process_detail;

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull
#define OLD (T0 - 1000u * SECOND)
#define SELF_PID 4242u /* tests/support/platform_fake.c */

/* ---- hand-made snapshots ----------------------------------------------------------------- */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[32];
    proc_thread threads[64];
} snap;

static void snap_init(snap *f, uint64_t qpc, uint64_t wall)
{
    memset(f, 0, sizeof *f);
    f->s.qpc = qpc;
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = wall;
    f->s.logical_processors = 8;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
}

static proc_entry *proc(snap *f, uint32_t pid, uint32_t parent, const char *name, uint64_t created)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    p->pid = pid;
    p->parent_pid = parent;
    p->create_time_100ns = created;
    p->first_thread = f->s.thread_count;
    p->session_id = 1;
    p->private_ws_bytes = 4096;
    p->commit_bytes = 8192;
    p->handle_count = 33;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    return p;
}

static proc_thread *thread(snap *f, uint32_t tid, uint64_t created, uint64_t cpu, uint32_t switches)
{
    proc_entry *p = &f->procs[f->s.proc_count - 1];
    proc_thread *t = &f->threads[f->s.thread_count++];
    t->tid = tid;
    t->create_time_100ns = created;
    t->user_100ns = cpu;
    t->context_switches = switches;
    t->priority = 8;
    t->state = 2;
    p->user_100ns += cpu;
    p->io_read_bytes += cpu / 1000u;
    p->thread_count++;
    return t;
}

static snap before, after;

/* Two snapshots 2 s apart (CPU figures: share of one core over the 2 s). */
static void build_machine(void)
{
    int i;
    uint32_t c;
    snap_init(&before, 0, T0);
    snap_init(&after, 2u * FREQ, T0 + 2 * SECOND);
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &before : &after;
        uint64_t k = (uint64_t)i; /* 0 before, 1 after */
        proc_thread *t;
        proc(f, 0, 0, "System Idle Process", 0);
        thread(f, 0, 0, 0, 0);
        proc(f, 4, 0, "System", OLD);
        thread(f, 8, OLD, 0, 0);
        /* the target: explorer (900) started it, then exited */
        proc(f, 100, 900, "spin.exe", OLD + SECOND);
        thread(f, 101, OLD + SECOND, 10 * SECOND + k * 2 * SECOND, 5 + (uint32_t)k * 4); /* 100%, 2/s */
        t = thread(f, 102, OLD + SECOND, SECOND + k * SECOND / 2, 0);                    /* 25% */
        t->state = PROC_THREAD_WAITING;
        t->wait_reason = 6; /* UserRequest */
        t = thread(f, 104, OLD + SECOND, 0, 0);
        t->state = 9;       /* not documented: "code 9" */
        if (i == 1) {
            t = thread(f, 103, T0 + SECOND, SECOND / 10, 1); /* started in the window: 5% */
            t->state = PROC_THREAD_WAITING;
            t->wait_reason = 12;
        }
        proc(f, 200, 4, "svc.exe", OLD + 2 * SECOND);        /* hosts services; parent System */
        thread(f, 201, OLD + 2 * SECOND, 0, 0);
        proc(f, 50, 4, "newer.exe", T0 - SECOND);            /* created after 300 */
        thread(f, 51, T0 - SECOND, 0, 0);
        proc(f, 300, 50, "orphan.exe", OLD + 3 * SECOND);    /* its pid-50 parent is a newer process */
        thread(f, 301, OLD + 3 * SECOND, 0, 0);
        proc(f, 500, 4, "frozen.exe", OLD);
        t = thread(f, 501, OLD, 0, 0);
        t->state = PROC_THREAD_WAITING;
        t->wait_reason = PROC_WAIT_SUSPENDED;
        for (c = 0; c < 10; c++) {                           /* a chain 1000 <- 1001 <- ... <- 1009 */
            proc(f, 1000 + c, c == 0 ? 0 : 999 + c, "chain.exe", OLD + c);
            thread(f, 2000 + c, OLD + c, 0, 0);
        }
        if (i == 0) {
            proc(f, 700, 4, "gone.exe", OLD);
            thread(f, 701, OLD, 0, 0);
        }
        proc(f, SELF_PID, 4, "winperf-mcp.exe", OLD);
        thread(f, 4243, OLD, 0, 0);
        proc_snapshot_sort(&f->s);
    }
}

static char path_text[] = "C:\\Program Files\\Spin\\spin\xe2\x80\xae" "exe.gnp\x1b[0m.exe";
static char package_text[] = "Spin.App_1.0.0.0_x64__abc";

static void setup_fake(void)
{
    fake_reset();
    build_machine();
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
    fake.services[0].pid = 200; fake.services[0].name = "Spooler";
    fake.services[1].pid = 200; fake.services[1].name = "Audiosrv";
    fake.service_count = 2;
    /* every handle-based fact readable */
    fake.pinfo.same_process = true;
    fake.pinfo.image.ok = true;
    fake.pinfo.image_path = path_text;
    fake.pinfo.package.ok = true;
    fake.pinfo.priority.ok = true;
    fake.pinfo.priority_class = 0x20u;
    fake.pinfo.affinity.ok = true;
    fake.pinfo.affinity_mask = 0xFFu;
    fake.pinfo.power.ok = true;
    fake.pinfo.power_version = 1;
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
    x->st = tool_process_detail.handler(&x->call);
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

static yyjson_mut_val *data(run *x)
{
    return get(x->call.structured, "data");
}

static const char *str(yyjson_mut_val *o, const char *k)
{
    const char *s = yyjson_mut_get_str(get(o, k));
    return s != NULL ? s : "(not a string)";
}

static bool ok_result(run *x)
{
    return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL;
}

/* The reason of the degraded[] entry whose `fields` list names `field`, or NULL. */
static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) {
                return str(e, "reason");
            }
        }
    }
    return NULL;
}

static size_t degraded_count(run *x)
{
    return yyjson_mut_arr_size(get(x->call.structured, "degraded"));
}

static bool tool_error(run *x, const char *says)
{
    if (x->st == WP_OK && x->call.is_error && strstr(x->call.error_text, says) != NULL) {
        return true;
    }
    (void)fprintf(stderr, "expected a tool error with \"%s\", got \"%s\"\n", says, x->call.error_text);
    return false;
}

/* ---- tests -------------------------------------------------------------------------------- */

static void test_everything_readable(void)
{
    run x;
    yyjson_mut_val *t, *chain;
    setup_fake();
    fake.pinfo.power_control_mask = 1;
    fake.pinfo.power_state_mask = 1;
    call_tool(&x, "{\"pid\":100}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.slept_ms, 3000);
    CHECK_EQ_INT(fake.pinfo_calls, 1);
    CHECK_EQ_INT(fake.pinfo_last_pid, 100);
    CHECK(fake.pinfo_last_create == OLD + SECOND); /* identity checked against the snapshot */
    CHECK_EQ_INT(fake.mod_calls, 0);                /* nothing more opened by default */
    CHECK(degraded_count(&x) == 0);
    CHECK(strcmp(str(data(&x), "name"), "spin.exe") == 0);
    CHECK(!yyjson_mut_get_bool(get(data(&x), "is_self")));
    /* a path keeps its spaces; the reversal and the escape are replaced */
    CHECK(strcmp(str(data(&x), "image_path"), "C:\\Program Files\\Spin\\spin?exe.gnp?[0m.exe") == 0);
    CHECK(yyjson_mut_is_null(get(data(&x), "package"))); /* not packaged: null, not degraded */
    CHECK(strcmp(str(data(&x), "priority_class"), "Normal") == 0);
    CHECK(strcmp(str(data(&x), "affinity_mask"), "0xFF") == 0);
    CHECK(yyjson_mut_get_bool(get(data(&x), "eco_qos")));
    CHECK(!yyjson_mut_get_bool(get(data(&x), "suspended")));
    CHECK_EQ_INT(yyjson_mut_get_uint(get(data(&x), "session")), 1);
    CHECK(strncmp(str(data(&x), "started_utc"), "20", 2) == 0);
    /* 2 s of thread CPU + 0.5 s + 0.1 s over a 2 s window: 130% of one core, of 8 */
    CHECK(fabs(yyjson_mut_get_real(get(data(&x), "cpu_pct_of_one_core")) - 130.0) < 0.01);
    CHECK(fabs(yyjson_mut_get_real(get(data(&x), "cpu_pct_total")) - 130.0 / 8.0) < 0.01);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(data(&x), "handles")), 33);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(data(&x), "thread_count")), 4);
    chain = get(data(&x), "parent_chain");
    CHECK(yyjson_mut_arr_size(chain) == 0);  /* explorer (900) is gone */
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "parent_exited") == 0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "services")) == 0);
    /* threads, busiest first */
    CHECK(yyjson_mut_arr_size(get(data(&x), "threads")) == 4);
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 0);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(t, "tid")), 101);
    CHECK(fabs(yyjson_mut_get_real(get(t, "cpu_pct_of_one_core")) - 100.0) < 0.01);
    CHECK(fabs(yyjson_mut_get_real(get(t, "ctx_switches_per_s")) - 2.0) < 0.01);
    CHECK(strcmp(str(t, "state"), "Running") == 0 && yyjson_mut_is_null(get(t, "wait_reason")));
    CHECK(get(t, "start_module") == NULL);  /* only with the opt-in */
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 1);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(t, "tid")), 102);
    CHECK(strcmp(str(t, "state"), "Wait") == 0 && strcmp(str(t, "wait_reason"), "UserRequest") == 0);
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 2);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(t, "tid")), 103); /* started in the window: its whole life */
    CHECK(fabs(yyjson_mut_get_real(get(t, "cpu_pct_of_one_core")) - 5.0) < 0.01);
    CHECK(strcmp(str(t, "wait_reason"), "WrSuspended") == 0);
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 3);
    CHECK(strcmp(str(t, "state"), "code 9") == 0);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    done(&x);

    /* top_threads cuts the list; that is the request, not truncation (thread_count says 4) */
    setup_fake();
    call_tool(&x, "{\"pid\":100,\"top_threads\":1,\"window_seconds\":1}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "threads")) == 1);
    CHECK(!yyjson_mut_get_bool(get(x.call.structured, "truncated")));
    CHECK(!yyjson_mut_get_bool(get(data(&x), "eco_qos"))); /* masks 0: the system decides */
    CHECK_EQ_INT(fake.slept_ms, 1000);
    done(&x);
}

static void test_refused_open(void)
{
    static const char *const fields[] = {"image_path", "package", "priority_class", "affinity_mask", "eco_qos"};
    run x;
    size_t i;
    const char *reason;

    /* unelevated against a service: every handle field null, all five in one entry */
    setup_fake();
    memset(&fake.pinfo, 0, sizeof fake.pinfo);
    fake.pinfo.open_error = 5;
    call_tool(&x, "{\"pid\":200}", true);
    CHECK(ok_result(&x));
    CHECK(degraded_count(&x) == 1);
    /* the five handle fields and, since Phase 9, the five version fields (no image path) */
    CHECK(yyjson_mut_arr_size(get(yyjson_mut_arr_get(get(x.call.structured, "degraded"), 0), "fields")) == 10);
    for (i = 0; i < 5; i++) {
        CHECK(yyjson_mut_is_null(get(data(&x), fields[i])));
        reason = degraded_for(&x, fields[i]);
        CHECK(reason != NULL && strstr(reason, "access denied (Win32 error 5)") != NULL &&
              strstr(reason, "elevated") != NULL);
    }
    /* what needs no handle is still there */
    CHECK(yyjson_mut_arr_size(get(data(&x), "services")) == 2);
    CHECK(strcmp(yyjson_mut_get_str(yyjson_mut_arr_get(get(data(&x), "services"), 0)), "Audiosrv") == 0);
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "root") == 0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "parent_chain")) == 1);
    CHECK(strcmp(str(yyjson_mut_arr_get(get(data(&x), "parent_chain"), 0), "name"), "System") == 0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "threads")) == 1);
    done(&x);

    /* the pid was reused between the window and the open */
    setup_fake();
    memset(&fake.pinfo, 0, sizeof fake.pinfo);
    call_tool(&x, "{\"pid\":200}", true);
    CHECK(ok_result(&x));
    reason = degraded_for(&x, "image_path");
    CHECK(reason != NULL && strstr(reason, "reused") != NULL);
    done(&x);

    /* System Idle Process: error 87, said plainly; a root with no chain */
    setup_fake();
    memset(&fake.pinfo, 0, sizeof fake.pinfo);
    fake.pinfo.open_error = 87;
    call_tool(&x, "{\"pid\":0}", true);
    CHECK(ok_result(&x));
    reason = degraded_for(&x, "image_path");
    CHECK(reason != NULL && strstr(reason, "System Idle Process") != NULL);
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "root") == 0);
    CHECK(yyjson_mut_arr_size(get(data(&x), "parent_chain")) == 0);
    done(&x);

    /* opened, but a minimal process (no image file) and one refused call */
    setup_fake();
    fake.pinfo.image.ok = false;
    fake.pinfo.image.error = 31;
    fake.pinfo.image_path = NULL;
    fake.pinfo.package.ok = false;
    fake.pinfo.package.error = 5;
    fake.pinfo.priority_class = 0x1234u; /* not a documented class */
    call_tool(&x, "{\"pid\":4}", true);
    CHECK(ok_result(&x));
    CHECK(degraded_count(&x) == 2);
    reason = degraded_for(&x, "image_path");
    CHECK(reason != NULL && strstr(reason, "no image file") != NULL);
    reason = degraded_for(&x, "package");
    CHECK(reason != NULL && strstr(reason, "GetPackageFullName refused: access denied") != NULL);
    CHECK(strcmp(str(data(&x), "priority_class"), "code 0x1234") == 0);
    CHECK(yyjson_mut_is_null(get(data(&x), "image_path")));
    done(&x);

    /* a packaged app */
    setup_fake();
    fake.pinfo.packaged = true;
    fake.pinfo.package_full_name = package_text;
    call_tool(&x, "{\"pid\":100}", true);
    CHECK(ok_result(&x));
    CHECK(strcmp(str(data(&x), "package"), package_text) == 0);
    done(&x);
}

static void test_parent_chain(void)
{
    run x;
    yyjson_mut_val *chain;

    setup_fake();
    call_tool(&x, "{\"pid\":1009}", true);
    CHECK(ok_result(&x));
    chain = get(data(&x), "parent_chain");
    CHECK(yyjson_mut_arr_size(chain) == 8);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(chain, 0), "pid")), 1008);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(chain, 7), "pid")), 1001);
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "max_depth") == 0); /* 1000 exists */
    done(&x);

    setup_fake();
    call_tool(&x, "{\"pid\":1008}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "parent_chain")) == 8); /* exactly 8, then the root */
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "root") == 0);
    done(&x);

    /* pid 50 exists but was created after its "child": the real parent is gone */
    setup_fake();
    call_tool(&x, "{\"pid\":300}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_arr_size(get(data(&x), "parent_chain")) == 0);
    CHECK(strcmp(str(data(&x), "parent_chain_end"), "parent_exited") == 0);
    done(&x);
}

static void test_states_and_self(void)
{
    run x;
    setup_fake();
    call_tool(&x, "{\"pid\":500}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_get_bool(get(data(&x), "suspended")));
    CHECK(strcmp(str(yyjson_mut_arr_get(get(data(&x), "threads"), 0), "wait_reason"), "Suspended") == 0);
    done(&x);

    setup_fake();
    call_tool(&x, "{\"pid\":4242}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_get_bool(get(data(&x), "is_self")));
    done(&x);
}

static void test_thread_modules(void)
{
    run x;
    yyjson_mut_val *t;
    const char *reason;

    setup_fake();
    fake.mod_stage = PI_STAGE_DONE;
    fake.mod_name = "spin\xe2\x80\x8b.dll"; /* a zero-width space (Cf): replaced, like all text */
    call_tool(&x, "{\"pid\":100,\"include_thread_modules\":true,\"top_threads\":2}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.mod_calls, 1);
    CHECK_EQ_INT(fake.mod_last_access, 0x0040); /* THREAD_QUERY_INFORMATION, as measured */
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 0);
    CHECK(strcmp(str(t, "start_module"), "spin?.dll") == 0);
    CHECK(degraded_count(&x) == 0);
    done(&x);

    /* refused: null for each thread, one entry for the field */
    setup_fake();
    fake.mod_stage = PI_STAGE_OPEN_PROCESS;
    fake.mod_error = 5;
    call_tool(&x, "{\"pid\":100,\"include_thread_modules\":true}", true);
    CHECK(ok_result(&x));
    t = yyjson_mut_arr_get(get(data(&x), "threads"), 0);
    CHECK(get(t, "start_module") != NULL && yyjson_mut_is_null(get(t, "start_module")));
    CHECK(degraded_count(&x) == 1);
    reason = degraded_for(&x, "start_module");
    CHECK(reason != NULL && strstr(reason, "4 of 4 threads") != NULL &&
          strstr(reason, "PROCESS_QUERY_INFORMATION") != NULL && strstr(reason, "access denied") != NULL);
    done(&x);

    /* an NTSTATUS is shown in hex */
    setup_fake();
    fake.mod_stage = PI_STAGE_START_ADDRESS;
    fake.mod_error = 0xC0000022u;
    call_tool(&x, "{\"pid\":100,\"include_thread_modules\":true}", true);
    CHECK(ok_result(&x));
    reason = degraded_for(&x, "start_module");
    CHECK(reason != NULL && strstr(reason, "NTSTATUS 0xC0000022") != NULL);
    done(&x);

    /* false is the same as absent */
    setup_fake();
    call_tool(&x, "{\"pid\":100,\"include_thread_modules\":false}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.mod_calls, 0);
    done(&x);
}

static void test_missing_and_exited(void)
{
    run x;
    setup_fake();
    call_tool(&x, "{\"pid\":12345}", true);
    CHECK(tool_error(&x, "no process with pid 12345"));
    CHECK_EQ_INT(fake.snap_calls, 1); /* before any window */
    CHECK_EQ_INT(fake.slept_ms, 0);
    CHECK_EQ_INT(fake.pinfo_calls, 0);
    done(&x);

    setup_fake();
    call_tool(&x, "{\"pid\":700}", true);
    CHECK(tool_error(&x, "process 700 exited during the 3 s window"));
    CHECK_EQ_INT(fake.pinfo_calls, 0);
    done(&x);

    /* the same pid, but a different process after the window */
    setup_fake();
    {
        size_t i;
        for (i = 0; i < after.s.proc_count; i++) {
            if (after.procs[i].pid == 300) after.procs[i].create_time_100ns = T0 + SECOND;
        }
    }
    call_tool(&x, "{\"pid\":300}", true);
    CHECK(tool_error(&x, "exited during"));
    done(&x);

    setup_fake();
    fake.fail_snapshot_at = 1;
    call_tool(&x, "{\"pid\":100}", true);
    CHECK(tool_error(&x, "could not be read"));
    done(&x);

    setup_fake();
    fake.fail_snapshot_at = 2;
    call_tool(&x, "{\"pid\":100}", true);
    CHECK(tool_error(&x, "could not be read"));
    done(&x);

    setup_fake();
    call_tool(&x, "{\"pid\":100}", false);
    CHECK(tool_error(&x, "not available"));
    done(&x);
}

static void test_inputs(void)
{
    static const struct { const char *args; const char *says; } bad[] = {
        {"{}", "invalid input pid: is required"},
        {"{\"pid\":-1}", "invalid input pid: must be 0 to 4294967295 (got -1)"},
        {"{\"pid\":4294967296}", "(got 4294967296)"},
        {"{\"pid\":\"100\"}", "(got a string)"},
        {"{\"pid\":null}", "invalid input pid: is required"}, /* null: not given (Phase 14) */
        {"{\"pid\":100,\"include_thread_modules\":\"yes\"}", "invalid input include_thread_modules"},
        /* a wrong type for the input that routes to the front-end (svc_policy.c): refused there */
        {"{\"pid\":100,\"include_command_line\":\"yes\"}",
         "invalid input include_command_line: must be true or false (got a string)"},
        {"{\"pid\":100,\"include_environment\":true}", "unknown input \"include_environment\""},
        {"{\"pid\":100,\"top_threads\":2.5}", "must be a whole number"},
    };
    run x;
    size_t i;
    yyjson_mut_val *c;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setup_fake();
        call_tool(&x, bad[i].args, true);
        if (!tool_error(&x, bad[i].says)) {
            (void)fprintf(stderr, "  (case %u)\n", (unsigned)i);
            CHECK(0); /* Phase 14: this only printed; a wrong sentence did not fail the test */
        }
        CHECK_EQ_INT(fake.snap_calls, 0); /* refused before any sampling */
        done(&x);
    }

    setup_fake();
    call_tool(&x, "{\"pid\":100,\"window_seconds\":30,\"top_threads\":50}", true);
    CHECK(ok_result(&x));
    CHECK_EQ_INT(fake.slept_ms, 10000);
    c = get(x.call.structured, "clamped");
    CHECK(yyjson_mut_arr_size(c) == 2);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(c, 0), "used")), 10);
    CHECK_EQ_INT(yyjson_mut_get_uint(get(yyjson_mut_arr_get(c, 1), "used")), 20);
    done(&x);
}

static void test_zero_window_and_services_down(void)
{
    run x;
    setup_fake();
    after.s.qpc = before.s.qpc;
    fake.services_status = WP_ERR_IO;
    fake.services_error = 1062;
    call_tool(&x, "{\"pid\":200}", true);
    CHECK(ok_result(&x));
    CHECK(yyjson_mut_is_null(get(data(&x), "cpu_pct_total")));
    CHECK(yyjson_mut_is_null(get(data(&x), "io_read_bytes_per_s")));
    CHECK(yyjson_mut_is_null(get(yyjson_mut_arr_get(get(data(&x), "threads"), 0), "cpu_pct_of_one_core")));
    CHECK(degraded_for(&x, "cpu_pct_total") != NULL);
    CHECK(degraded_for(&x, "services") != NULL && strstr(degraded_for(&x, "services"), "1062") != NULL);
    CHECK(yyjson_mut_arr_size(get(data(&x), "services")) == 0);
    done(&x);
}

int main(void)
{
    test_everything_readable();
    test_refused_open();
    test_parent_chain();
    test_states_and_self();
    test_thread_modules();
    test_missing_and_exited();
    test_inputs();
    test_zero_window_and_services_down();
    return CHECK_DONE();
}
