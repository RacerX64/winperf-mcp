/*
 * test_privacy_tools.c - rule P1 in the tools, on fake collectors (Phase 12a item 2, build\p12a-batch3.md;
 * the engineering team's conditions of 2026-12-06):
 *  - both routes: each handler run as the front-end and as the service (ctx.via_service), masked alike;
 *  - process_detail: image_path masked, and the version still read from the program under the profile
 *    folder (the real path stays inside the server); the command line masked from its raw text,
 *    command_line_chars still the length Windows returned;
 *  - services_overview: executable and arguments masked; the version read from the unmasked path;
 *  - startup_items: name, entry, executable, arguments and task_path masked; the version read; the entry
 *    input masked before it is compared (C5), the full name and the masked name both match; two tasks
 *    that differ only in a masked SID are both listed, with entry_note (C5's addition);
 *  - wmi_activity: sample_operation masked (a namespace naming this PC).
 * Invented names only: the PC FAKEPC (the fake collector's), the account alice, the domain CONTOSO.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "core/startup.h"
#include "core/wmi_activity.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_process_detail, tool_services_overview, tool_startup_items, tool_wmi_activity;

#define FREQ 10000000ull
#define SECOND 10000000ull
#define T0 134402226000000000ull

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const tool_def *t, const char *json_args, bool service)
{
    yyjson_alc alc;
    yyjson_doc *d;
    fake.snap_calls = 0; /* each call takes the fake's snapshots from the first, as test_versions_tools does */
    fake.version_calls = 0;
    arena_init(&x->a, 16u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    x->ctx.via_service = service; /* the service's context: the same handlers, the same masks */
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
    x->st = t->handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return yyjson_mut_obj_get(o, k); }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }

static bool is_str(yyjson_mut_val *v, const char *want)
{
    if (v == NULL || !yyjson_mut_is_str(v)) {
        (void)fprintf(stderr, "  want \"%s\", got no string\n", want);
        return false;
    }
    if (strcmp(yyjson_mut_get_str(v), want) != 0) {
        (void)fprintf(stderr, "  want %s\n  got  %s\n", want, yyjson_mut_get_str(v));
        return false;
    }
    return true;
}

/* No invented name of a person or this PC anywhere in the answer. */
static bool no_names(run *x)
{
    size_t len = 0;
    char *json = yyjson_mut_val_write(x->call.structured, 0, &len);
    bool clean = json != NULL && strstr(json, "alice") == NULL && strstr(json, "bob") == NULL &&
                 strstr(json, "FAKEPC") == NULL && strstr(json, "-222-333-") == NULL;
    if (json != NULL) free(json);
    return clean;
}

static file_version read_ok(const char *fv)
{
    file_version v;
    memset(&v, 0, sizeof v);
    v.tried = true;
    v.fixed = true;
    v.file_parts[0] = 1;
    v.file_version = fv;
    v.product_version = fv;
    v.product_name = "Zed";
    return v;
}

static void set_version(size_t i, const char *exe, file_version v)
{
    fake.versions[i].exe = exe;
    fake.versions[i].v = v;
    if (fake.version_count < i + 1u) fake.version_count = i + 1u;
}

/* ---- snapshots: pid 100 zed.exe (under the profile folder), pid 400 svc.exe ---------------- */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[8];
    proc_thread threads[8];
} snap;

static snap before, after;

static void add(snap *f, uint32_t pid, const char *name)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->parent_pid = 4;
    p->create_time_100ns = T0 - 600 * SECOND;
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    p->session_id = 1;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1u;
    t->create_time_100ns = p->create_time_100ns;
    t->state = 2;
}

static void setup_snaps(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &before : &after;
        memset(f, 0, sizeof *f);
        f->s.qpc = (uint64_t)i * 2u * FREQ;
        f->s.qpc_frequency = FREQ;
        f->s.system_time_100ns = T0 + (uint64_t)i * 2u * SECOND;
        f->s.logical_processors = 4;
        f->s.procs = f->procs;
        f->s.threads = f->threads;
        add(f, 4, "System");
        add(f, 100, "zed.exe");
        add(f, 400, "svc.exe");
        proc_snapshot_sort(&f->s);
    }
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
}

