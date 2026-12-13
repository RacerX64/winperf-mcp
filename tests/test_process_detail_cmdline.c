/*
 * test_process_detail_cmdline.c - process_detail's include_command_line (Phase 9, Issue #4;
 * owner's decisions, build\p9-batch1.md) on fake collectors. The fake runs the real
 * pc_finish over the units a test gives it, so these tests hold the NUL rule end to end:
 * the text ends at the first NUL; command_line_chars is the visible length; an empty visible
 * text (a NUL at the start, or an empty command line) is null with one reason that does not
 * say which; the cut at 1024 with `truncated`; cleaning; each refusal's reason; never read
 * inside the service; the input's type; and the size the two fields add at worst.
 */
#include <stdlib.h>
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

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[4];
    proc_thread threads[4];
} snap;

static snap before, after;

static void add_proc(snap *f, uint32_t pid, const char *name)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->parent_pid = 4;
    p->create_time_100ns = OLD;
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    p->session_id = 1;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1u;
    t->create_time_100ns = OLD;
    t->state = 2;
}

static void build(snap *f, uint64_t k)
{
    memset(f, 0, sizeof *f);
    f->s.qpc = k * 2u * FREQ;
    f->s.qpc_frequency = FREQ;
    f->s.system_time_100ns = T0 + k * 2u * SECOND;
    f->s.logical_processors = 8;
    f->s.procs = f->procs;
    f->s.threads = f->threads;
    add_proc(f, 4, "System");
    add_proc(f, 100, "app.exe");
    proc_snapshot_sort(&f->s);
}

static char path_text[] = "C:\\Apps\\app.exe";

static void setup(void)
{
    fake_reset();
    build(&before, 0);
    build(&after, 1);
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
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

/* Units from ASCII text; '|' stands for a NUL. */
static uint16_t units[4096];
static void set_units(const char *ascii)
{
    size_t i, n = strlen(ascii);
    for (i = 0; i < n; i++) {
        units[i] = ascii[i] == '|' ? 0u : (uint16_t)(unsigned char)ascii[i];
    }
    fake.cmd_units = units;
    fake.cmd_count = n;
}

typedef struct run {
    arena a;
    wp_log log;
    tool_ctx ctx;
    tool_call call;
    wp_status st;
} run;

static void call_tool(run *x, const char *json_args, bool in_service)
{
    yyjson_alc alc;
    yyjson_doc *d;
    fake.snap_calls = 0; /* each call takes the same two snapshots */
    fake.cmd_calls = 0;
    arena_init(&x->a, 8u << 20);
    alc = json_arena_allocator(&x->a);
    log_init(&x->log, LOG_ERROR);
    x->log.to_stderr = 0;
    tool_ctx_init(&x->ctx, &collector_ops_fake, &x->log);
    x->ctx.via_service = in_service;
    d = yyjson_read_opts((char *)json_args, strlen(json_args), 0, &alc, NULL);
    CHECK(d != NULL);
    memset(&x->call, 0, sizeof x->call);
    x->call.arena = &x->a;
    x->call.doc = yyjson_mut_doc_new(&alc);
    x->call.args = yyjson_doc_get_root(d);
    x->call.log = &x->log;
    x->call.ctx = &x->ctx;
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

static bool ok_result(run *x)
{
    return x->st == WP_OK && !x->call.is_error && x->call.structured != NULL;
}

static const char *degraded_for(run *x, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(get(x->call.structured, "degraded"), i, max, e) {
        yyjson_mut_arr_foreach(get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) {
                return yyjson_mut_get_str(get(e, "reason"));
            }
        }
    }
    return NULL;
}

static bool truncated(run *x)
{
    return yyjson_mut_get_bool(get(x->call.structured, "truncated"));
}

static const char *cmd(run *x)
{
    return yyjson_mut_get_str(get(data(x), "command_line"));
}

static long long cmd_chars(run *x)
{
    yyjson_mut_val *v = get(data(x), "command_line_chars");
    return v == NULL || yyjson_mut_is_null(v) ? -1 : (long long)yyjson_mut_get_uint(v);
}

/* Both fields null, one degraded[] entry naming both, with this reason (substring). */
static bool both_null_because(run *x, const char *says)
{
    const char *a = degraded_for(x, "command_line"), *b = degraded_for(x, "command_line_chars");
    return yyjson_mut_is_null(get(data(x), "command_line")) && yyjson_mut_is_null(get(data(x), "command_line_chars")) &&
           a != NULL && a == b && strstr(a, says) != NULL;
}

/* ---- tests -------------------------------------------------------------------------------- */

static void test_off_by_default(void)
{
    run x;
    setup();
    set_units("app.exe --secret");
    call_tool(&x, "{\"pid\":100}", false);
    CHECK(ok_result(&x));
    CHECK(get(data(&x), "command_line") == NULL);       /* absent, not null */
    CHECK(get(data(&x), "command_line_chars") == NULL);
    CHECK_EQ_INT(fake.cmd_calls, 0);
    done(&x);
    call_tool(&x, "{\"pid\":100,\"include_command_line\":false}", false);
    CHECK(ok_result(&x) && get(data(&x), "command_line") == NULL && fake.cmd_calls == 0);
    done(&x);
}

static void test_read(void)
{
    run x;
    setup();
    set_units("\"C:\\Apps\\app.exe\" --type=renderer --lang=en");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x));
    CHECK(strcmp(cmd(&x), "\"C:\\Apps\\app.exe\" --type=renderer --lang=en") == 0);
    CHECK_EQ_INT(cmd_chars(&x), 43);
    CHECK(!truncated(&x));
    CHECK(degraded_for(&x, "command_line") == NULL);
    CHECK_EQ_INT(fake.cmd_calls, 1);
    CHECK_EQ_INT(fake.cmd_last_pid, 100);
    CHECK_EQ_INT(fake.cmd_last_flags, PC_WANT_TEXT);   /* never PC_WANT_RAW from a tool */
    CHECK_EQ_INT(fake.cmd_last_max, 1024);
    done(&x);
}

