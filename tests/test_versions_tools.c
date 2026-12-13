/*
 * test_versions_tools.c - the five version fields in process_detail, services_overview and
 * startup_items (Phase 9, item 4; owner's batch 4) on fake collectors:
 *  - process_detail: always present; read values pass through as given (the EasyAntiCheat wrap:
 *    text 1.0.12317156.0, parts 1.0.61924.0); a file with no version information gives five
 *    nulls and no degraded[] entry; skipped (UNC) and unreadable give a reason; with no image
 *    path the five join image_path's entry;
 *  - services_overview and startup_items: absent by default (and no file read); with
 *    include_versions, per row, every service (Windows' own too), one degraded[] entry per reason
 *    with a count; packaged entries count as "no known program path";
 *  - the size the five fields add per row at worst, and the input's type.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_process_detail, tool_services_overview, tool_startup_items;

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

static void call_tool(run *x, const tool_def *t, const char *json_args)
{
    yyjson_alc alc;
    yyjson_doc *d;
    fake.snap_calls = 0;
    fake.version_calls = 0;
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
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static size_t degraded_count(run *x) { return yyjson_mut_arr_size(get(x->call.structured, "degraded")); }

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

/* All five fields of `o` null (present, not absent). */
static bool five_null(yyjson_mut_val *o)
{
    static const char *const k[] = {"file_version", "file_version_parts", "product_version", "product_version_parts", "product_name"};
    size_t i;
    for (i = 0; i < 5; i++) {
        if (get(o, k[i]) == NULL || !yyjson_mut_is_null(get(o, k[i]))) return false;
    }
    return true;
}

static bool five_absent(yyjson_mut_val *o)
{
    return get(o, "file_version") == NULL && get(o, "file_version_parts") == NULL && get(o, "product_version") == NULL &&
           get(o, "product_version_parts") == NULL && get(o, "product_name") == NULL;
}

static bool parts_are(yyjson_mut_val *arr, unsigned a, unsigned b, unsigned c, unsigned d)
{
    return yyjson_mut_arr_size(arr) == 4 && yyjson_mut_get_uint(yyjson_mut_arr_get(arr, 0)) == a &&
           yyjson_mut_get_uint(yyjson_mut_arr_get(arr, 1)) == b && yyjson_mut_get_uint(yyjson_mut_arr_get(arr, 2)) == c &&
           yyjson_mut_get_uint(yyjson_mut_arr_get(arr, 3)) == d;
}

/* ---- versions as the fake gives them ---------------------------------------------------- */

static file_version read_ok(const char *fv, const char *pv, const char *name, uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
    file_version v;
    memset(&v, 0, sizeof v);
    v.tried = true;
    v.fixed = true;
    v.file_parts[0] = a; v.file_parts[1] = b; v.file_parts[2] = c; v.file_parts[3] = d;
    v.product_parts[0] = a; v.product_parts[1] = b; v.product_parts[2] = c; v.product_parts[3] = d;
    v.file_version = fv;
    v.product_version = pv;
    v.product_name = name;
    return v;
}

static file_version no_info(void)
{
    file_version v;
    memset(&v, 0, sizeof v);
    v.tried = true;
    v.error = FV_ERROR_NO_VERSION_TYPE;
    return v;
}

static file_version skipped(fv_where w)
{
    file_version v;
    memset(&v, 0, sizeof v);
    v.skipped = true;
    v.where = w;
    return v;
}

static void set_version(size_t i, const char *exe, file_version v)
{
    fake.versions[i].exe = exe;
    fake.versions[i].v = v;
    if (fake.version_count < i + 1u) fake.version_count = i + 1u;
}

/* ---- snapshots: pid 100 app.exe, pid 400 App.exe (services), both idle ------------------ */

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
        add(f, 100, "EasyAntiCheat_EOS.exe");
        add(f, 300, "svchost.exe");
        add(f, 400, "App.exe");
        proc_snapshot_sort(&f->s);
    }
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
}

static char eac_path[] = "C:\\Program Files (x86)\\EasyAntiCheat_EOS\\EasyAntiCheat_EOS.exe";

static void setup_pinfo(char *path)
{
    fake.pinfo.same_process = true;
    fake.pinfo.image.ok = true;
    fake.pinfo.image_path = path;
    fake.pinfo.package.ok = true;
    fake.pinfo.priority.ok = true;
    fake.pinfo.priority_class = 0x20u;
    fake.pinfo.affinity.ok = true;
    fake.pinfo.power.ok = true;
    fake.pinfo.power_version = 1;
}

/* ---- process_detail ---------------------------------------------------------------------- */

