/*
 * test_diag_tools.c - names a user chose do not reach the diagnostics file through a tool
 * (src/setup/diag.h; DESIGN.md D23; the design reviewer's addition of 2026-12-08).
 *
 * The file copies each tool's degraded[] reasons. The rule that a reason never carries a name
 * the user chose (src/tools/envelope.h) is written down; this test holds it for three such
 * names, placed where the real tools read them, through the fake collectors:
 *   - a drive's label            (system_snapshot: volumes)
 *   - a network connection's alias (disk_net_activity: interfaces)
 *   - a scheduled task's name    (startup_items: items)
 * Each tool runs with collectors that partly fail, so it has reasons to give. The test first
 * checks that the name is in the tool's own answer (so it really was read), then that it is
 * nowhere in the file. The names are not among the words the file masks, so only the
 * allow-list keeps them out.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_snapshot.h"
#include "mcp/json.h"
#include "setup/diag.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_system_snapshot, tool_disk_net_activity, tool_startup_items;

#define LABEL "Holiday Pics 2019"
#define ALIAS "Basement Wi-Fi 5G"
#define TASK "Grandma Backup Job"

static const diag_names NAMES = {{{"FAKEPC", "fakepc", ""}}, {"alice", "", "", "", "", ""}};
static char BUF[DIAG_CAP];
static diag_out D;

static char label[] = LABEL, ntfs[] = "NTFS";
static netif_row nets[2][2];
static startup_item items[2];

/* Two process snapshots, one second apart, with one process: the tools that measure a window
 * need them. */
typedef struct snap {
    proc_snapshot s;
    proc_entry procs[2];
    proc_thread threads[2];
} snap;
static snap before, after;

static void snaps(void)
{
    snap *f[2] = {&before, &after};
    size_t i;
    for (i = 0; i < 2; i++) {
        proc_entry *p = &f[i]->procs[0];
        proc_thread *t = &f[i]->threads[0];
        memset(f[i], 0, sizeof *f[i]);
        f[i]->s.qpc = 100u * 10000000ull + i * 10000000ull;
        f[i]->s.qpc_frequency = 10000000ull;
        f[i]->s.system_time_100ns = 134402226000000000ull + i * 10000000ull;
        f[i]->s.logical_processors = 4;
        f[i]->s.procs = f[i]->procs;
        f[i]->s.threads = f[i]->threads;
        f[i]->s.proc_count = 1;
        f[i]->s.thread_count = 1;
        p->pid = 100;
        p->create_time_100ns = 134402226000000000ull - 10000000000ull;
        p->thread_count = 1;
        (void)snprintf(p->name, sizeof p->name, "%s", "example.exe");
        t->tid = 101;
        t->create_time_100ns = p->create_time_100ns;
        t->state = 5;
    }
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
}

static void setup(void)
{
    size_t i;
    fake_reset();
    snaps();
    /* a drive whose size cannot be read (a reason is given for it) and one that is whole */
    fake.volumes.count = 2;
    memcpy(fake.volumes.items[0].root, "D:\\", 4);
    fake.volumes.items[0].info_ok = true;
    fake.volumes.items[0].label = label;
    fake.volumes.items[0].file_system = ntfs;
    fake.volumes.items[0].space_error = 21;
    memcpy(fake.volumes.items[1].root, "E:\\", 4);
    fake.volumes.items[1].info_ok = true;
    fake.volumes.items[1].label = label;
    fake.volumes.items[1].file_system = ntfs;
    fake.volumes.items[1].space_ok = true;
    fake.volumes.items[1].total_bytes = 1000;
    fake.volumes.items[1].free_bytes = 10;
    /* a connection named by its user */
    memset(nets, 0, sizeof nets);
    for (i = 0; i < 2; i++) {
        nets[i][0].luid = 7;
        nets[i][0].type = 71; /* Wi-Fi */
        nets[i][0].hardware = true;
        nets[i][0].connector = true;
        nets[i][0].oper_status = 1;
        nets[i][0].rx_link_bps = nets[i][0].tx_link_bps = 300000000u;
        nets[i][0].in_octets = 1000u * (i + 1u);
        (void)snprintf(nets[i][0].alias, sizeof nets[i][0].alias, "%s", ALIAS);
        (void)snprintf(nets[i][0].description, sizeof nets[i][0].description, "%s", "Example Wireless Adapter");
        fake.netifs[i].rows = nets[i];
        fake.netifs[i].count = 1;
        fake.netifs[i].steady_us = 1000000u + i * 1000000u;
    }
    fake.netif_count = 2;
    /* a scheduled task named by its user, whose command names no program (a reason is given) */
    memset(items, 0, sizeof items);
    for (i = 0; i < 2; i++) {
        items[i].approved_byte = -1;
        items[i].packaged_state = -1;
        items[i].show_notification = -1;
        items[i].task_state = -1;
        items[i].executable = "";
        items[i].arguments = "";
    }
    items[0].source = SRC_TASK;
    items[0].name = TASK;
    items[0].state = ST_ENABLED;
    items[0].task_path = "\\" TASK;
    items[0].task_logon = true;
    items[0].command_problem = CMD_NO_PROGRAM;
    items[1].source = SRC_RUN_USER;
    items[1].name = TASK;
    items[1].state = ST_ENABLED;
    items[1].command_problem = CMD_UNCLOSED_QUOTE;
    fake.startup.items = items;
    fake.startup.count = 2;
}