/* The owner's rule, with the three positions of a NUL (and the empty line). */
static void test_nul_rule(void)
{
    run x;
    const char *empty_reason;
    setup();
    /* NUL at the start: as an empty command line, null with a reason */
    set_units("|app.exe --password=hunter2");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x));
    CHECK(both_null_because(&x, "empty command line"));
    empty_reason = degraded_for(&x, "command_line");
    CHECK(empty_reason != NULL && strstr(empty_reason, "NUL") == NULL); /* does not say why it is empty */
    done(&x);
    /* an empty command line: the same, word for word */
    setup();
    set_units("");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "empty command line: Task Manager shows none"));
    done(&x);
    /* NUL in the middle: the text up to it, its length; nothing after it anywhere */
    setup();
    set_units("app.exe --user=bob|--password=hunter2");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x));
    CHECK(strcmp(cmd(&x), "app.exe --user=bob") == 0);
    CHECK_EQ_INT(cmd_chars(&x), 18);
    CHECK(!truncated(&x));
    CHECK(degraded_for(&x, "command_line") == NULL); /* no hint that something followed */
    done(&x);
    /* NUL at the end: as if it were not there */
    setup();
    set_units("app.exe --flag|");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && strcmp(cmd(&x), "app.exe --flag") == 0 && cmd_chars(&x) == 14);
    done(&x);
    /* the WmiPrvSE shape seen on the PC: NULs between arguments */
    setup();
    set_units("C:\\WINDOWS\\system32\\wbem\\wmiprvse.exe|-secured|-Embedding");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && strcmp(cmd(&x), "C:\\WINDOWS\\system32\\wbem\\wmiprvse.exe") == 0 && cmd_chars(&x) == 37);
    done(&x);
}

static void test_cut_and_cleaning(void)
{
    run x;
    size_t i;
    const char *t;
    setup();
    /* 1500 characters: cut at 1024, truncated; chars is the full visible length */
    for (i = 0; i < 1500; i++) units[i] = 'a';
    fake.cmd_units = units;
    fake.cmd_count = 1500;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && strlen(cmd(&x)) == 1024 && cmd_chars(&x) == 1500 && truncated(&x));
    done(&x);
    /* exactly 1024: not cut */
    fake.cmd_count = 1024;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && strlen(cmd(&x)) == 1024 && !truncated(&x));
    done(&x);
    /* a surrogate pair (U+1F600) as the 1024th character: kept whole, then cut */
    for (i = 0; i < 1023; i++) units[i] = 'a';
    units[1023] = 0xD83Du;
    units[1024] = 0xDE00u;
    units[1025] = 'b';
    fake.cmd_count = 1026;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    t = cmd(&x);
    CHECK(ok_result(&x) && t != NULL && strlen(t) == 1023u + 4u && memcmp(t + 1023, "\xF0\x9F\x98\x80", 4) == 0);
    CHECK(truncated(&x) && cmd_chars(&x) == 1026);
    done(&x);
    /* a pair as the 1025th character: left out whole, never half of it */
    for (i = 0; i < 1024; i++) units[i] = 'a';
    units[1024] = 0xD83Du;
    units[1025] = 0xDE00u;
    fake.cmd_count = 1026;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    t = cmd(&x);
    CHECK(ok_result(&x) && t != NULL && strlen(t) == 1024u && truncated(&x));
    done(&x);
    /* every character a pair (2048 units for 1024 characters): exactly 1024, not cut */
    for (i = 0; i < 2048; i += 2) { units[i] = 0xD83Du; units[i + 1] = 0xDE00u; }
    fake.cmd_count = 2048;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    t = cmd(&x);
    CHECK(ok_result(&x) && t != NULL && strlen(t) == 4096u && !truncated(&x) && cmd_chars(&x) == 2048);
    done(&x);
    /* control and invisible characters, a lone surrogate: each one '?' */
    units[0] = 'a'; units[1] = 0x09u; units[2] = 0x1Bu; units[3] = 0x202Eu; units[4] = 0xDC00u; units[5] = 'z';
    fake.cmd_count = 6;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && strcmp(cmd(&x), "a????z") == 0 && cmd_chars(&x) == 6);
    done(&x);
}

