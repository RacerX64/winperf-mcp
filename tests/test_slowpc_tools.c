/*
 * test_slowpc_tools.c - the four Phase 5 tools on fake collectors: drive_health,
 * startup_items, services_overview and wmi_activity. For each: the output built from the
 * collector's data, what is said in degraded[], the opt-ins, and refused inputs.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_drive_health, tool_startup_items, tool_services_overview, tool_wmi_activity;

#define FREQ 10000000ull
#define SECOND 10000000ull
#define T0 134402226000000000ull

/* ---- running a tool ------------------------------------------------------------------- */

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const tool_def *t, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    arena_init(&x->a, 16u << 20);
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
static yyjson_mut_val *at(yyjson_mut_val *arr, size_t i) { return yyjson_mut_arr_get(arr, i); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static double num(yyjson_mut_val *v) { return yyjson_mut_is_real(v) ? yyjson_mut_get_real(v) : (double)yyjson_mut_get_uint(v); }
static bool is_str(yyjson_mut_val *v, const char *s) { return yyjson_mut_equals_str(v, s); }

/* The reason of the degraded[] entry that lists `field`, or NULL. */
static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) return yyjson_mut_get_str(get(e, "reason"));
        }
    }
    return NULL;
}

/* ---- hand-made process snapshots ------------------------------------------------------- */

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[8];
    proc_thread threads[8];
} snap;

static snap before, after;

static void add(snap *f, uint32_t pid, const char *name, uint64_t created, uint64_t cpu)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->create_time_100ns = created;
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    p->private_ws_bytes = (uint64_t)pid * 1000u;
    p->user_100ns = cpu;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1u;
    t->create_time_100ns = created;
    t->user_100ns = cpu;
    t->state = 2;
}

/* Two snapshots 2 s apart: steam.exe (pid 100) idle, WmiPrvSE.exe (pid 200) at one full
 * core, svchost.exe (pid 300) at half a core, App.exe (pid 400). */
static void setup_snaps(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &before : &after;
        uint64_t k = (uint64_t)i;
        memset(f, 0, sizeof *f);
        f->s.qpc = 1000000u * 10000u + k * 2u * FREQ;
        f->s.qpc_frequency = FREQ;
        f->s.system_time_100ns = T0 + k * 2u * SECOND;
        f->s.logical_processors = 4;
        f->s.procs = f->procs;
        f->s.threads = f->threads;
        add(f, 100, "steam.exe", T0 - 600 * SECOND, 0);
        add(f, 200, "WmiPrvSE.exe", T0 - 60 * SECOND, k * 2u * SECOND);
        add(f, 300, "svchost.exe", T0 - 900 * SECOND, k * SECOND);
        add(f, 400, "App.exe", T0 - 30 * SECOND, 0);
        proc_snapshot_sort(&f->s);
    }
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
}

/* ---- drive_health --------------------------------------------------------------------- */

static drive_info drives[4];

static void setup_drives(void)
{
    memset(drives, 0, sizeof drives);
    /* 0: SATA HDD, prediction says fine, no critical threshold given */
    drives[0].number = 0; drives[0].identity = DRIVE_OK; drives[0].bus_type = 11;
    (void)snprintf(drives[0].model, sizeof drives[0].model, "WDC WD20EZBX");
    drives[0].seek = DRIVE_OK; drives[0].seek_penalty = true;
    drives[0].temperature = DRIVE_OK; drives[0].temperature_c = 39; drives[0].warning_c = 60; drives[0].critical_c = -32768;
    drives[0].predict = DRIVE_OK; (void)snprintf(drives[0].volumes, sizeof drives[0].volumes, "D");
    /* 1: NVMe with a health log */
    drives[1].number = 1; drives[1].identity = DRIVE_OK; drives[1].bus_type = 17;
    (void)snprintf(drives[1].model, sizeof drives[1].model, "MSI M450 1TB");
    drives[1].seek = DRIVE_OK;
    drives[1].temperature = DRIVE_OK; drives[1].temperature_c = 63; drives[1].warning_c = 83; drives[1].critical_c = 85;
    drives[1].nvme = DRIVE_OK; drives[1].health.available_spare_pct = 100; drives[1].health.spare_threshold_pct = 5;
    drives[1].health.percentage_used = 2; drives[1].health.data_units_read = 69823745u; drives[1].health.power_on_hours = 9833;
    drives[1].health.unsafe_shutdowns = 17; drives[1].health.critical_warning = 0x02; /* temperature flag */
    (void)snprintf(drives[1].volumes, sizeof drives[1].volumes, "C");
    /* 2: USB enclosure that passes nothing through */
    drives[2].number = 2; drives[2].identity = DRIVE_OK; drives[2].bus_type = 7; drives[2].seek = DRIVE_OK;
    drives[2].temperature = DRIVE_FAILED; drives[2].temperature_error = 1117;
    drives[2].nvme = DRIVE_FAILED; drives[2].nvme_error = 1; drives[2].predict = DRIVE_FAILED; drives[2].predict_error = 1;
    /* 3: refused at the open */
    drives[3].number = 3; drives[3].open_error = 5;
    fake.drives.items = drives;
    fake.drives.count = 4;
}

