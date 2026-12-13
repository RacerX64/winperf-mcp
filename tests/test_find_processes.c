/*
 * test_find_processes.c - the find_processes tool (Phase 10, item 2, Issue #37; owner's C1 (b) and
 * C2, 2026-12-04) against hand-made snapshots (collector_ops_fake):
 *  - every process with the name, newest first, A-Z case-insensitive, never a loose match;
 *  - the parent: named, exited (null), or its pid reused by a newer process (null);
 *  - services: at most 8, services_more, each name cut at 64 characters; the list unavailable;
 *  - the 40-row cap reached before the budget: the newest 40, rows_shown 40, matches counting all,
 *    truncated;
 *  - the 20 000-character budget reached before 40 rows; a single row over the budget still shown
 *    (owner's (a) and its conditions, 2026-12-04);
 *  - the note: no match, with the extension hint when the name has no extension;
 *  - the name rules (history's): wildcards, paths, missing, a wrong type, an unknown input;
 *  - the System Idle Process never matched;
 *  - the worst case with every text at its limit, and the description's size (owner).
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h" /* proc_snapshot_sort */
#include "core/proc_find.h"
#include "mcp/json.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/playbook.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

extern const tool_def tool_find_processes;

#define SECOND 10000000ull
#define T0 133000000000000000ull
#define SELF_PID 4242u /* tests/support/platform_fake.c */
#define CHARS_PER_TOKEN 3.42

/*
 * The sizes (owner, 2026-12-04: held by tests):
 *   the description                          at most 410 characters (about 120 tokens)
 *   every text at its limit                  at most PROC_FIND_BUDGET_CHARS (20 000), by the budget;
 *                                            62 176 characters before it (40 rows, 8 services
 *                                            of 64 quotes each on every row)
 */
#define DESCRIPTION_CHARS_MAX 410u

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[64];
} snap;

static snap machine;

static proc_entry *proc(uint32_t pid, uint32_t parent, const char *name, uint64_t created)
{
    proc_entry *p = &machine.procs[machine.s.proc_count++];
    memset(p, 0, sizeof *p);
    p->pid = pid;
    p->parent_pid = parent;
    p->create_time_100ns = created;
    p->session_id = pid < 1000u ? 0u : 2u;
    p->private_ws_bytes = (uint64_t)pid * 4096u;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    return p;
}

static void machine_reset(void)
{
    memset(&machine, 0, sizeof machine);
    machine.s.procs = machine.procs;
    machine.s.system_time_100ns = T0 + 1000 * SECOND;
    machine.s.logical_processors = 24;
}

/* explorer (900) starts three cmd.exe; one cmd.exe's parent has exited; one's parent pid was
 * reused by a newer process; svchost hosts ten services; the idle process; this server. */
static void build_machine(void)
{
    machine_reset();
    proc(0, 0, "System Idle Process", 0);
    proc(4, 0, "System", T0);
    proc(700, 4, "services.exe", T0 + 1 * SECOND);
    proc(710, 700, "svchost.exe", T0 + 2 * SECOND);
    proc(900, 880, "explorer.exe", T0 + 10 * SECOND);
    proc(2000, 900, "cmd.exe", T0 + 100 * SECOND);
    proc(2100, 900, "CMD.EXE", T0 + 300 * SECOND);
    proc(2200, 900, "cmd.exe", T0 + 200 * SECOND);
    proc(2300, 1500, "cmd.exe", T0 + 150 * SECOND);   /* parent 1500 not in the list: exited */
    proc(1600, 900, "notepad.exe", T0 + 500 * SECOND); /* pid 1600 reused after 2400 started */
    proc(2400, 1600, "cmd.exe", T0 + 400 * SECOND);   /* so 2400's parent is gone: null */
    proc(3000, 900, "cmd.exe.bak", T0 + 50 * SECOND); /* not a loose match */
    proc(SELF_PID, 900, "winperf-mcp.exe", T0 + 20 * SECOND);
    proc_snapshot_sort(&machine.s);
}

static void setup_fake(void)
{
    static const char *const svc[10] = {"Svc01", "Svc02", "Svc03", "Svc04", "Svc05",
                                        "Svc06", "Svc07", "Svc08", "Svc09", "Svc10"};
    size_t i;
    fake_reset();
    build_machine();
    fake.snaps[0] = &machine.s;
    fake.snap_count = 1;
    for (i = 0; i < 10; i++) {
        fake.services[i].pid = 710;
        fake.services[i].name = svc[i];
    }
    fake.service_count = 10;
    fake.foreground = 2100;
}

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const char *json_args)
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
    x->call.ctx = &x->ctx;
    x->st = tool_find_processes.handler(&x->call);
}

