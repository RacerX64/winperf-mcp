/*
 * test_svc_dispatch.c - a call run inside the service (src/svc/svc_dispatch.h) through the
 * real tool handlers on the fake collectors: via_service, the foreground pid the proxy
 * sends (or fails to send), arguments validated again, and the routing checked again.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/proc_delta.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "svc/svc_dispatch.h"
#include "tools/tool.h"

#define FREQ 10000000u
#define SECOND 10000000ull
#define T0 133000000000000000ull

typedef struct snap {
    proc_snapshot s;
    proc_entry procs[4];
    proc_thread threads[4];
} snap;

static snap before, after;

static void add(snap *f, uint32_t pid, const char *name, uint64_t cpu, uint32_t session)
{
    proc_entry *p = &f->procs[f->s.proc_count++];
    proc_thread *t = &f->threads[f->s.thread_count];
    p->pid = pid;
    p->create_time_100ns = T0 - 100 * SECOND;
    p->first_thread = f->s.thread_count++;
    p->thread_count = 1;
    p->user_100ns = cpu;
    p->session_id = session;
    (void)snprintf(p->name, sizeof p->name, "%s", name);
    t->tid = pid + 1;
    t->create_time_100ns = p->create_time_100ns;
    t->user_100ns = cpu;
    t->state = 2;
}

static void machine(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        snap *f = i == 0 ? &before : &after;
        memset(f, 0, sizeof *f);
        f->s.qpc = (uint64_t)i * 3u * FREQ;
        f->s.qpc_frequency = FREQ;
        f->s.system_time_100ns = T0 + (uint64_t)i * 3u * SECOND;
        f->s.logical_processors = 24;
        f->s.procs = f->procs;
        f->s.threads = f->threads;
        add(f, 100, "editor.exe", (uint64_t)i * SECOND, 1);       /* the caller's own session */
        add(f, 200, "spinner.exe", (uint64_t)i * 3u * SECOND, 2); /* another user's (fast user switching) */
        add(f, 300, "svchost.exe", 0, 0);                         /* a service */
        proc_snapshot_sort(&f->s);
    }
    fake_reset();
    fake.snaps[0] = &before.s;
    fake.snaps[1] = &after.s;
    fake.snap_count = 2;
    fake.foreground = 999; /* what Windows would say: never used inside the service */
}

static arena A;
static wp_log LOG;
static tool_ctx CTX;
#define CALLER_SESSION 1u /* the pipe client's session in these tests */

/* Decode `json` as the service does, dispatch it, and read the reply as the proxy does. */
static pipe_error run(const char *json, pipe_reply *p)
{
    pipe_request q;
    yyjson_doc *d;
    uint8_t *frame = NULL;
    size_t len = 0;
    memset(p, 0, sizeof *p);
    memset(&q, 0, sizeof q); /* filled inside a CHECK's && chain: MSVC C4701 otherwise */
    d = pipe_parse(&A, (const uint8_t *)json, strlen(json));
    CHECK(d != NULL && pipe_decode_request(d, &q) == PIPE_OK);
    if (d == NULL) return PIPE_ERR_COUNT;
    CHECK(svc_dispatch(&CTX, &LOG, &A, &q, CALLER_SESSION, &frame, &len) == WP_OK && frame != NULL);
    if (frame == NULL || pipe_header_get(frame) != len - PIPE_HEADER_BYTES) return PIPE_ERR_COUNT;
    d = pipe_parse(&A, frame + PIPE_HEADER_BYTES, len - PIPE_HEADER_BYTES);
    return d != NULL ? pipe_decode_reply(d, p) : PIPE_ERR_COUNT;
}

static yyjson_val *row(const pipe_reply *p, uint32_t pid)
{
    yyjson_val *rows = yyjson_obj_get(yyjson_obj_get(p->result, "data"), "processes"), *r;
    size_t i, max;
    yyjson_arr_foreach(rows, i, max, r) {
        if (yyjson_get_uint(yyjson_obj_get(r, "pid")) == pid) return r;
    }
    return NULL;
}

/* The reason of the degraded[] entry listing `field`, or NULL. */
static const char *degraded_for(const pipe_reply *p, const char *field)
{
    yyjson_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_arr_foreach(yyjson_obj_get(p->result, "degraded"), i, max, e) {
        yyjson_arr_foreach(yyjson_obj_get(e, "fields"), j, fmax, f) {
            if (yyjson_equals_str(f, field)) return yyjson_get_str(yyjson_obj_get(e, "reason"));
        }
    }
    return NULL;
}

#define TOP(ctx) "{\"v\":1,\"type\":\"call\",\"id\":3,\"tool\":\"top_processes\",\"args\":{\"window_seconds\":1}" ctx "}"

static void test_result(void)
{
    pipe_reply p;
    machine();
    CHECK(run(TOP(",\"ctx\":{\"foreground_pid\":100}"), &p) == PIPE_OK && pipe_result_matches(&p, 3, "top_processes", 13));
    CHECK(yyjson_is_true(yyjson_obj_get(p.result, "via_service")));
    CHECK(yyjson_is_true(yyjson_obj_get(row(&p, 100), "is_foreground")));  /* the proxy's pid ... */
    CHECK(yyjson_is_false(yyjson_obj_get(row(&p, 200), "is_foreground")));
    CHECK(degraded_for(&p, "processes.is_foreground") == NULL);            /* ... not Windows' 999 */
    CHECK(CTX.foreground_source == FG_CALLER_MISSING && CTX.caller_foreground_pid == 0); /* not carried over */

    machine();
    CHECK(run(TOP(""), &p) == PIPE_OK && p.type == PIPE_REPLY_RESULT);
    CHECK(degraded_for(&p, "processes.is_foreground") != NULL &&
          strstr(degraded_for(&p, "processes.is_foreground"), "sent no") != NULL);
    CHECK(yyjson_is_false(yyjson_obj_get(row(&p, 100), "is_foreground")));

    machine();
    CHECK(run(TOP(",\"ctx\":{\"foreground_pid\":-1}"), &p) == PIPE_OK && p.type == PIPE_REPLY_RESULT);
    CHECK(degraded_for(&p, "processes.is_foreground") != NULL &&
          strstr(degraded_for(&p, "processes.is_foreground"), "invalid") != NULL);
}

