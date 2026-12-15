/*
 * test_svc_proxy.c - the front-end's proxy (src/svc/svc_proxy.h) on a scripted fake pipe:
 * which calls go to the service, what comes back, every fallback and its degraded[] note,
 * history without the service, and server_info's service block.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "svc/svc_proxy.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

/* ---- the fake pipe ---------------------------------------------------------------------- */

typedef enum fake_answer { ANS_RESULT, ANS_WRONG_ID, ANS_WRONG_TOOL, ANS_TOOL_ERROR, ANS_ERROR, ANS_BROKEN,
                           ANS_TOO_LARGE } fake_answer;

static struct {
    svc_state open_state;
    fake_answer answer;
    pipe_error error_code; /* for ANS_ERROR */
    int opens, calls, closes;
    char last_tool[64];
    uint32_t last_timeout_ms, last_fg;
    bool last_has_fg;
} pipe_fake;

static arena A;
static wp_log LOG;

static procev_report fake_pev; /* what the fake service's hello reports (kept across reset) */

static svc_state f_open(void *ctx, arena *a, proxy_link *out)
{
    (void)ctx; (void)a;
    pipe_fake.opens++;
    out->state = pipe_fake.open_state;
    out->pid_known = pipe_fake.open_state != SVC_STATE_ABSENT;
    out->pid = 4321;
    out->win_error = pipe_fake.open_state == SVC_STATE_ABSENT ? 2u : 0u;
    if (pipe_fake.open_state == SVC_STATE_RUNNING || pipe_fake.open_state == SVC_STATE_VERSION_MISMATCH) {
        out->identity_read = true;
        (void)snprintf(out->version, sizeof out->version, "%s", "0.6.0");
        (void)snprintf(out->build_id, sizeof out->build_id, "%s", "00112233aabbccdd");
        out->pev = fake_pev;
    }
    return pipe_fake.open_state;
}

static yyjson_val *parse(const char *json)
{
    yyjson_alc alc = json_arena_allocator(&A);
    yyjson_doc *d = yyjson_read_opts((char *)json, strlen(json), YYJSON_READ_NOFLAG, &alc, NULL);
    return d != NULL ? yyjson_doc_get_root(d) : NULL;
}

static pipe_error f_call(void *ctx, arena *a, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                         bool has_fg, uint32_t fg, uint32_t timeout_ms, pipe_reply *reply)
{
    char json[256];
    (void)ctx; (void)a; (void)args;
    pipe_fake.calls++;
    (void)snprintf(pipe_fake.last_tool, sizeof pipe_fake.last_tool, "%.*s", (int)tool_len, tool);
    pipe_fake.last_timeout_ms = timeout_ms;
    pipe_fake.last_has_fg = has_fg;
    pipe_fake.last_fg = fg;
    memset(reply, 0, sizeof *reply);
    reply->has_id = true;
    reply->id = id;
    switch (pipe_fake.answer) {
    case ANS_RESULT:
    case ANS_WRONG_ID:
    case ANS_WRONG_TOOL:
        (void)snprintf(json, sizeof json, "{\"tool\":\"%s\",\"via_service\":true,\"degraded\":[],\"data\":{\"from\":\"service\"}}",
                       pipe_fake.answer == ANS_WRONG_TOOL ? "other_tool" : pipe_fake.last_tool);
        reply->type = PIPE_REPLY_RESULT;
        reply->result = parse(json);
        if (pipe_fake.answer == ANS_WRONG_ID) reply->id = id + 1u;
        return PIPE_OK;
    case ANS_TOOL_ERROR:
        reply->type = PIPE_REPLY_TOOL_ERROR;
        reply->text = "invalid input pid: no such process";
        reply->text_len = strlen(reply->text);
        return PIPE_OK;
    case ANS_ERROR:
        reply->type = PIPE_REPLY_ERROR;
        reply->code = pipe_fake.error_code;
        return PIPE_OK;
    case ANS_TOO_LARGE:
        return PIPE_ERR_TOO_LARGE;
    default:
        return PIPE_ERR_BAD_FRAME;
    }
}

static void f_close(void *ctx)
{
    (void)ctx;
    pipe_fake.closes++;
}

static bool f_foreground(void *ctx, uint32_t *pid)
{
    (void)ctx;
    *pid = 777;
    return true;
}