static void done(run *x)
{
    tool_ctx_close(&x->ctx);
    arena_free(&x->a);
}

static yyjson_mut_val *get(yyjson_mut_val *o, const char *k) { return o != NULL ? yyjson_mut_obj_get(o, k) : NULL; }
static yyjson_mut_val *data(run *x) { return get(x->call.structured, "data"); }
static yyjson_mut_val *row_at(run *x, size_t i) { return yyjson_mut_arr_get(get(data(x), "processes"), i); }
static bool ok_result(run *x) { return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL; }
static long long u(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_int(v) ? (long long)yyjson_mut_get_uint(v) : -1; }
static bool str(yyjson_mut_val *v, const char *s) { return v != NULL && yyjson_mut_equals_str(v, s); }
static bool is_null(yyjson_mut_val *v) { return v != NULL && yyjson_mut_is_null(v); }

static bool truncated(run *x) { return yyjson_mut_is_true(get(x->call.structured, "truncated")); }

static size_t written_chars(run *x)
{
    yyjson_alc alc = json_arena_allocator(&x->a);
    size_t len = 0;
    char *text = yyjson_mut_val_write_opts(x->call.structured, 0, &alc, &len, NULL);
    return text != NULL ? len : 0u;
}

static void test_newest_first_and_parents(void)
{
    run x;
    setup_fake();
    call_tool(&x, "{\"name\":\"cmd.exe\"}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(u(get(data(&x), "matches")), 5); /* CMD.EXE folds; cmd.exe.bak does not match */
    CHECK_EQ_INT(u(get(data(&x), "rows_shown")), 5);
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "processes")), 5);
    CHECK_EQ_INT(u(get(row_at(&x, 0), "pid")), 2400); /* newest first: 400, 300, 200, 150, 100 s */
    CHECK_EQ_INT(u(get(row_at(&x, 1), "pid")), 2100);
    CHECK_EQ_INT(u(get(row_at(&x, 2), "pid")), 2200);
    CHECK_EQ_INT(u(get(row_at(&x, 3), "pid")), 2300);
    CHECK_EQ_INT(u(get(row_at(&x, 4), "pid")), 2000);
    CHECK(str(get(row_at(&x, 1), "name"), "CMD.EXE"));               /* as Windows lists it */
    CHECK(str(get(row_at(&x, 1), "parent_name"), "explorer.exe"));
    CHECK_EQ_INT(u(get(row_at(&x, 1), "parent_pid")), 900);
    CHECK(is_null(get(row_at(&x, 3), "parent_name")));                /* parent exited */
    CHECK_EQ_INT(u(get(row_at(&x, 3), "parent_pid")), 1500);         /* still the recorded pid */
    CHECK(is_null(get(row_at(&x, 0), "parent_name")));                /* pid reused by a newer process */
    CHECK(yyjson_mut_is_true(get(row_at(&x, 1), "is_foreground")));
    CHECK(yyjson_mut_is_false(get(row_at(&x, 0), "is_foreground")));
    CHECK(yyjson_mut_is_false(get(row_at(&x, 0), "is_self")));
    CHECK_EQ_INT(u(get(row_at(&x, 1), "session")), 2);
    CHECK(str(get(row_at(&x, 4), "started_utc"), "2022-06-18T04:28:20.000Z")); /* T0 + 100 s */
    CHECK(is_null(get(get(data(&x), "name_filter"), "note")));
    CHECK(!truncated(&x));
    CHECK_EQ_INT(u(get(x.call.structured, "window_ms_actual")), 0);
    CHECK_EQ_INT(fake.snap_calls, 1);                                 /* one snapshot, no window */
    done(&x);
}

