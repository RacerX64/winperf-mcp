/*
 * server_info.c - the Phase 1 stub tool: who is this server, how was it built, and which
 * protocol revision is the caller using. Takes no arguments, reads no telemetry.
 */
#include "tools/envelope.h"
#include "tools/schemas.h"
#include "tools/tool_ctx.h"

#include "core/platform.h"
#include "core/procev_parse.h" /* procev_unread_text */
#include "core/timefmt.h"
#include "mcp/framing.h"
#include "mcp/versions.h"
#include "version.h"

/* The preprocessor runs before the compiler. `#x` turns a macro argument into a string
 * literal; the two-step STR/STR2 dance makes it expand _MSC_FULL_VER to its number first. */
#define WP_STR2(x) #x
#define WP_STR(x) WP_STR2(x)

#if defined(_MSC_VER)
#define WP_COMPILER "MSVC " WP_STR(_MSC_FULL_VER)
#elif defined(__clang__)
#define WP_COMPILER "clang " __clang_version__
#elif defined(__GNUC__)
#define WP_COMPILER "gcc " __VERSION__
#else
#define WP_COMPILER "unknown"
#endif

#if defined(NDEBUG)
#define WP_BUILD "release"
#else
#define WP_BUILD "debug"
#endif

#if defined(__SANITIZE_ADDRESS__)
#define WP_ASAN true
#else
#define WP_ASAN false
#endif

static yyjson_mut_val *string_array(yyjson_mut_doc *doc, const char *const *items, size_t count)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    if (arr == NULL) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        if (!yyjson_mut_arr_add_str(doc, arr, items[i])) {
            return NULL;
        }
    }
    return arr;
}

/* data.service.process_events (Phase 7, P2-2): the service's process-event session as its
 * hello reports it; null when the hello had none (an older service, or no hello at all). */
static yyjson_mut_val *process_events(yyjson_mut_doc *doc, const procev_report *r)
{
    yyjson_mut_val *o, *unread;
    char since[32], text[64];
    uint8_t i;
    if (!r->present) return yyjson_mut_null(doc);
    o = yyjson_mut_obj(doc);
    unread = yyjson_mut_arr(doc);
    if (o == NULL || unread == NULL) return NULL;
    wp_filetime_to_iso(r->since_100ns, since, sizeof since);
    for (i = 0; i < r->unread_n && i < PROCEV_REPORT_UNREAD_MAX; i++) {
        (void)procev_unread_text(text, sizeof text, r->unread_id[i], r->unread_version[i]);
        if (!yyjson_mut_arr_add_strcpy(doc, unread, text)) return NULL;
    }
    if (!yyjson_mut_obj_add_str(doc, o, "state", procev_state_name(r->state)) ||
        !yyjson_mut_obj_add_str(doc, o, "session", PROCEV_SESSION_NAME) ||
        !(r->since_100ns != 0u ? yyjson_mut_obj_add_strcpy(doc, o, "since_utc", since)
                               : yyjson_mut_obj_add_null(doc, o, "since_utc")) ||
        !yyjson_mut_obj_add_uint(doc, o, "win_error", r->state == PEV_STATE_FAILED ? r->win_error : 0u) ||
        !(r->state == PEV_STATE_FAILED && procev_step_name(r->step)[0] != '\0'
              ? yyjson_mut_obj_add_str(doc, o, "failed_step", procev_step_name(r->step))
              : yyjson_mut_obj_add_null(doc, o, "failed_step")) ||
        !yyjson_mut_obj_add_val(doc, o, "unread", unread) || !yyjson_mut_obj_add_bool(doc, o, "unread_more", r->unread_more)) {
        return NULL;
    }
    return o;
}

/* data.active_tests (Phase 11, flag F5): always present, so the owner can check from any
 * client whether network_latency is on; never the configured address. */
static yyjson_mut_val *active_tests(yyjson_mut_doc *doc, const tool_ctx *ctx)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *p = yyjson_mut_obj(doc);
    bool on = ctx != NULL && (ctx->gates & TOOL_GATE_PING) != 0u;
    if (o == NULL || p == NULL || !yyjson_mut_obj_add_bool(doc, p, "enabled", on) ||
        !(on ? yyjson_mut_obj_add_str(doc, p, "public_target", ctx->ping_public_set ? "configured" : "not_configured")
             : yyjson_mut_obj_add_null(doc, p, "public_target")) ||
        !yyjson_mut_obj_add_val(doc, o, "network_latency", p)) {
        return NULL;
    }
    return o;
}

/* data.service (Phase 6): what the front-end finds on the pipe now. Only in the stdio
 * front-end with a service link (not with --no-service, and never inside the service). */