/* 0.14.1: what the fake service manager answers, and how often it was asked. Kept across reset,
 * like fake_pev; PROXY_SCM_UNKNOWN (zero) unless a test sets it. */
static proxy_scm fake_scm;
static int scm_asked;

static proxy_scm f_registered(void *ctx)
{
    (void)ctx;
    scm_asked++;
    return fake_scm;
}

static const proxy_ops fake_pipe = { NULL, f_open, f_call, f_close, f_foreground, f_registered };

/* ---- stand-in tools: the route depends on the name only ----------------------------------- */

static int local_runs;

static wp_status local_handler(tool_call *call)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    local_runs++;
    if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "tool", "x") ||
        !yyjson_mut_obj_add_bool(doc, o, "via_service", call->ctx != NULL && call->ctx->via_service) ||
        !yyjson_mut_obj_add_val(doc, o, "degraded", yyjson_mut_arr(doc))) {
        return WP_ERR_NOMEM;
    }
    call->structured = o;
    return WP_OK;
}

static const tool_def t_top = { "top_processes", "", "", "{}", NULL, local_handler };
static const tool_def t_startup = { "startup_items", "", "", "{}", NULL, local_handler };
static const tool_def t_services = { "services_overview", "", "", "{}", NULL, local_handler };
static const tool_def t_history = { "history", "", "", "{}", NULL, local_handler };

static svc_proxy P;
static tool_ctx CTX;

static void reset(svc_state state, fake_answer answer)
{
    memset(&pipe_fake, 0, sizeof pipe_fake);
    pipe_fake.open_state = state;
    pipe_fake.answer = answer;
    local_runs = 0;
}

/* Run `def` with `args_json` through tool_run, as handlers.c does. */
static wp_status call_tool(const tool_def *def, const char *args_json, tool_call *call)
{
    yyjson_alc alc = json_arena_allocator(&A);
    memset(call, 0, sizeof *call);
    call->arena = &A;
    call->doc = yyjson_mut_doc_new(&alc);
    call->args = parse(args_json);
    call->log = &LOG;
    call->era = "modern";
    call->protocol_version = "2025-11-25";
    call->ctx = &CTX;
    return tool_run(def, call);
}

static const char *note_of(const tool_call *call)
{
    yyjson_mut_val *arr = yyjson_mut_obj_get(call->structured, "degraded"), *e;
    size_t i, max;
    yyjson_mut_arr_foreach(arr, i, max, e) {
        yyjson_mut_val *f = yyjson_mut_arr_get_first(yyjson_mut_obj_get(e, "fields"));
        if (yyjson_mut_equals_str(f, "*")) return yyjson_mut_get_str(yyjson_mut_obj_get(e, "reason"));
    }
    return NULL;
}

static bool from_service(const tool_call *call)
{
    yyjson_mut_val *data = yyjson_mut_obj_get(call->structured, "data");
    return yyjson_mut_equals_str(yyjson_mut_obj_get(data, "from"), "service") &&
           yyjson_mut_get_bool(yyjson_mut_obj_get(call->structured, "via_service"));
}

/* ---- tests ------------------------------------------------------------------------------ */

static void test_routes(void)
{
    tool_call c;
    /* through the service: its result, unchanged, with the foreground pid sent along */
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_top, "{\"window_seconds\":3}", &c) == WP_OK && !c.is_error && from_service(&c));
    CHECK(local_runs == 0 && pipe_fake.calls == 1 && pipe_fake.closes == 1 && note_of(&c) == NULL);
    CHECK(strcmp(pipe_fake.last_tool, "top_processes") == 0 && pipe_fake.last_has_fg && pipe_fake.last_fg == 777);
    CHECK(pipe_fake.last_timeout_ms == (3u + PROXY_SLACK_SECONDS + 1u) * 1000u);

    /* front-end tools never touch the pipe */
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_startup, "{}", &c) == WP_OK && local_runs == 1 && pipe_fake.opens == 0);
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_services, "{\"include_arguments\":true}", &c) == WP_OK && local_runs == 1 && pipe_fake.opens == 0);
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_services, "{\"include_arguments\":false}", &c) == WP_OK && local_runs == 0 && from_service(&c));
    /* null counts as not given (Phase 14): the call without the key, so the service's */
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_services, "{\"include_arguments\":null}", &c) == WP_OK && local_runs == 0 && from_service(&c));
    /* a wrong type goes to the front-end, which refuses it (test_slowpc_tools, test_process_detail) */
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CHECK(call_tool(&t_services, "{\"include_arguments\":\"yes\"}", &c) == WP_OK && local_runs == 1 && pipe_fake.opens == 0);

    /* the service's own context never proxies (remote is NULL there, and via_service set) */
    reset(SVC_STATE_RUNNING, ANS_RESULT);
    CTX.via_service = true;
    CHECK(call_tool(&t_top, "{}", &c) == WP_OK && local_runs == 1 && pipe_fake.opens == 0);
    CTX.via_service = false;
    CTX.remote = NULL;
    CHECK(call_tool(&t_top, "{}", &c) == WP_OK && local_runs == 2 && pipe_fake.opens == 0);
    CTX.remote = &P.remote;
}