static void test_services_and_self(void)
{
    run x;
    yyjson_mut_val *svc;
    setup_fake();
    call_tool(&x, "{\"name\":\"svchost.exe\"}");
    CHECK(ok_result(&x));
    svc = get(row_at(&x, 0), "services");
    CHECK_EQ_INT(yyjson_mut_arr_size(svc), 8);
    CHECK_EQ_INT(u(get(row_at(&x, 0), "services_more")), 2);
    CHECK(str(get(row_at(&x, 0), "parent_name"), "services.exe"));
    CHECK_EQ_INT(u(get(row_at(&x, 0), "session")), 0);
    done(&x);
    setup_fake();
    call_tool(&x, "{\"name\":\"WINPERF-MCP.EXE\"}");
    CHECK(ok_result(&x) && yyjson_mut_is_true(get(row_at(&x, 0), "is_self")));
    done(&x);
    setup_fake(); /* the service list unavailable: a reason, the rows still listed */
    fake.services_status = WP_ERR_IO;
    fake.services_error = 1062;
    call_tool(&x, "{\"name\":\"svchost.exe\"}");
    CHECK(ok_result(&x) && yyjson_mut_arr_size(get(row_at(&x, 0), "services")) == 0);
    CHECK(yyjson_mut_arr_size(get(x.call.structured, "degraded")) == 1);
    done(&x);
}

static void test_no_match_notes(void)
{
    run x;
    const char *note;
    setup_fake();
    call_tool(&x, "{\"name\":\"cmd\"}"); /* no extension: never a loose match, and the hint */
    CHECK(ok_result(&x) && u(get(data(&x), "matches")) == 0);
    note = yyjson_mut_get_str(get(get(data(&x), "name_filter"), "note"));
    CHECK(note != NULL && strstr(note, "no running process") != NULL && strstr(note, "extension") != NULL);
    done(&x);
    setup_fake();
    call_tool(&x, "{\"name\":\"gone.exe\"}");
    note = yyjson_mut_get_str(get(get(data(&x), "name_filter"), "note"));
    CHECK(note != NULL && strstr(note, "extension") == NULL);
    done(&x);
    setup_fake(); /* the idle process is never a match */
    call_tool(&x, "{\"name\":\"System Idle Process\"}");
    CHECK(ok_result(&x) && u(get(data(&x), "matches")) == 0);
    done(&x);
}

static void test_refused_names(void)
{
    static const char *const bad[] = {"{\"name\":\"*.exe\"}", "{\"name\":\"C:\\\\x\\\\cmd.exe\"}", "{}",
                                      "{\"name\":5}", "{\"name\":\"cmd.exe\",\"top_n\":3}", "{\"name\":\"cmd.exe.\"}",
                                      "{\"name\":\"\"}"};
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        run x;
        setup_fake();
        call_tool(&x, bad[i]);
        CHECK(x.st == WP_OK && x.call.is_error);
        CHECK(strstr(x.call.error_text, "name") != NULL || strstr(x.call.error_text, "top_n") != NULL);
        CHECK_EQ_INT(fake.snap_calls, 0); /* refused before reading anything */
        done(&x);
    }
}

/* 45 processes with one name: the newest 40, matches 45, truncated. */
static void test_cap(void)
{
    run x;
    uint32_t i;
    machine_reset();
    for (i = 0; i < 45; i++) proc(5000 + i, 4, "chrome.exe", T0 + (uint64_t)i * SECOND);
    proc_snapshot_sort(&machine.s);
    fake_reset();
    fake.snaps[0] = &machine.s;
    fake.snap_count = 1;
    call_tool(&x, "{\"name\":\"chrome.exe\"}");
    CHECK(ok_result(&x));
    CHECK_EQ_INT(u(get(data(&x), "matches")), 45);
    CHECK_EQ_INT(yyjson_mut_arr_size(get(data(&x), "processes")), PROC_FIND_MAX_ROWS);
    CHECK_EQ_INT(u(get(data(&x), "rows_shown")), PROC_FIND_MAX_ROWS);
    CHECK_EQ_INT(u(get(row_at(&x, 0), "pid")), 5044);  /* newest */
    CHECK_EQ_INT(u(get(row_at(&x, 39), "pid")), 5005); /* the five oldest left out */
    CHECK(truncated(&x));
    CHECK(written_chars(&x) < PROC_FIND_BUDGET_CHARS); /* the row cap applied, not the budget */
    done(&x);
}

/* Every text at its limit (the worst case, measured): 41 processes with names and parent names at
 * 127 bytes and the largest numbers; the newest five rows with 8 services of 64 quotes each (the
 * fake holds 40 services). The budget is reached before 40 rows: rows_shown under 40, matches 41,
 * truncated, and the whole answer within PROC_FIND_BUDGET_CHARS. */
