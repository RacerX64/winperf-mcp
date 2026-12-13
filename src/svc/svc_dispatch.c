/*
 * svc_dispatch.c - run a call inside the service (svc_dispatch.h).
 * Tests: tests/test_svc_dispatch.c (fake collectors), tests/fuzz/fuzz_pipe.c.
 */
#include "svc/svc_dispatch.h"

#include <string.h>

#include "svc/svc_policy.h"
#include "tools/tool.h"

wp_status svc_error_frame(arena *a, bool has_id, uint32_t id, pipe_error code, uint8_t **frame, size_t *frame_len)
{
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_mut_doc *doc = yyjson_mut_doc_new(&alc);
    wp_status st;
    if (doc == NULL) return WP_ERR_NOMEM;
    if ((st = pipe_build_error(doc, has_id, id, code)) != WP_OK) return st;
    return pipe_frame_out(a, doc, PIPE_RESPONSE_MAX, frame, frame_len);
}

/* The arguments object: the call's, or an empty one, as the stdio server passes. */
static yyjson_val *args_or_empty(arena *a, yyjson_val *args)
{
    static const char empty[] = "{}";
    yyjson_alc alc = json_arena_allocator(a);
    yyjson_doc *d;
    if (args != NULL) return args;
    d = yyjson_read_opts((char *)empty, sizeof empty - 1u, YYJSON_READ_NOFLAG, &alc, NULL);
    return d != NULL ? yyjson_doc_get_root(d) : NULL;
}

/* Set the call's foreground pid from what the proxy sent; cleared again after the call. */
static void set_foreground(tool_ctx *ctx, const pipe_request *q)
{
    if (!q->has_foreground_pid) {
        ctx->foreground_source = FG_CALLER_MISSING;
    } else if (q->foreground_pid_invalid) {
        ctx->foreground_source = FG_CALLER_INVALID;
    } else {
        ctx->foreground_source = FG_FROM_CALLER;
    }
    ctx->caller_foreground_pid = q->foreground_pid;
}

wp_status svc_dispatch(tool_ctx *ctx, wp_log *log, arena *a, const pipe_request *q, uint32_t caller_session,
                       uint8_t **frame, size_t *frame_len)
{
    const tool_def *def = NULL;
    tool_call call;
    yyjson_alc alc;
    yyjson_mut_doc *doc;
    wp_status st;

    *frame = NULL;
    *frame_len = 0;
    /* The routing is checked again here, on the service's own reading of the arguments: a
     * proxy cannot get startup_items or service arguments read with the service's rights. */
    if (!svc_service_may_run(q->tool, q->tool_len, q->args) || (def = tool_find_listed(q->tool, q->tool_len, ctx)) == NULL) {
        return svc_error_frame(a, true, q->id, PIPE_ERR_UNKNOWN_TOOL, frame, frame_len);
    }
    alc = json_arena_allocator(a);
    if ((doc = yyjson_mut_doc_new(&alc)) == NULL) return WP_ERR_NOMEM;

    memset(&call, 0, sizeof call);
    call.arena = a;
    call.doc = doc;
    call.args = args_or_empty(a, q->args);
    call.log = log;
    call.era = "service";
    call.protocol_version = "pipe/1";
    call.ctx = ctx;
    if (call.args == NULL) return svc_error_frame(a, true, q->id, PIPE_ERR_INTERNAL, frame, frame_len);

    ctx->via_service = true;
    set_foreground(ctx, q);
    ctx->limit_sessions = true; /* D16: other users' processes are not opened */
    ctx->caller_session = caller_session;
    st = def->handler(&call);
    ctx->foreground_source = FG_CALLER_MISSING; /* never carried into the next call */
    ctx->caller_foreground_pid = 0;
    ctx->caller_session = 0xFFFFFFFFu;

    if (st != WP_OK || (!call.is_error && call.structured == NULL)) {
        log_msg(log, LOG_ERROR, "service call %.*s failed: %s", (int)q->tool_len, q->tool, wp_status_name(st));
        return svc_error_frame(a, true, q->id, PIPE_ERR_INTERNAL, frame, frame_len);
    }
    if (call.is_error) {
        st = pipe_build_tool_error(doc, q->id, call.error_text);
    } else {
        st = pipe_build_result(doc, q->id, call.structured);
    }
    if (st == WP_OK) {
        st = pipe_frame_out(a, doc, PIPE_RESPONSE_MAX, frame, frame_len);
    }
    if (st == WP_ERR_TOO_BIG) {
        log_msg(log, LOG_WARN, "service call %.*s: result over %u bytes", (int)q->tool_len, q->tool,
                (unsigned)PIPE_RESPONSE_MAX);
        return svc_error_frame(a, true, q->id, PIPE_ERR_TOO_LARGE, frame, frame_len);
    }
    if (st != WP_OK) {
        return svc_error_frame(a, true, q->id, PIPE_ERR_INTERNAL, frame, frame_len);
    }
    return WP_OK;
}