static void test_not_usable(void)
{
    static const svc_state states[] = { SVC_STATE_ABSENT, SVC_STATE_REFUSED, SVC_STATE_WRONG_SESSION,
                                        SVC_STATE_UNVERIFIED_OWNER, SVC_STATE_VERSION_MISMATCH, SVC_STATE_BROKEN };
    /* words only that state's sentence has, in the order of states[] */
    static const char *const said[] = {
        "not installed or not started on this PC. Run the winperf-mcp installer and choose \"With the background service\"",
        "allows a different Windows account than this one. Run the winperf-mcp installer from the account",
        "answered in the background service's place and was not trusted",
        "answered in the background service's place and was not trusted",
        "Run the newest winperf-mcp installer. If this message stays",
        "answered in a way this program could not use",
    };
    char tail[64];
    size_t i;
    tool_call c;
    for (i = 0; i < sizeof states / sizeof states[0]; i++) {
        reset(states[i], ANS_RESULT);
        CHECK(call_tool(&t_top, "{}", &c) == WP_OK && !c.is_error && local_runs == 1);
        CHECK(pipe_fake.calls == 0 && pipe_fake.closes == 1 && note_of(&c) == NULL); /* nothing sent; no note */
        reset(states[i], ANS_RESULT);
        CHECK(call_tool(&t_history, "{}", &c) == WP_OK && c.is_error && local_runs == 0);
        /* each state has its own sentence (Phase 14): it says what to do, it ends with the
         * state's name whole (so it was not cut at error_text's size), and it names no
         * document and no path */
        CHECK(strstr(c.error_text, "history ") == c.error_text && strstr(c.error_text, said[i]) != NULL);
        (void)snprintf(tail, sizeof tail, " (service state: %s)", svc_state_names[states[i]]);
        CHECK(strlen(c.error_text) > strlen(tail) &&
              strcmp(c.error_text + strlen(c.error_text) - strlen(tail), tail) == 0);
        CHECK(strstr(c.error_text, "BUILDING") == NULL && strstr(c.error_text, ".md") == NULL &&
              strchr(c.error_text, '\\') == NULL);
    }
    /* refused before it started: run here without a note */
    {
        static const pipe_error codes[] = { PIPE_ERR_BUSY, PIPE_ERR_UNKNOWN_TOOL, PIPE_ERR_VERSION, PIPE_ERR_BAD_FRAME };
        for (i = 0; i < sizeof codes / sizeof codes[0]; i++) {
            reset(SVC_STATE_RUNNING, ANS_ERROR);
            pipe_fake.error_code = codes[i];
            CHECK(call_tool(&t_top, "{}", &c) == WP_OK && local_runs == 1 && note_of(&c) == NULL);
            {
                pipe_reply r;
                memset(&r, 0, sizeof r);
                r.type = PIPE_REPLY_ERROR;
                r.code = codes[i];
                CHECK(svc_proxy_failure_reason(PIPE_OK, &r) == NULL);
            }
        }
    }
}