static void test_refusals(void)
{
    run x;
    setup();
    /* the limited open refused: the same reason, the same entry as image_path; not read again */
    fake.pinfo.open_error = 5;
    set_units("app.exe");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "access denied"));
    CHECK(degraded_for(&x, "command_line") == degraded_for(&x, "image_path"));
    CHECK_EQ_INT(fake.cmd_calls, 0);
    done(&x);

    setup();
    fake.cmd_stage = PC_STAGE_QUERY;
    fake.cmd_error = 0xC0000225u;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "no image file"));
    done(&x);
    fake.cmd_error = 0x8000000Du;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "an isolated process"));
    done(&x);
    fake.cmd_error = 0xC0000022u;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "NTSTATUS 0xC0000022"));
    done(&x);
    fake.cmd_stage = PC_STAGE_UNAVAILABLE;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "cannot be read on this Windows"));
    done(&x);
    fake.cmd_stage = PC_STAGE_MALFORMED;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "out of bounds"));
    done(&x);
    fake.cmd_stage = PC_STAGE_NOT_SAME;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "pid was reused"));
    done(&x);
    fake.cmd_stage = PC_STAGE_OPEN;
    fake.cmd_error = 5;
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    CHECK(ok_result(&x) && both_null_because(&x, "access denied"));
    done(&x);
}

static void test_never_in_service(void)
{
    run x;
    setup();
    set_units("app.exe --token=abc");
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", true);
    CHECK(ok_result(&x) && both_null_because(&x, "never by the service"));
    CHECK_EQ_INT(fake.cmd_calls, 0);
    done(&x);
}

static void test_input_type(void)
{
    run x;
    setup();
    call_tool(&x, "{\"pid\":100,\"include_command_line\":\"yes\"}", false);
    CHECK(x.st == WP_OK && x.call.is_error && strstr(x.call.error_text, "include_command_line") != NULL);
    CHECK_EQ_INT(fake.cmd_calls, 0);
    done(&x);
}

/* What the two fields add at worst: 1024 backslashes (each written as two characters in
 * JSON) against the same call without the input. Tokens at 3.42 characters each, as
 * test_history_tool counts them. */
static void test_size(void)
{
    run x;
    size_t i, with_len = 0, without_len = 0;
    char *w;
    setup();
    for (i = 0; i < 1500; i++) units[i] = '\\';
    fake.cmd_units = units;
    fake.cmd_count = 1500;
    call_tool(&x, "{\"pid\":100}", false);
    w = yyjson_mut_val_write(x.call.structured, 0, &without_len);
    CHECK(w != NULL);
    free(w);
    done(&x);
    call_tool(&x, "{\"pid\":100,\"include_command_line\":true}", false);
    w = yyjson_mut_val_write(x.call.structured, 0, &with_len);
    CHECK(w != NULL);
    free(w);
    done(&x);
    (void)fprintf(stderr, "size: without %zu, with %zu characters: +%zu (about %zu tokens)\n", without_len, with_len,
                  with_len - without_len, (size_t)((double)(with_len - without_len) / 3.42 + 0.5));
    CHECK(with_len > without_len && with_len - without_len <= 2100u); /* 2048 + the keys */
}

int main(void)
{
    test_off_by_default();
    test_read();
    test_nul_rule();
    test_cut_and_cleaning();
    test_refusals();
    test_never_in_service();
    test_input_type();
    test_size();
    return CHECK_DONE();
}