static wp_status add_service(tool_call *call, yyjson_mut_val *data)
{
    yyjson_mut_doc *doc = call->doc;
    tool_service_view v;
    yyjson_mut_val *o;
    if (call->ctx == NULL || call->ctx->remote == NULL || call->ctx->via_service) {
        return WP_OK;
    }
    call->ctx->remote->status(call->ctx->remote->ctx, call->arena, &v);
    if ((o = yyjson_mut_obj(doc)) == NULL || !yyjson_mut_obj_add_str(doc, o, "state", v.state) ||
        !(v.pid_known ? yyjson_mut_obj_add_uint(doc, o, "pid", v.pid) : yyjson_mut_obj_add_null(doc, o, "pid")) ||
        !(v.version[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "version", v.version)
                                : yyjson_mut_obj_add_null(doc, o, "version")) ||
        !(v.build_id[0] != '\0' ? yyjson_mut_obj_add_strcpy(doc, o, "build_id", v.build_id)
                                 : yyjson_mut_obj_add_null(doc, o, "build_id")) ||
        !yyjson_mut_obj_add_uint(doc, o, "win_error", v.win_error) ||
        !yyjson_mut_obj_add_val(doc, o, "process_events", process_events(doc, &v.pev)) ||
        /* D14 (Phase 13): what the service found when it looked at its own token. null: not
         * known (no service answered, or it is another build) */
        !(v.token_write_restricted != 0 ? yyjson_mut_obj_add_bool(doc, o, "token_write_restricted", v.token_write_restricted == 1)
                                        : yyjson_mut_obj_add_null(doc, o, "token_write_restricted")) ||
        /* 0.14.1: asked of Windows only when nothing answered at the pipe (state absent) */
        !(v.registered != 0 ? yyjson_mut_obj_add_bool(doc, o, "registered", v.registered == 1)
                            : yyjson_mut_obj_add_null(doc, o, "registered")) ||
        !(v.windows_state != NULL ? yyjson_mut_obj_add_str(doc, o, "windows_state", v.windows_state)
                                  : yyjson_mut_obj_add_null(doc, o, "windows_state")) ||
        !yyjson_mut_obj_add_val(doc, data, "service", o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static wp_status server_info_handler(tool_call *call)
{
    yyjson_mut_doc *doc = call->doc;
    envelope env;
    yyjson_mut_val *server, *process, *protocol, *limits, *tools;
    size_t i;

    if (yyjson_obj_size(call->args) != 0) {
        return tool_fail(call, "server_info takes no arguments");
    }
    if (envelope_begin(&env, call, "server_info") != WP_OK) {
        return WP_ERR_NOMEM;
    }
    if (call->ctx != NULL && call->ctx->test_slow_ms != 0 && call->ctx->ops != NULL) {
        log_msg(call->log, LOG_WARN, "test hook: server_info sleeping %u ms", (unsigned)call->ctx->test_slow_ms);
        call->ctx->ops->sleep_ms(call->ctx->test_slow_ms);
        log_msg(call->log, LOG_WARN, "test hook: server_info awake, replying");
    }

    server = yyjson_mut_obj(doc);
    process = yyjson_mut_obj(doc);
    protocol = yyjson_mut_obj(doc);
    limits = yyjson_mut_obj(doc);
    tools = yyjson_mut_arr(doc);
    if (server == NULL || process == NULL || protocol == NULL || limits == NULL || tools == NULL) {
        return WP_ERR_NOMEM;
    }

    if (!yyjson_mut_obj_add_str(doc, server, "name", WP_SERVER_NAME) ||
        !yyjson_mut_obj_add_str(doc, server, "version", WP_SERVER_VERSION) ||
        !yyjson_mut_obj_add_str(doc, server, "build_id", wp_build_id) || /* D17 */
        !yyjson_mut_obj_add_str(doc, server, "build", WP_BUILD) ||
        !yyjson_mut_obj_add_str(doc, server, "compiler", WP_COMPILER) ||
        !yyjson_mut_obj_add_bool(doc, server, "asan", WP_ASAN) ||
        !yyjson_mut_obj_add_str(doc, server, "arch", "x64") ||

        !yyjson_mut_obj_add_uint(doc, process, "pid", platform_pid()) ||
        !yyjson_mut_obj_add_bool(doc, process, "elevated", platform_is_elevated()) ||
        !yyjson_mut_obj_add_str(doc, process, "mode", "stdio") ||
        /* 0.14.1: does this process send calls to the service at all (not with --no-service or
         * --bundle; `service`, below, is then absent), and was it started from an AI app's bundle */
        !yyjson_mut_obj_add_bool(doc, process, "uses_service", call->ctx != NULL && call->ctx->remote != NULL) ||
        !yyjson_mut_obj_add_bool(doc, process, "from_bundle", call->ctx != NULL && call->ctx->from_bundle) ||

        !yyjson_mut_obj_add_str(doc, protocol, "era", call->era) ||
        !yyjson_mut_obj_add_strcpy(doc, protocol, "version", call->protocol_version) ||
        !yyjson_mut_obj_add_val(doc, protocol, "supported_modern",
                                string_array(doc, mcp_modern_versions, mcp_modern_version_count)) ||
        !yyjson_mut_obj_add_val(doc, protocol, "supported_legacy",
                                string_array(doc, mcp_legacy_versions, mcp_legacy_version_count)) ||

        !yyjson_mut_obj_add_uint(doc, limits, "max_frame_bytes", FRAME_MAX_BYTES)) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < all_tools_count; i++) {
        if (!tool_listed(all_tools[i], call->ctx)) continue;
        if (!yyjson_mut_arr_add_str(doc, tools, all_tools[i]->name)) {
            return WP_ERR_NOMEM;
        }
    }

    if (!yyjson_mut_obj_add_val(doc, env.data, "server", server) ||
        !yyjson_mut_obj_add_val(doc, env.data, "process", process) ||
        !yyjson_mut_obj_add_val(doc, env.data, "protocol", protocol) ||
        !yyjson_mut_obj_add_val(doc, env.data, "limits", limits) ||
        !yyjson_mut_obj_add_val(doc, env.data, "tools", tools) ||
        !yyjson_mut_obj_add_val(doc, env.data, "active_tests", active_tests(doc, call->ctx)) ||
        add_service(call, env.data) != WP_OK) {
        return WP_ERR_NOMEM;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_server_info = {
    "server_info",
    "Server information",
    "Identity, build and protocol details of this winperf-mcp server. Takes no arguments "
    "and reads no telemetry; use it to check the connection works.",
    wp_schema_server_info_input,  /* docs/schemas/server_info.*.json, embedded at build time */
    wp_schema_server_info_output,
    server_info_handler,
};