static void test_process_detail(void)
{
    run x;
    yyjson_mut_val *d;

    /* read: values as given, the wrap kept (text 12317156, parts 61924) */
    fake_reset();
    setup_snaps();
    setup_pinfo(eac_path);
    set_version(0, eac_path, read_ok("1.0.12317156.0", "1.5.9", "Easy Anti-Cheat Service (EOS)", 1, 0, 61924, 0));
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}");
    CHECK(ok_result(&x));
    d = data(&x);
    CHECK(yyjson_mut_equals_str(get(d, "file_version"), "1.0.12317156.0"));
    CHECK(parts_are(get(d, "file_version_parts"), 1, 0, 61924, 0));
    CHECK(yyjson_mut_equals_str(get(d, "product_version"), "1.5.9"));
    CHECK(parts_are(get(d, "product_version_parts"), 1, 0, 61924, 0));
    CHECK(yyjson_mut_equals_str(get(d, "product_name"), "Easy Anti-Cheat Service (EOS)"));
    CHECK(degraded_count(&x) == 0 && fake.version_calls == 1);
    done(&x);

    /* no version information: five nulls, no degraded[] entry */
    fake_reset();
    setup_snaps();
    setup_pinfo(eac_path);
    fake.version_default = no_info();
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}");
    CHECK(ok_result(&x) && five_null(data(&x)) && degraded_count(&x) == 0);
    done(&x);

    /* a UNC path: never opened by the collector, five nulls with the reason */
    fake.version_default = skipped(FV_UNC);
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}");
    CHECK(ok_result(&x) && five_null(data(&x)));
    CHECK(degraded_for(&x, "file_version") != NULL &&
          strstr(degraded_for(&x, "file_version"), "not on a local fixed drive (network path)") != NULL);
    CHECK(degraded_for(&x, "product_name") == degraded_for(&x, "file_version"));
    done(&x);

    /* unreadable: the Windows error */
    fake.version_default = no_info();
    fake.version_default.error = 32;
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}");
    CHECK(ok_result(&x) && five_null(data(&x)) && strstr(degraded_for(&x, "file_version_parts"), "Win32 error 32") != NULL);
    done(&x);

    /* no image path (the open refused): the five join image_path's entry, the file is not read */
    fake_reset();
    setup_snaps();
    setup_pinfo(eac_path);
    fake.pinfo.open_error = 5;
    call_tool(&x, &tool_process_detail, "{\"pid\":100,\"window_seconds\":1}");
    CHECK(ok_result(&x) && five_null(data(&x)) && fake.version_calls == 0);
    CHECK(degraded_for(&x, "file_version") != NULL && degraded_for(&x, "file_version") == degraded_for(&x, "image_path"));
    done(&x);
}

/* ---- services_overview -------------------------------------------------------------------- */

static svc_cfg svcs[4];

static void setup_services(void)
{
    memset(svcs, 0, sizeof svcs);
    svcs[0].name = "AppSvc"; svcs[0].display_name = "App"; svcs[0].state = 4; svcs[0].pid = 400; svcs[0].config_ok = true;
    svcs[0].start_type = 2; svcs[0].executable = "C:\\Program Files\\App\\App.exe"; svcs[0].arguments = ""; svcs[0].account = "LocalSystem";
    svcs[1].name = "Dhcp"; svcs[1].display_name = "DHCP Client"; svcs[1].state = 4; svcs[1].pid = 300; svcs[1].config_ok = true;
    svcs[1].start_type = 2; svcs[1].windows_origin = true; svcs[1].executable = "C:\\WINDOWS\\system32\\svchost.exe";
    svcs[1].arguments = ""; svcs[1].account = "LocalService";
    svcs[2].name = "NetTool"; svcs[2].display_name = "Net Tool"; svcs[2].state = 1; svcs[2].config_ok = true;
    svcs[2].start_type = 2; svcs[2].executable = "\\\\fileserver\\apps\\nettool.exe"; svcs[2].arguments = ""; svcs[2].account = "";
    svcs[3].name = "MappedTool"; svcs[3].display_name = "Mapped"; svcs[3].state = 1; svcs[3].config_ok = true;
    svcs[3].start_type = 2; svcs[3].executable = "Z:\\tools\\mapped.exe"; svcs[3].arguments = ""; svcs[3].account = "";
    fake.svc_cfg.items = svcs;
    fake.svc_cfg.count = 4;
    set_version(0, svcs[0].executable, read_ok("5.54.46.0", "5.54.46", "Corsair iCUE", 5, 54, 46, 0));
    set_version(1, svcs[1].executable, read_ok("10.0.26100.8737 (WinBuild.160101.0800)", "10.0.26100.8737",
                                               "Microsoft Windows Operating System", 10, 0, 26100, 8737));
    set_version(2, svcs[2].executable, skipped(FV_UNC));
    set_version(3, svcs[3].executable, skipped(FV_REMOTE_DRIVE));
}

static yyjson_mut_val *svc_named(run *x, const char *name)
{
    yyjson_mut_val *s;
    size_t i, max;
    yyjson_mut_arr_foreach(get(data(x), "services"), i, max, s) {
        if (yyjson_mut_equals_str(get(s, "name"), name)) return s;
    }
    return NULL;
}