static void test_drive_health(void)
{
    run x;
    yyjson_mut_val *d, *h;
    const char *reason;
    fake_reset();
    setup_drives();
    call_tool(&x, &tool_drive_health, "{}");
    CHECK(ok_result(&x));
    CHECK(num(get(data(&x), "drive_count")) == 4.0);
    d = at(get(data(&x), "drives"), 0);
    CHECK(is_str(get(d, "bus"), "sata") && is_str(get(d, "media"), "hdd") && is_str(get(d, "verdict"), "ok"));
    CHECK(num(get(d, "temperature_c")) == 39.0 && yyjson_mut_is_null(get(d, "temperature_critical_c")));
    CHECK(yyjson_mut_is_null(get(d, "health")) && yyjson_mut_is_false(get(d, "predict_failure")));
    CHECK(is_str(at(get(d, "volumes"), 0), "D:"));
    d = at(get(data(&x), "drives"), 1);
    h = get(d, "health");
    CHECK(is_str(get(d, "bus"), "nvme") && is_str(get(d, "media"), "ssd") && is_str(get(d, "verdict"), "failing"));
    CHECK(yyjson_mut_is_true(get(get(h, "critical_warning"), "temperature")));
    CHECK(num(get(h, "data_read_bytes")) == 69823745.0 * 512000.0 && num(get(h, "power_on_hours")) == 9833.0);
    CHECK(yyjson_mut_is_null(get(d, "predict_failure")));
    d = at(get(data(&x), "drives"), 2);
    CHECK(is_str(get(d, "bus"), "usb") && is_str(get(d, "verdict"), "unknown") && yyjson_mut_is_null(get(d, "temperature_c")));
    CHECK(is_str(get(d, "identity_from"), "usb_bridge") && is_str(get(at(get(data(&x), "drives"), 1), "identity_from"), "device"));
    reason = degraded_for(&x, "drives[2].health");
    CHECK(reason != NULL && strstr(reason, "USB bridge") != NULL && strstr(reason, "error 1)") != NULL);
    CHECK(degraded_for(&x, "drives[2].predict_failure") != NULL);
    reason = degraded_for(&x, "drives[3].model");
    CHECK(reason != NULL && strstr(reason, "access denied") != NULL && strstr(reason, "elevation") != NULL);
    CHECK(degraded_for(&x, "drives[0].predict_failure") == NULL); /* it answered */
    done(&x);

    call_tool(&x, &tool_drive_health, "{\"disk\":1}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "unknown input") != NULL);
    done(&x);
}

/* ---- startup_items -------------------------------------------------------------------- */

static startup_item items[5];

static void setup_startup(void)
{
    size_t i;
    memset(items, 0, sizeof items);
    for (i = 0; i < 5; i++) {
        items[i].approved_byte = -1; items[i].packaged_state = -1; items[i].show_notification = -1;
        items[i].task_state = -1; items[i].executable = ""; items[i].arguments = "";
    }
    items[0].source = SRC_RUN_USER; items[0].name = "Steam"; items[0].state = ST_ENABLED;
    items[0].executable = "C:\\Program Files (x86)\\Steam\\steam.exe"; items[0].arguments = "-silent --token=abc";
    items[0].args_chars = 19; items[0].display_name = "Steam"; items[0].company = "Valve Corporation";
    items[1].source = SRC_RUN_USER; items[1].name = "EADM"; items[1].state = ST_DISABLED;
    items[1].executable = "C:\\EA\\EALauncher.exe"; items[1].changed_filetime = T0;
    items[2].source = SRC_PACKAGED; items[2].name = "SpotifyAB.SpotifyMusic_x/Spotify"; items[2].state = ST_DISABLED;
    items[3].source = SRC_TASK; items[3].name = "SamsungMagician"; items[3].state = ST_ENABLED;
    items[3].task_path = "\\SamsungMagician"; items[3].task_logon = true;
    items[4].source = SRC_RUNONCE_MACHINE; items[4].name = "cleanup"; items[4].state = ST_ENABLED;
    items[4].executable = "C:\\x\\setup.exe";
    fake.startup.items = items;
    fake.startup.count = 5;
}

static yyjson_mut_val *item_named(run *x, const char *name)
{
    yyjson_mut_val *it;
    size_t i, max;
    yyjson_mut_arr_foreach(get(data(x), "items"), i, max, it) {
        if (is_str(get(it, "name"), name)) return it;
    }
    return NULL;
}

static void test_startup_items(void)
{
    run x;
    yyjson_mut_val *it;
    fake_reset();
    setup_snaps();
    setup_startup();
    call_tool(&x, &tool_startup_items, "{}");
    CHECK(ok_result(&x) && !fake.startup_last_tasks);
    CHECK(num(get(data(&x), "item_count")) == 4.0 && yyjson_mut_is_false(get(data(&x), "tasks_included")));
    it = item_named(&x, "steam"); /* Task Manager's name: the file name without extension */
    CHECK(it != NULL && is_str(get(it, "entry"), "Steam") && yyjson_mut_is_true(get(it, "enabled")));
    CHECK(it != NULL && num(get(it, "running_count")) == 1.0 && num(get(it, "args_chars")) == 19.0);
    CHECK(it != NULL && get(it, "arguments") == NULL && is_str(get(it, "company"), "Valve Corporation"));
    CHECK(it != NULL && strstr(yyjson_mut_get_str(get(it, "how_to_change")), "Task Manager") != NULL);
    it = item_named(&x, "EALauncher");
    CHECK(it != NULL && yyjson_mut_is_false(get(it, "enabled")) && yyjson_mut_is_str(get(it, "changed_utc")));
    CHECK(it != NULL && num(get(it, "running_count")) == 0.0);
    it = item_named(&x, "SpotifyAB.SpotifyMusic_x/Spotify");
    CHECK(it != NULL && yyjson_mut_is_null(get(it, "running_count")));
    it = item_named(&x, "setup");
    CHECK(it != NULL && strstr(yyjson_mut_get_str(get(it, "how_to_change")), "once") != NULL);
    done(&x);

    /* opt-ins: tasks and arguments; leaving out disabled entries; the top_n cut is not truncation */
    fake_reset();
    setup_snaps();
    setup_startup();
    call_tool(&x, &tool_startup_items, "{\"include_tasks\":true,\"include_arguments\":true,\"include_disabled\":false,\"top_n\":2}");
    CHECK(ok_result(&x) && fake.startup_last_tasks);
    CHECK(num(get(data(&x), "item_count")) == 3.0 && yyjson_mut_arr_size(get(data(&x), "items")) == 2);
    CHECK(yyjson_mut_is_false(get(x.call.structured, "truncated")));
    it = item_named(&x, "steam");
    CHECK(it != NULL && is_str(get(it, "arguments"), "-silent --token=abc"));
    done(&x);

    /* entry=: one entry's command without the others' (owner's condition for rule 5) */
    fake_reset();
    setup_snaps();
    setup_startup();
    items[1].arguments = "--secret=EA"; items[1].args_chars = 11;
    call_tool(&x, &tool_startup_items, "{\"entry\":\"Steam\",\"include_arguments\":true}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "items")) == 1 && num(get(data(&x), "item_count")) == 1.0);
    it = item_named(&x, "steam");
    CHECK(it != NULL && is_str(get(it, "arguments"), "-silent --token=abc"));
    CHECK(item_named(&x, "EALauncher") == NULL); /* the other entries, and their arguments, are not sent */
    CHECK(num(get(data(&x), "enabled_count")) == 2.0); /* the totals still describe every entry (Steam, cleanup) */
    done(&x);
    /* exact: another case, or a prefix, matches nothing (an empty list, not an error) */
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\"steam\"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "items")) == 0 && num(get(data(&x), "item_count")) == 0.0);
    done(&x);
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\"Stea\"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "items")) == 0);
    done(&x);
    /* cleaned like the collector's names: surrounding spaces go, so " Steam " still matches */
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\" Steam \"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "items")) == 1);
    done(&x);
    /* invalid: not a string, empty, spaces only (empty after cleaning), too long; a control
     * character is not invalid: cleaning makes it '?', which matches nothing */
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":5}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\"\"}");
    CHECK(x.st == WP_OK && x.call.is_error);
    done(&x);
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\"   \"}");
    CHECK(x.st == WP_OK && x.call.is_error); /* spaces only: empty after cleaning */
    done(&x);
    fake_reset(); setup_snaps(); setup_startup();
    call_tool(&x, &tool_startup_items, "{\"entry\":\"\\u0001\"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(data(&x), "items")) == 0);
    done(&x);
    {
        char big[200];
        memset(big, 0, sizeof big);
        memcpy(big, "{\"entry\":\"", 10);
        memset(big + 10, 'a', 129);
        memcpy(big + 139, "\"}", 2);
        fake_reset(); setup_snaps(); setup_startup();
        call_tool(&x, &tool_startup_items, big);
        CHECK(x.st == WP_OK && x.call.is_error); /* 129 characters: longer than an entry name can be */
        done(&x);
    }

    /* Phase 6, Step 0: a command that names no program (EPSDNMON's Run value is only "") is
     * null with a degraded[] note, never "" */
    {
        yyjson_mut_val *v;
        size_t i, max, pos = 99, spotify_at = 99;
        const char *reason;
        char field[64];
        fake_reset(); setup_snaps(); setup_startup();
        items[4].source = SRC_RUN_USER; items[4].name = "EPSDNMON"; items[4].executable = "";
        items[4].command_problem = CMD_NO_PROGRAM;
        call_tool(&x, &tool_startup_items, "{}");
        CHECK(ok_result(&x));
        yyjson_mut_arr_foreach(get(data(&x), "items"), i, max, v) {
            if (is_str(get(v, "entry"), "EPSDNMON")) pos = i;
            if (is_str(get(v, "entry"), "SpotifyAB.SpotifyMusic_x/Spotify")) spotify_at = i;
        }
        it = item_named(&x, "EPSDNMON"); /* no program, so the name is the entry's */
        CHECK(it != NULL && pos != 99 && yyjson_mut_is_null(get(it, "executable")));
        CHECK(it != NULL && yyjson_mut_is_null(get(it, "running_count")) && yyjson_mut_is_null(get(it, "running_private_ws_bytes")));
        (void)snprintf(field, sizeof field, "items[%u].executable", (unsigned)pos);
        reason = degraded_for(&x, field);
        CHECK(reason != NULL && strstr(reason, "names no program") != NULL);
        CHECK(reason != NULL && strstr(reason, "EPSDNMON") == NULL); /* server text never quotes the entry */
        (void)snprintf(field, sizeof field, "items[%u].running_count", (unsigned)pos);
        CHECK(degraded_for(&x, field) == reason); /* one entry for the reason, three fields */
        it = item_named(&x, "steam");
        CHECK(it != NULL && is_str(get(it, "executable"), "C:\\Program Files (x86)\\Steam\\steam.exe"));
        it = item_named(&x, "SpotifyAB.SpotifyMusic_x/Spotify"); /* packaged: no program by nature, no note */
        CHECK(it != NULL && yyjson_mut_is_null(get(it, "executable")));
        (void)snprintf(field, sizeof field, "items[%u].executable", (unsigned)spotify_at);
        CHECK(spotify_at != 99 && degraded_for(&x, field) == NULL);
        CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 1);
        done(&x);

        /* an unclosed quote: the text after it is not shown as a program */
        fake_reset(); setup_snaps(); setup_startup();
        items[4].executable = "C:\\unclosed\\a.exe -x"; items[4].command_problem = CMD_UNCLOSED_QUOTE;
        call_tool(&x, &tool_startup_items, "{}");
        CHECK(ok_result(&x) && item_named(&x, "a") == NULL);
        it = item_named(&x, "cleanup");
        CHECK(it != NULL && yyjson_mut_is_null(get(it, "executable")) && yyjson_mut_is_null(get(it, "running_count")));
        CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 1);
        done(&x);
    }

    /* a source that could not be read */
    fake_reset();
    setup_snaps();
    setup_startup();
    fake.startup.source_error[SRC_FOLDER_COMMON] = 5;
    call_tool(&x, &tool_startup_items, "{}");
    CHECK(ok_result(&x) && degraded_for(&x, "items") != NULL && strstr(degraded_for(&x, "items"), "folder_common") != NULL);
    done(&x);
}