/* Runs one tool with the fake collectors and adds its line to the file. Returns how many
 * degraded[] reasons it gave. `name`: the user's name that must be in its answer. */
static size_t run_tool(const tool_def *t, const char *json_args, const char *name)
{
    static tool_ctx ctx;   /* static: both are large, and a function's own storage is small */
    static tool_call call;
    arena a;
    wp_log log;
    yyjson_alc alc;
    yyjson_doc *args;
    yyjson_mut_val *degraded;
    const char *answer;
    wp_status st;
    size_t reasons;

    arena_init(&a, 16u << 20);
    alc = json_arena_allocator(&a);
    log_init(&log, LOG_ERROR);
    log.to_stderr = 0;
    tool_ctx_init(&ctx, &collector_ops_fake, &log);
    args = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    memset(&call, 0, sizeof call);
    call.arena = &a;
    call.doc = yyjson_mut_doc_new(&alc);
    call.args = yyjson_doc_get_root(args);
    call.log = &log;
    call.ctx = &ctx;
    st = t->handler(&call);
    CHECK(st == WP_OK && !call.is_error && call.structured != NULL);
    answer = call.structured != NULL ? yyjson_mut_val_write_opts(call.structured, 0, &alc, NULL, NULL) : NULL;
    if (answer == NULL || strstr(answer, name) == NULL) {
        (void)fprintf(stderr, "%s: the name is not in the tool's own answer, so this test proves nothing\n", t->name);
    }
    CHECK(answer != NULL && strstr(answer, name) != NULL);
    degraded = call.structured != NULL ? yyjson_mut_obj_get(call.structured, "degraded") : NULL;
    reasons = yyjson_mut_is_arr(degraded) ? yyjson_mut_arr_size(degraded) : 0;
    diag_tool(&D, t->name, st == WP_OK, call.is_error, call.error_text, call.structured, 5);
    tool_ctx_close(&ctx);
    arena_free(&a);
    return reasons;
}

int main(void)
{
    static const char *const chosen[] = {LABEL, "Holiday", "Pics", ALIAS, "Basement", TASK, "Grandma", "Backup Job",
                                         "Example Wireless Adapter"};
    size_t len, i, reasons = 0;

    diag_begin(&D, BUF, sizeof BUF, &NAMES);
    setup(); /* before each tool: a tool uses up the fake's snapshots */
    reasons += run_tool(&tool_system_snapshot, "{\"window_seconds\":1}", LABEL);
    setup();
    reasons += run_tool(&tool_disk_net_activity, "{\"window_seconds\":1}", ALIAS);
    setup();
    reasons += run_tool(&tool_startup_items, "{\"include_tasks\":true}", TASK);
    len = diag_end(&D);
    BUF[len < sizeof BUF ? len : sizeof BUF - 1] = '\0';

    CHECK(reasons >= 3); /* the tools did have reasons to give, and the file copied them */
    CHECK(strstr(BUF, "      degraded: ") != NULL);
    CHECK(strstr(BUF, "system_snapshot: ran in") != NULL && strstr(BUF, "disk_net_activity: ran in") != NULL &&
          strstr(BUF, "startup_items: ran in") != NULL);
    for (i = 0; i < sizeof chosen / sizeof chosen[0]; i++) {
        if (strstr(BUF, chosen[i]) != NULL) (void)fprintf(stderr, "the file holds \"%s\"\n", chosen[i]);
        CHECK(strstr(BUF, chosen[i]) == NULL);
    }
    if (check_failures != 0) (void)fputs(BUF, stderr);
    return CHECK_DONE();
}