static void test_services_overview(void)
{
    run x;
    fake_reset();
    setup_snaps();
    setup_services();
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1}");
    CHECK(ok_result(&x) && five_absent(svc_named(&x, "AppSvc")) && fake.version_calls == 0);
    CHECK(degraded_for(&x, "services.file_version") == NULL);
    done(&x);

    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1,\"include_versions\":true}");
    CHECK(ok_result(&x) && fake.version_calls == 4);
    CHECK(yyjson_mut_equals_str(get(svc_named(&x, "AppSvc"), "product_version"), "5.54.46"));
    CHECK(parts_are(get(svc_named(&x, "AppSvc"), "file_version_parts"), 5, 54, 46, 0));
    /* Windows' own service: read too (B4-2) */
    CHECK(parts_are(get(svc_named(&x, "Dhcp"), "file_version_parts"), 10, 0, 26100, 8737));
    CHECK(five_null(svc_named(&x, "NetTool")) && five_null(svc_named(&x, "MappedTool")));
    CHECK(strstr(degraded_for(&x, "services.file_version"), "(network path)") != NULL ||
          strstr(degraded_for(&x, "services.file_version"), "(mapped network drive)") != NULL);
    CHECK(degraded_count(&x) == 2); /* one entry per reason, each naming 1 service */
    done(&x);

    /* top_n: only the rows shown are read */
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1,\"include_versions\":true,\"top_n\":1}");
    CHECK(ok_result(&x) && fake.version_calls == 1);
    done(&x);

    call_tool(&x, &tool_services_overview, "{\"include_versions\":\"yes\"}");
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "include_versions") != NULL);
    done(&x);
}

/* ---- startup_items ------------------------------------------------------------------------ */

static startup_item items[4];

static void test_startup_items(void)
{
    run x;
    const char *why;
    size_t i;
    fake_reset();
    setup_snaps();
    memset(items, 0, sizeof items);
    for (i = 0; i < 4; i++) {
        items[i].approved_byte = -1; items[i].packaged_state = -1; items[i].show_notification = -1;
        items[i].task_state = -1; items[i].executable = ""; items[i].arguments = ""; items[i].state = ST_ENABLED;
    }
    items[0].source = SRC_RUN_USER; items[0].name = "iCUE"; items[0].executable = "C:\\Program Files\\Corsair\\iCUE.exe";
    items[1].source = SRC_RUN_USER; items[1].name = "Helper"; items[1].executable = "C:\\x\\crashpad_handler.exe";
    items[2].source = SRC_PACKAGED; items[2].name = "Spotify/Spotify";
    items[3].source = SRC_RUN_USER; items[3].name = "Stick"; items[3].executable = "E:\\portable\\tool.exe";
    fake.startup.items = items;
    fake.startup.count = 4;
    set_version(0, items[0].executable, read_ok("5.54.46.0", "5.54.46", "iCUE", 5, 54, 46, 0));
    set_version(1, items[1].executable, no_info());
    set_version(2, items[3].executable, skipped(FV_REMOVABLE));

    call_tool(&x, &tool_startup_items, "{}");
    CHECK(ok_result(&x) && five_absent(yyjson_mut_arr_get(get(data(&x), "items"), 0)) && fake.version_calls == 0);
    done(&x);

    call_tool(&x, &tool_startup_items, "{\"include_versions\":true}");
    CHECK(ok_result(&x) && fake.version_calls == 4);
    CHECK(yyjson_mut_equals_str(get(yyjson_mut_arr_get(get(data(&x), "items"), 0), "product_name"), "iCUE"));
    CHECK(five_null(yyjson_mut_arr_get(get(data(&x), "items"), 1))); /* no version information */
    CHECK(five_null(yyjson_mut_arr_get(get(data(&x), "items"), 2))); /* packaged: no program path */
    CHECK(five_null(yyjson_mut_arr_get(get(data(&x), "items"), 3))); /* removable: skipped */
    CHECK(degraded_count(&x) == 2); /* no path (1 entry), removable (1 entry); no entry for no info */
    why = degraded_for(&x, "items.product_name");
    CHECK(why != NULL);
    done(&x);
}

/* ---- size: the five fields at their longest, against the same row without them ---------- */

static char long64[65], long128[129];

static void test_size(void)
{
    run x;
    size_t with_len = 0, without_len = 0, per_row;
    char *w;
    memset(long64, '9', 64);
    memset(long128, 'N', 128);
    fake_reset();
    setup_snaps();
    setup_services();
    fake.svc_cfg.count = 1; /* one row: AppSvc */
    fake.version_count = 0;
    fake.version_default = read_ok(long64, long64, long128, 65535, 65535, 65535, 65535);
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1}");
    w = yyjson_mut_val_write(x.call.structured, 0, &without_len);
    free(w);
    done(&x);
    call_tool(&x, &tool_services_overview, "{\"filter\":\"all\",\"window_seconds\":1,\"include_versions\":true}");
    w = yyjson_mut_val_write(x.call.structured, 0, &with_len);
    free(w);
    done(&x);
    per_row = with_len - without_len;
    (void)fprintf(stderr, "size: the five fields at their longest add %zu characters a row (about %zu tokens)\n", per_row,
                  (size_t)((double)per_row / 3.42 + 0.5));
    CHECK(with_len > without_len && per_row <= 420u); /* 64 + 64 + 128 + 2 x 23 digits + the keys */
}

int main(void)
{
    test_process_detail();
    test_services_overview();
    test_startup_items();
    test_size();
    return CHECK_DONE();
}