static void test_failures(void)
{
    struct { fake_answer answer; pipe_error code; const char *says; } cases[] = {
        { ANS_BROKEN, PIPE_OK, "stopped or did not answer" },
        { ANS_TOO_LARGE, PIPE_OK, "1 MiB" },
        { ANS_ERROR, PIPE_ERR_STOPPING, "stopped during the call" },
        { ANS_ERROR, PIPE_ERR_ABORTED_SLEEP, "went to sleep" },
        { ANS_ERROR, PIPE_ERR_TOO_LARGE, "1 MiB" },
        { ANS_ERROR, PIPE_ERR_INTERNAL, "internal error" },
        { ANS_WRONG_ID, PIPE_OK, "did not match" },
        { ANS_WRONG_TOOL, PIPE_OK, "did not match" },
    };
    size_t i;
    tool_call c;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const char *note;
        reset(SVC_STATE_RUNNING, cases[i].answer);
        pipe_fake.error_code = cases[i].code;
        CHECK(call_tool(&t_top, "{}", &c) == WP_OK && !c.is_error && local_runs == 1 && !from_service(&c));
        note = note_of(&c);
        CHECK(note != NULL && strstr(note, cases[i].says) != NULL && strstr(note, "measured again in this process") != NULL);
        CHECK(!yyjson_mut_get_bool(yyjson_mut_obj_get(c.structured, "via_service")));
        /* history has nothing to fall back on */
        reset(SVC_STATE_RUNNING, cases[i].answer);
        pipe_fake.error_code = cases[i].code;
        CHECK(call_tool(&t_history, "{}", &c) == WP_OK && c.is_error && local_runs == 0);
    }
    /* a tool error from the service is the answer (it validated the arguments itself) */
    reset(SVC_STATE_RUNNING, ANS_TOOL_ERROR);
    CHECK(call_tool(&t_top, "{\"pid\":5}", &c) == WP_OK && c.is_error && local_runs == 0);
    CHECK(strcmp(c.error_text, "invalid input pid: no such process") == 0);
}

static void test_timeout(void)
{
    CHECK(svc_proxy_timeout_ms(NULL) == (PROXY_DEFAULT_WINDOW_S + PROXY_SLACK_SECONDS + 1u) * 1000u);
    CHECK(svc_proxy_timeout_ms(parse("{\"window_seconds\":0}")) == (PROXY_SLACK_SECONDS + 1u) * 1000u);
    CHECK(svc_proxy_timeout_ms(parse("{\"window_seconds\":2.5}")) == (2u + PROXY_SLACK_SECONDS + 1u) * 1000u);
    CHECK(svc_proxy_timeout_ms(parse("{\"window_seconds\":-4}")) == (PROXY_DEFAULT_WINDOW_S + PROXY_SLACK_SECONDS + 1u) * 1000u);
    CHECK(svc_proxy_timeout_ms(parse("{\"window_seconds\":1e9}")) == (PROXY_MAX_WINDOW_S + PROXY_SLACK_SECONDS + 1u) * 1000u);
    CHECK(svc_proxy_timeout_ms(parse("{\"window_seconds\":\"5\"}")) == (PROXY_DEFAULT_WINDOW_S + PROXY_SLACK_SECONDS + 1u) * 1000u);
}

static yyjson_mut_val *service_block(svc_state state)
{
    const tool_def *si = tool_find("server_info", 11);
    tool_call c;
    reset(state, ANS_RESULT);
    CHECK(si != NULL);
    if (si == NULL || call_tool(si, "{}", &c) != WP_OK || c.structured == NULL) return NULL;
    CHECK(pipe_fake.calls == 0 && pipe_fake.opens == pipe_fake.closes); /* a hello at most, never a call */
    CHECK(yyjson_mut_is_str(yyjson_mut_obj_get(yyjson_mut_obj_get(yyjson_mut_obj_get(c.structured, "data"), "server"),
                                               "build_id")));
    return yyjson_mut_obj_get(yyjson_mut_obj_get(c.structured, "data"), "service");
}

/* 0.14.1: when nothing answers at the pipe, Windows is asked whether the service is registered.
 * history's sentence and server_info's two fields follow the answer; no other state asks. */