static char zed_path[] = "C:\\Users\\alice\\AppData\\Local\\Programs\\Zed\\zed.exe";

static void setup_pinfo(void)
{
    fake.pinfo.same_process = true;
    fake.pinfo.image.ok = true;
    fake.pinfo.image_path = zed_path;      /* the collector's cleaned path: versions are read from it */
    fake.pinfo.image_path_raw = zed_path;  /* and the raw text the tool masks */
    fake.pinfo.package.ok = true;
    fake.pinfo.priority.ok = true;
    fake.pinfo.priority_class = 0x20u;
    fake.pinfo.affinity.ok = true;
    fake.pinfo.power.ok = true;
    fake.pinfo.power_version = 1;
}

/* ---- process_detail ------------------------------------------------------------------------- */

static void test_process_detail(bool service)
{
    run x;
    fake_reset();
    setup_snaps();
    setup_pinfo();
    set_version(0, zed_path, read_ok("0.170.4"));
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}", service);
    CHECK(ok_result(&x));
    CHECK(is_str(get(data(&x), "image_path"), "C:\\Users\\*\\AppData\\Local\\Programs\\Zed\\zed.exe"));
    /* the version is read from the program under the profile folder: the real path stayed inside */
    CHECK(is_str(get(data(&x), "file_version"), "0.170.4") && fake.version_calls == 1);
    CHECK(no_names(&x));
    done(&x);
}

static uint16_t units[256];

static void set_command(const char *ascii)
{
    size_t i;
    for (i = 0; ascii[i] != '\0' && i < sizeof units / sizeof units[0]; i++) units[i] = (uint16_t)(unsigned char)ascii[i];
    fake.cmd_units = units;
    fake.cmd_count = i;
}

static void test_command_line(void)
{
    static const char cmd[] = "\"C:\\Users\\alice\\AppData\\Local\\Programs\\Zed\\zed.exe\" --user\tCONTOSO\\bob "
                              "--proxy-server=192.0.2.7:8080 --notify bob@contoso.com \\\\FAKEPC\\share "
                              "runas /user:FAKEPC\\alice";
    run x;
    fake_reset();
    setup_snaps();
    setup_pinfo();
    set_command(cmd);
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1,\"include_command_line\":true}", false);
    CHECK(ok_result(&x));
    CHECK(is_str(get(data(&x), "command_line"),
                 "\"C:\\Users\\*\\AppData\\Local\\Programs\\Zed\\zed.exe\" --user?CONTOSO\\* "
                 "--proxy-server=*.*.*.*:8080 --notify *@* \\\\*\\share runas /user:*\\*"));
    CHECK(yyjson_mut_get_uint(get(data(&x), "command_line_chars")) == strlen(cmd)); /* Windows' length */
    CHECK(no_names(&x));
    done(&x);
    /* the service never reads command lines (D16): both null, nothing to mask */
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1,\"include_command_line\":true}", true);
    CHECK(ok_result(&x) && yyjson_mut_is_null(get(data(&x), "command_line")) && no_names(&x));
    done(&x);
}

/* ---- services_overview ---------------------------------------------------------------------- */

static svc_cfg svcs[2];
static char svc_exe[] = "C:\\Users\\alice\\AppData\\Local\\Sync\\svc.exe";