/* ---- services_overview ------------------------------------------------------------------ */

static svc_cfg svcs[4];

static void setup_services(void)
{
    memset(svcs, 0, sizeof svcs);
    svcs[0].name = "AppSvc"; svcs[0].display_name = "App Service"; svcs[0].state = 4; svcs[0].pid = 400;
    svcs[0].config_ok = true; svcs[0].start_type = 2; svcs[0].executable = "C:\\Program Files\\App\\App.exe";
    svcs[0].arguments = "--password=hunter2"; svcs[0].args_chars = 18; svcs[0].account = "LocalSystem"; svcs[0].company = "App Inc.";
    svcs[1].name = "Dhcp"; svcs[1].display_name = "DHCP Client"; svcs[1].state = 4; svcs[1].pid = 300;
    svcs[1].config_ok = true; svcs[1].start_type = 2; svcs[1].windows_origin = true; svcs[1].executable = "C:\\WINDOWS\\system32\\svchost.exe";
    svcs[1].arguments = ""; svcs[1].account = "LocalService";
    svcs[2].name = "Dnscache"; svcs[2].display_name = "DNS Client"; svcs[2].state = 4; svcs[2].pid = 300;
    svcs[2].config_ok = true; svcs[2].start_type = 2; svcs[2].windows_origin = true; svcs[2].executable = "C:\\WINDOWS\\system32\\svchost.exe";
    svcs[2].arguments = ""; svcs[2].account = "NetworkService";
    svcs[3].name = "Updater"; svcs[3].display_name = "Updater"; svcs[3].state = 1; svcs[3].config_ok = true;
    svcs[3].start_type = 3; svcs[3].trigger_count = 2; svcs[3].executable = "C:\\U\\up.exe"; svcs[3].arguments = ""; svcs[3].account = "";
    fake.svc_cfg.items = svcs;
    fake.svc_cfg.count = 4;
}