static void test_registered(void)
{
    static const struct { proxy_scm scm; const char *says; const char *not_says; int registered; const char *state; } t[] = {
        /* not known, and not registered: the sentence of 0.14.0 */
        {PROXY_SCM_UNKNOWN, "not installed or not started on this PC. Run the winperf-mcp installer", "It is installed", 0, NULL},
        {PROXY_SCM_NOT_REGISTERED, "not installed or not started on this PC. Run the winperf-mcp installer", "It is installed", 2, NULL},
        /* registered and not running: wait; and what to do if it stays so */
        {PROXY_SCM_STOPPED, "It is installed and not running now. Windows starts it a few minutes after the PC starts: "
                            "ask again in a few minutes.", "not installed", 1, "stopped"},
        {PROXY_SCM_REGISTERED, "It is installed and not running now.", "not installed", 1, NULL},
        {PROXY_SCM_STOP_PENDING, "It is installed and not running now.", "not installed", 1, "stop_pending"},
        {PROXY_SCM_PAUSED, "It is installed and not running now.", "not installed", 1, "paused"},
        /* registered and up, the pipe not there yet: not "not running" */
        {PROXY_SCM_START_PENDING, "Windows reports it starting or running, but it does not answer yet", "not running now", 1, "start_pending"},
        {PROXY_SCM_RUNNING, "Windows reports it starting or running, but it does not answer yet", "not running now", 1, "running"},
        /* a value outside the list counts as not known */
        {PROXY_SCM_COUNT, "not installed or not started on this PC.", "It is installed", 0, NULL},
    };
    static const char tail[] = " (service state: absent)";
    size_t i;
    tool_call c;
    yyjson_mut_val *s;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        fake_scm = t[i].scm;
        scm_asked = 0;
        reset(SVC_STATE_ABSENT, ANS_RESULT);
        CHECK(call_tool(&t_history, "{}", &c) == WP_OK && c.is_error && local_runs == 0);
        if (strstr(c.error_text, t[i].says) == NULL || strstr(c.error_text, t[i].not_says) != NULL) {
            (void)fprintf(stderr, "registered case %u: %s\n", (unsigned)i, c.error_text);
            CHECK(0);
        }
        CHECK(strstr(c.error_text, "history needs the background service") == c.error_text);
        CHECK(strlen(c.error_text) > sizeof tail && /* whole: not cut at error_text's size */
              strcmp(c.error_text + strlen(c.error_text) - (sizeof tail - 1u), tail) == 0);
        CHECK(strchr(c.error_text, '\\') == NULL && strstr(c.error_text, ".md") == NULL);
        CHECK_EQ_INT(scm_asked, 1);

        /* a tool that can run here does: Windows is not asked for it */
        scm_asked = 0;
        reset(SVC_STATE_ABSENT, ANS_RESULT);
        CHECK(call_tool(&t_top, "{}", &c) == WP_OK && !c.is_error && local_runs == 1);
        CHECK_EQ_INT(scm_asked, 0);

        /* server_info: the two fields */
        scm_asked = 0;
        s = service_block(SVC_STATE_ABSENT);
        CHECK_EQ_INT(scm_asked, 1);
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "state"), "absent"));
        if (t[i].registered == 0) CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "registered")));
        if (t[i].registered == 1) CHECK(yyjson_mut_is_true(yyjson_mut_obj_get(s, "registered")));
        if (t[i].registered == 2) CHECK(yyjson_mut_is_false(yyjson_mut_obj_get(s, "registered")));
        if (t[i].state == NULL) {
            CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "windows_state")));
        } else {
            CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "windows_state"), t[i].state));
        }
    }
    /* the sentence that says what to do names the installer's own label, and starts nothing itself */
    fake_scm = PROXY_SCM_STOPPED;
    reset(SVC_STATE_ABSENT, ANS_RESULT);
    CHECK(call_tool(&t_history, "{}", &c) == WP_OK && c.is_error);
    CHECK(strstr(c.error_text, "restart Windows; or run the winperf-mcp installer again and choose "
                               "\"With the background service\", which starts it (Windows asks for an "
                               "administrator's approval once). (service state: absent)") != NULL);

    /* every other state: Windows is not asked, and both fields are null */
    {
        static const svc_state others[] = { SVC_STATE_RUNNING, SVC_STATE_REFUSED, SVC_STATE_WRONG_SESSION,
                                            SVC_STATE_UNVERIFIED_OWNER, SVC_STATE_VERSION_MISMATCH, SVC_STATE_BROKEN };
        fake_scm = PROXY_SCM_STOPPED;
        for (i = 0; i < sizeof others / sizeof others[0]; i++) {
            scm_asked = 0;
            s = service_block(others[i]);
            CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "registered")));
            CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "windows_state")));
            reset(others[i], ANS_RESULT);
            (void)call_tool(&t_history, "{}", &c);
            CHECK_EQ_INT(scm_asked, 0);
        }
    }
    fake_scm = PROXY_SCM_UNKNOWN;
}