static void test_services(bool service)
{
    run x;
    yyjson_mut_val *s;
    fake_reset();
    setup_snaps();
    memset(svcs, 0, sizeof svcs);
    svcs[0].name = "SyncSvc"; svcs[0].display_name = "Sync"; svcs[0].state = 4; svcs[0].pid = 400; svcs[0].config_ok = true;
    svcs[0].start_type = 2; svcs[0].executable = svc_exe; svcs[0].executable_raw = svc_exe;
    svcs[0].arguments = "--run-as CONTOSO\\bob"; svcs[0].arguments_raw = "--account=CONTOSO\\bob --peer 192.0.2.9:443";
    svcs[0].account = "user account";
    fake.svc_cfg.items = svcs;
    fake.svc_cfg.count = 1;
    set_version(0, svc_exe, read_ok("2.1"));
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1,\"include_arguments\":true,"
                                           "\"include_versions\":true}", service);
    CHECK(ok_result(&x));
    s = yyjson_mut_arr_get(get(data(&x), "services"), 0);
    CHECK(is_str(get(s, "executable"), "C:\\Users\\*\\AppData\\Local\\Sync\\svc.exe"));
    CHECK(is_str(get(s, "arguments"), "--account=CONTOSO\\* --peer *.*.*.*:443")); /* the raw text, masked */
    CHECK(is_str(get(s, "file_version"), "2.1"));
    CHECK(no_names(&x));
    done(&x);
}

/* ---- startup_items -------------------------------------------------------------------------- */

static startup_item items[4];
static char run_exe[] = "C:\\Users\\alice\\AppData\\Local\\Programs\\Zed\\zed.exe";

static void setup_startup(void)
{
    memset(items, 0, sizeof items);
    items[0].source = SRC_RUN_USER; items[0].name = "Zed"; items[0].name_raw = "Zed";
    items[0].executable = run_exe; items[0].executable_raw = run_exe;
    items[0].arguments = "--profile C:\\Users\\alice\\x"; items[0].arguments_raw = "--profile C:\\Users\\alice\\x";
    items[0].args_chars = 28; items[0].state = ST_ENABLED;
    items[1].source = SRC_TASK; items[1].name = "Sync Task-S-1-5-21-111-222-333-1001";
    items[1].name_raw = items[1].name; items[1].task_path = "\\Sync Task-S-1-5-21-111-222-333-1001";
    items[1].task_path_raw = items[1].task_path; items[1].executable = ""; items[1].arguments = "";
    items[1].state = ST_ENABLED; items[1].task_logon = true;
    /* a second account's task: differs only in the SID's sub-authorities, the RID the same */
    items[2].source = SRC_TASK; items[2].name = "Sync Task-S-1-5-21-444-555-666-1001";
    items[2].name_raw = items[2].name; items[2].task_path = "\\Sync Task-S-1-5-21-444-555-666-1001";
    items[2].task_path_raw = items[2].task_path; items[2].executable = ""; items[2].arguments = "";
    items[2].state = ST_ENABLED; items[2].task_logon = true;
    items[3].source = SRC_TASK; items[3].name = "Sync Task-S-1-5-21-111-222-333-1002";
    items[3].name_raw = items[3].name; items[3].executable = ""; items[3].arguments = ""; items[3].state = ST_ENABLED;
    fake.startup.items = items;
    fake.startup.count = 4;
}