static void test_services_overview(void)
{
    run x;
    yyjson_mut_val *s;
    fake_reset();
    setup_snaps();
    setup_services();
    call_tool(&x, &tool_services_overview, "{}");
    CHECK(ok_result(&x) && is_str(get(data(&x), "filter"), "auto_other"));
    CHECK(num(get(data(&x), "matched_count")) == 2.0); /* AppSvc (auto) and Updater (trigger) */
    CHECK(num(get(data(&x), "service_count")) == 4.0 && num(get(data(&x), "running_count")) == 3.0);
    s = at(get(data(&x), "services"), 0);
    CHECK(is_str(get(s, "name"), "AppSvc") && is_str(get(s, "origin"), "other") && get(s, "arguments") == NULL);
    CHECK(num(get(s, "services_in_process")) == 1.0 && num(get(s, "private_ws_bytes")) == 400000.0);
    s = at(get(data(&x), "services"), 1);
    CHECK(is_str(get(s, "name"), "Updater") && yyjson_mut_is_true(get(s, "trigger_start")) && yyjson_mut_is_null(get(s, "pid")));
    CHECK(fake.slept_ms == 2000u && num(get(x.call.structured, "window_ms_actual")) == 2000.0);
    done(&x);

    /* all services: the shared svchost's two services, busiest first (half a core = 12.5% of 4) */
    fake_reset();
    setup_snaps();
    setup_services();
    fake.svc_cfg.config_refused = 1;
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"include_arguments\":true}");
    CHECK(ok_result(&x) && num(get(data(&x), "matched_count")) == 4.0);
    s = at(get(data(&x), "services"), 0);
    CHECK(is_str(get(s, "name"), "Dhcp") && num(get(s, "services_in_process")) == 2.0);
    CHECK(num(get(s, "cpu_pct_total")) == 12.5);
    s = at(get(data(&x), "services"), 2);
    CHECK(is_str(get(s, "name"), "AppSvc") && is_str(get(s, "arguments"), "--password=hunter2"));
    CHECK(degraded_for(&x, "services.start_type") != NULL && strstr(degraded_for(&x, "services.start_type"), "elevation") != NULL);
    done(&x);

    call_tool(&x, &tool_services_overview, "{\"filter\":\"third_party\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "filter") != NULL);
    done(&x);

    /* a wrong type for the input that routes to the front-end (svc_policy.c): refused there;
     * given as null it is not given (Phase 14), so no arguments, as without the key */
    call_tool(&x, &tool_services_overview, "{\"include_arguments\":\"yes\"}");
    CHECK(x.st == WP_OK && x.call.is_error &&
          strstr(x.call.error_text, "invalid input include_arguments: must be true or false (got a string)") != NULL);
    done(&x);
    fake_reset();
    setup_snaps();
    setup_services();
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"include_arguments\":null}");
    CHECK(ok_result(&x) && num(get(data(&x), "matched_count")) == 4.0);
    s = at(get(data(&x), "services"), 2);
    CHECK(is_str(get(s, "name"), "AppSvc") && !is_str(get(s, "arguments"), "--password=hunter2"));
    done(&x);
}