static void test_server_info(void)
{
    yyjson_mut_val *s = service_block(SVC_STATE_RUNNING);
    CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "state"), "running") && pipe_fake.opens == 1);
    CHECK(yyjson_mut_get_uint(yyjson_mut_obj_get(s, "pid")) == 4321);
    CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "build_id"), "00112233aabbccdd"));
    s = service_block(SVC_STATE_VERSION_MISMATCH);
    CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "state"), "version_mismatch"));
    CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "version"), "0.6.0"));
    CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "process_events"))); /* the hello had none */
    s = service_block(SVC_STATE_ABSENT);
    CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(s, "state"), "absent"));
    CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "process_events")));
    CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(s, "pid")) && yyjson_mut_is_null(yyjson_mut_obj_get(s, "version")));
    CHECK(yyjson_mut_get_uint(yyjson_mut_obj_get(s, "win_error")) == 2);
    /* Phase 7: the process-event state from the hello */
    {
        yyjson_mut_val *pe;
        memset(&fake_pev, 0, sizeof fake_pev);
        fake_pev.present = true;
        fake_pev.state = PEV_STATE_RUNNING;
        fake_pev.since_100ns = 133000000000000000ull;
        s = service_block(SVC_STATE_RUNNING);
        pe = yyjson_mut_obj_get(s, "process_events");
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(pe, "state"), "running"));
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(pe, "session"), "winperf-mcp-procevents"));
        CHECK(yyjson_mut_is_str(yyjson_mut_obj_get(pe, "since_utc")));
        CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(pe, "failed_step")) &&
              yyjson_mut_get_uint(yyjson_mut_obj_get(pe, "win_error")) == 0u);
        CHECK(yyjson_mut_arr_size(yyjson_mut_obj_get(pe, "unread")) == 0u &&
              yyjson_mut_get_bool(yyjson_mut_obj_get(pe, "unread_more")) == false);

        fake_pev.state = PEV_STATE_FAILED;
        fake_pev.win_error = 5u;
        fake_pev.step = 3u;
        fake_pev.since_100ns = 0u;
        fake_pev.unread_n = 1u;
        fake_pev.unread_id[0] = 1u;
        fake_pev.unread_version[0] = 5u;
        fake_pev.unread_more = true;
        s = service_block(SVC_STATE_RUNNING);
        pe = yyjson_mut_obj_get(s, "process_events");
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(pe, "state"), "failed"));
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(pe, "failed_step"), "OpenTrace"));
        CHECK(yyjson_mut_get_uint(yyjson_mut_obj_get(pe, "win_error")) == 5u);
        CHECK(yyjson_mut_is_null(yyjson_mut_obj_get(pe, "since_utc"))); /* unknown: null, not 1601 */
        CHECK(yyjson_mut_equals_str(yyjson_mut_arr_get_first(yyjson_mut_obj_get(pe, "unread")),
                                    "start (id 1) version 5: not read"));
        CHECK(yyjson_mut_get_bool(yyjson_mut_obj_get(pe, "unread_more")));

        fake_pev.state = PEV_STATE_DISABLED;
        fake_pev.unread_n = 0u;
        fake_pev.unread_more = false;
        s = service_block(SVC_STATE_RUNNING);
        pe = yyjson_mut_obj_get(s, "process_events");
        CHECK(yyjson_mut_equals_str(yyjson_mut_obj_get(pe, "state"), "disabled") &&
              yyjson_mut_is_null(yyjson_mut_obj_get(pe, "failed_step")));
        memset(&fake_pev, 0, sizeof fake_pev);
    }
    /* --no-service: no block at all */
    CTX.remote = NULL;
    s = service_block(SVC_STATE_RUNNING);
    CHECK(s == NULL && pipe_fake.opens == 0);
    CTX.remote = &P.remote;
}

int main(void)
{
    arena_init(&A, 64u << 20);
    log_init(&LOG, LOG_ERROR);
    LOG.to_stderr = 0;
    fake_reset();
    tool_ctx_init(&CTX, &collector_ops_fake, &LOG);
    svc_proxy_init(&P, &fake_pipe, &LOG);
    CTX.remote = &P.remote;
    test_routes();
    test_not_usable();
    test_failures();
    test_timeout();
    test_registered();
    test_server_info();
    tool_ctx_close(&CTX);
    arena_free(&A);
    return CHECK_DONE();
}