static void test_refusals(void)
{
    pipe_reply p;
    machine();
    /* arguments are validated again, by the tool itself */
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":4,\"tool\":\"top_processes\",\"args\":{\"top_n\":\"x\"}}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_TOOL_ERROR && p.id == 4 && p.text_len > 0);
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":5,\"tool\":\"process_detail\",\"args\":{\"pid\":-1}}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_TOOL_ERROR); /* identifiers are never clamped (D12) */
    /* the routing again, whatever the proxy decided */
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":6,\"tool\":\"startup_items\"}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_ERROR && p.code == PIPE_ERR_UNKNOWN_TOOL && p.id == 6);
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":7,\"tool\":\"services_overview\",\"args\":{\"include_arguments\":true}}",
              &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_ERROR && p.code == PIPE_ERR_UNKNOWN_TOOL);
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":8,\"tool\":\"server_info\"}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_ERROR && p.code == PIPE_ERR_UNKNOWN_TOOL);
    /* Phase 11 (DESIGN D21): the service never sends a ping, asked or not, with or without the
     * gate (its own state never has the flag; this checks the routing alone refuses it too) */
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":10,\"tool\":\"network_latency\"}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_ERROR && p.code == PIPE_ERR_UNKNOWN_TOOL && p.id == 10);
    CTX.gates = TOOL_GATE_PING;
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":11,\"tool\":\"network_latency\",\"args\":{\"count\":1}}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_ERROR && p.code == PIPE_ERR_UNKNOWN_TOOL && p.id == 11);
    CTX.gates = 0u;
    /* history runs in the service (PR 2); with no sampler ring in this test it answers with a
     * tool error that says the service's history is needed, never "unknown tool" */
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":9,\"tool\":\"history\"}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_TOOL_ERROR && p.id == 9 && p.text_len > 0);
}

/* D16: through the service, a process in another user's session is not opened at all. */
static void test_other_sessions(void)
{
    pipe_reply p;
    const char *why;
    machine();
    fake.pinfo.open_error = 0;
    fake.pinfo.same_process = true;
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":11,\"tool\":\"process_detail\","
              "\"args\":{\"pid\":200,\"window_seconds\":1,\"include_thread_modules\":true}}", &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_RESULT && fake.pinfo_calls == 0 && fake.mod_calls == 0); /* nothing opened */
    CHECK(yyjson_is_null(yyjson_obj_get(yyjson_obj_get(p.result, "data"), "image_path")));
    why = degraded_for(&p, "image_path");
    CHECK(why != NULL && strstr(why, "another user's session") != NULL);
    why = degraded_for(&p, "start_module");
    CHECK(why != NULL && strstr(why, "another user's session") != NULL);
    CHECK(yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(p.result, "data"), "session")) == 2); /* the snapshot's facts stay */

    /* the caller's own session and services are opened as before */
    machine();
    fake.pinfo.same_process = true;
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":12,\"tool\":\"process_detail\",\"args\":{\"pid\":100,\"window_seconds\":1}}",
              &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_RESULT && fake.pinfo_calls == 1);
    why = degraded_for(&p, "image_path"); /* the fake has no path: some other reason, not D16 */
    CHECK(why == NULL || strstr(why, "another user's session") == NULL);
    machine();
    fake.pinfo.same_process = true;
    CHECK(run("{\"v\":1,\"type\":\"call\",\"id\":13,\"tool\":\"process_detail\",\"args\":{\"pid\":300,\"window_seconds\":1}}",
              &p) == PIPE_OK);
    CHECK(p.type == PIPE_REPLY_RESULT && fake.pinfo_calls == 1);
    CHECK(!CTX.limit_sessions || CTX.caller_session == 0xFFFFFFFFu); /* not carried into the next call */

    /* the stdio server (no limit) opens any process, as before */
    {
        tool_ctx plain;
        tool_ctx_init(&plain, &collector_ops_fake, &LOG);
        CHECK(tool_ctx_may_open(&plain, 2) && !plain.limit_sessions);
        plain.limit_sessions = true;
        plain.caller_session = 1;
        CHECK(tool_ctx_may_open(&plain, 0) && tool_ctx_may_open(&plain, 1) && !tool_ctx_may_open(&plain, 2));
        tool_ctx_close(&plain);
    }
}

/* The stdio server's context is untouched by all this: via_service false, Windows' pid. */
static void test_stdio_unchanged(void)
{
    tool_ctx plain;
    uint32_t pid;
    const char *why;
    tool_ctx_init(&plain, &collector_ops_fake, &LOG);
    fake.foreground = 999;
    CHECK(!plain.via_service && plain.foreground_source == FG_FROM_OPS);
    CHECK(tool_ctx_foreground_pid(&plain, &pid, &why) && pid == 999 && why == NULL);
    tool_ctx_close(&plain);
}

int main(void)
{
    arena_init(&A, 64u << 20);
    log_init(&LOG, LOG_ERROR);
    LOG.to_stderr = 0;
    fake_reset();
    tool_ctx_init(&CTX, &collector_ops_fake, &LOG);
    test_result();
    test_refusals();
    test_other_sessions();
    test_stdio_unchanged();
    tool_ctx_close(&CTX);
    arena_free(&A);
    return CHECK_DONE();
}