/* ---- wmi_activity --------------------------------------------------------------------- */

static wmi_summary wsum;

static void test_wmi_activity(void)
{
    run x;
    yyjson_mut_val *h, *c;
    fake_reset();
    setup_snaps();
    memset(&wsum, 0, sizeof wsum);
    wsum.host_count = 2;
    wsum.hosts[0].pid = 200; wsum.hosts[0].loads = 3; wsum.hosts[0].newest_filetime = T0;
    wsum.hosts[0].provider_count = 1; wsum.hosts[0].providers[0] = "CIMWin32 (cimwin32.dll)";
    wsum.hosts[1].pid = 999; wsum.hosts[1].loads = 1; wsum.hosts[1].newest_filetime = T0; /* no longer running */
    wsum.client_count = 2;
    wsum.clients[0].pid = 400; wsum.clients[0].failures = 347; wsum.clients[0].first_filetime = T0 - SECOND;
    wsum.clients[0].newest_filetime = T0; wsum.clients[0].newest_result = "0x80041003";
    wsum.clients[0].sample_operation = "select * from X where A='...'"; wsum.clients[0].user = "user account";
    wsum.clients[1].pid = 100; wsum.clients[1].failures = 2; wsum.clients[1].first_filetime = T0 - 3600 * SECOND; /* before steam.exe started */
    wsum.by_id[1] = 349;
    fake.wmi = &wsum;
    fake.wmi_result.ok = true;
    fake.wmi_result.scanned = 352;
    call_tool(&x, &tool_wmi_activity, "{\"minutes_back\":1440}");
    CHECK(ok_result(&x) && fake.wmi_last_minutes == 1440u);
    CHECK(num(get(data(&x), "host_count")) == 1.0);  /* only running WmiPrvSE processes */
    h = at(get(data(&x), "hosts"), 0);
    CHECK(num(get(h, "pid")) == 200.0 && num(get(h, "cpu_pct_of_one_core")) == 100.0);
    CHECK(is_str(at(get(h, "providers"), 0), "CIMWin32 (cimwin32.dll)") && num(get(h, "provider_loads")) == 3.0);
    c = at(get(data(&x), "clients"), 0);
    CHECK(is_str(get(c, "name"), "App.exe") && yyjson_mut_is_true(get(c, "running")) && num(get(c, "failures")) == 347.0);
    c = at(get(data(&x), "clients"), 1);
    CHECK(yyjson_mut_is_null(get(c, "name")) && yyjson_mut_is_false(get(c, "running"))); /* pid reused */
    CHECK(num(get(get(data(&x), "events_by_id"), "5858")) == 349.0 && num(get(data(&x), "events_scanned")) == 352.0);
    done(&x);

    /* the log refused */
    fake_reset();
    setup_snaps();
    fake.wmi_result.ok = false;
    fake.wmi_result.error = 5;
    call_tool(&x, &tool_wmi_activity, "{}");
    CHECK(ok_result(&x) && degraded_for(&x, "clients") != NULL && strstr(degraded_for(&x, "clients"), "elevation") != NULL);
    CHECK(fake.wmi_last_minutes == 60u);
    done(&x);
}

int main(void)
{
    test_drive_health();
    test_startup_items();
    test_services_overview();
    test_wmi_activity();
    return CHECK_DONE();
}