static void test_budget_before_cap(void)
{
    static char svc_quotes[8][300];
    char name[PROC_NAME_MAX], parent[PROC_NAME_MAX], arg[200];
    uint32_t i;
    size_t chars, shown;
    run x;

    memset(name, 'N', PROC_NAME_MAX - 1u);
    name[PROC_NAME_MAX - 1u] = '\0';
    memset(parent, 'P', PROC_NAME_MAX - 1u);
    parent[PROC_NAME_MAX - 1u] = '\0';
    for (i = 0; i < 8; i++) {
        memset(svc_quotes[i], '"', 299);
        svc_quotes[i][299] = '\0';
    }
    machine_reset();
    proc(4000000000u, 0, parent, T0);
    for (i = 0; i < 41; i++) {
        proc_entry *p = proc(4000000001u + i, 4000000000u, name, T0 + (uint64_t)(i + 1) * SECOND);
        p->session_id = 4294967295u;
        p->private_ws_bytes = UINT64_MAX;
    }
    proc_snapshot_sort(&machine.s);
    fake_reset();
    fake.snaps[0] = &machine.s;
    fake.snap_count = 1;
    for (i = 0; i < 40; i++) {
        fake.services[i].pid = 4000000041u - i / 8u; /* the five newest processes, 8 each */
        fake.services[i].name = svc_quotes[i % 8u];
    }
    fake.service_count = 40;
    (void)snprintf(arg, sizeof arg, "{\"name\":\"%s\"}", name);
    call_tool(&x, arg);
    CHECK(ok_result(&x));
    shown = yyjson_mut_arr_size(get(data(&x), "processes"));
    chars = written_chars(&x);
    (void)fprintf(stderr, "worst case: %u characters, about %.0f tokens, %u of 41 rows\n", (unsigned)chars,
                  (double)chars / CHARS_PER_TOKEN, (unsigned)shown);
    CHECK(shown >= 1 && shown < PROC_FIND_MAX_ROWS);
    CHECK_EQ_INT(u(get(data(&x), "rows_shown")), shown);
    CHECK_EQ_INT(u(get(data(&x), "matches")), 41);
    CHECK(truncated(&x));
    CHECK(chars <= PROC_FIND_BUDGET_CHARS);
    CHECK(chars > PROC_FIND_BUDGET_CHARS - 2000u); /* it was the budget that stopped it, close to it */
    done(&x);
}

/* The rule itself (proc_find_rows_within), including a single row over the budget. */
static void test_budget_rule(void)
{
    static const size_t small[3] = {100, 100, 100};
    static const size_t huge[2] = {30000, 10};
    CHECK_EQ_INT(proc_find_rows_within(500, small, 3, 20000), 3);
    CHECK_EQ_INT(proc_find_rows_within(19700, small, 3, 20000), 2);  /* 19 800, then 19 901: the third would pass */
    CHECK_EQ_INT(proc_find_rows_within(19800, small, 3, 20000), 1);  /* 19 900; the second 20 001 */
    CHECK_EQ_INT(proc_find_rows_within(19799, small, 3, 20000), 2);  /* exactly 20 000 fits */
    CHECK_EQ_INT(proc_find_rows_within(500, huge, 2, 20000), 1);     /* one oversized row: still shown */
    CHECK_EQ_INT(proc_find_rows_within(25000, small, 3, 20000), 1);  /* the base alone over: one row */
    CHECK_EQ_INT(proc_find_rows_within(500, small, 0, 20000), 0);    /* no match: no row */
}

static void test_description(void)
{
    size_t n = strlen(tool_find_processes.description);
    (void)fprintf(stderr, "description: %u characters, about %.0f tokens\n", (unsigned)n, (double)n / CHARS_PER_TOKEN);
    CHECK(n <= DESCRIPTION_CHARS_MAX);
    CHECK(strstr(tool_find_processes.description, "history") != NULL); /* exited: a history question */
    CHECK(strstr(tool_find_processes.description, "now running") != NULL);
    CHECK(strstr(tool_find_processes.description, "matches is the full count") != NULL);
}

int main(void)
{
    test_newest_first_and_parents();
    test_services_and_self();
    test_no_match_notes();
    test_refused_names();
    test_cap();
    test_budget_before_cap();
    test_budget_rule();
    test_description();
    return CHECK_DONE();
}