static void test_startup(bool service)
{
    run x;
    yyjson_mut_val *a;
    fake_reset();
    setup_snaps();
    setup_startup();
    set_version(0, run_exe, read_ok("0.170.4"));
    call_tool(&x, &tool_startup_items, "{\"include_tasks\":true,\"include_arguments\":true,\"include_versions\":true}", service);
    CHECK(ok_result(&x));
    a = get(data(&x), "items");
    CHECK(is_str(get(yyjson_mut_arr_get(a, 0), "executable"), "C:\\Users\\*\\AppData\\Local\\Programs\\Zed\\zed.exe"));
    CHECK(is_str(get(yyjson_mut_arr_get(a, 0), "arguments"), "--profile C:\\Users\\*\\x"));
    CHECK(is_str(get(yyjson_mut_arr_get(a, 0), "name"), "zed")); /* Task Manager's name, from the program */
    CHECK(is_str(get(yyjson_mut_arr_get(a, 0), "file_version"), "0.170.4"));
    CHECK(is_str(get(yyjson_mut_arr_get(a, 1), "entry"), "Sync Task-S-1-5-21-*-1001"));
    CHECK(is_str(get(yyjson_mut_arr_get(a, 1), "name"), "Sync Task-S-1-5-21-*-1001"));
    CHECK(is_str(get(yyjson_mut_arr_get(a, 1), "task_path"), "\\Sync Task-S-1-5-21-*-1001"));
    CHECK(get(data(&x), "entry_note") == NULL); /* no entry input */
    CHECK(no_names(&x));
    done(&x);

    /* C5: the masked entry as input: both tasks that read alike are listed, and the answer says so */
    call_tool(&x, &tool_startup_items, "{\"include_tasks\":true,\"entry\":\"Sync Task-S-1-5-21-*-1001\"}", service);
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "item_count")) == 2u);
    CHECK(get(data(&x), "entry_note") != NULL && strstr(yyjson_mut_get_str(get(data(&x), "entry_note")), "2 entries") != NULL);
    done(&x);
    /* the full name with its SID: masked the same way, the same two */
    call_tool(&x, &tool_startup_items, "{\"include_tasks\":true,\"entry\":\"Sync Task-S-1-5-21-111-222-333-1001\"}", service);
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "item_count")) == 2u && get(data(&x), "entry_note") != NULL);
    done(&x);
    /* another RID: one entry, no note */
    call_tool(&x, &tool_startup_items, "{\"include_tasks\":true,\"entry\":\"Sync Task-S-1-5-21-*-1002\"}", service);
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "item_count")) == 1u && get(data(&x), "entry_note") == NULL);
    done(&x);
    /* an ordinary entry name is unchanged by the masks */
    call_tool(&x, &tool_startup_items, "{\"entry\":\"Zed\"}", service);
    CHECK(ok_result(&x) && yyjson_mut_get_uint(get(data(&x), "item_count")) == 1u);
    done(&x);
}

/* ---- wmi_activity ----------------------------------------------------------------------------- */

static wmi_summary wsum;

static void test_wmi(bool service)
{
    run x;
    yyjson_mut_val *c;
    fake_reset();
    setup_snaps();
    memset(&wsum, 0, sizeof wsum);
    wsum.client_count = 2;
    wsum.clients[0].pid = 400; wsum.clients[0].failures = 3; wsum.clients[0].first_filetime = T0 - SECOND;
    wsum.clients[0].newest_filetime = T0; wsum.clients[0].newest_result = "0x80041003";
    wsum.clients[0].sample_operation = "Start IWbemServices::ExecQuery - \\\\FAKEPC\\root\\cimv2 : select * from X";
    wsum.clients[0].sample_operation_raw = wsum.clients[0].sample_operation;
    wsum.clients[0].user = "user account";
    wsum.clients[1].pid = 100; wsum.clients[1].failures = 1; wsum.clients[1].first_filetime = T0 - SECOND;
    fake.wmi = &wsum;
    fake.wmi_result.ok = true;
    call_tool(&x, &tool_wmi_activity, "{\"minutes_back\":60,\"window_seconds\":1}", service);
    CHECK(ok_result(&x));
    c = yyjson_mut_arr_get(get(data(&x), "clients"), 0);
    CHECK(is_str(get(c, "sample_operation"), "Start IWbemServices::ExecQuery - \\\\*\\root\\cimv2 : select * from X"));
    CHECK(yyjson_mut_is_null(get(yyjson_mut_arr_get(get(data(&x), "clients"), 1), "sample_operation")));
    CHECK(no_names(&x));
    done(&x);
}

int main(void)
{
    int route;
    for (route = 0; route < 2; route++) { /* 0: the front-end, 1: the service */
        test_process_detail(route == 1);
        test_services(route == 1);
        test_startup(route == 1);
        test_wmi(route == 1);
    }
    test_command_line();
    return CHECK_DONE();
}
