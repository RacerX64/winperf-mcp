/*
 * server.c - validate each incoming message and route it (PROTOCOL_NOTES.md sections 3, 7).
 */
#include "mcp/server.h"

#include <string.h>

#include "core/text.h"
#include "mcp/request.h"
#include "mcp/versions.h"
#include "tools/args.h" /* args_echo, args_log_names (Phase 12a item 5) */
#include "version.h"

#define META_VERSION_KEY "io.modelcontextprotocol/protocolVersion"
#define META_CAPS_KEY "io.modelcontextprotocol/clientCapabilities"
#define META_CLIENT_KEY "io.modelcontextprotocol/clientInfo"
#define META_SERVER_KEY "io.modelcontextprotocol/serverInfo"

/* How many bytes of a client-supplied string we echo back in an error or a log line. */
#define ECHO_MAX 64u

#define MODERN_TTL_MS 3600000u

void mcp_server_init(mcp_server *s, wp_log *log, rpc_out out)
{
    memset(s, 0, sizeof *s);
    s->log = log;
    s->out = out;
    s->arena_cap = MCP_REQUEST_ARENA_CAP;
}

/* ---- reply helpers ------------------------------------------------------------------ */

wp_status req_result(mcp_request *r, yyjson_mut_val *result)
{
    return rpc_send_result(&r->server->out, r->arena, r->doc, r->id, result);
}

wp_status req_error(mcp_request *r, int code, const char *message, yyjson_mut_val *data)
{
    r->server->errors_sent++;
    log_msg(r->server->log, LOG_INFO, "error reply code=%d method=%s: %s", code,
            r->method != NULL ? r->method : "-", message);
    return rpc_send_error(&r->server->out, r->arena, r->doc, r->id, code, message, data);
}

yyjson_mut_val *req_server_info(mcp_request *r)
{
    yyjson_mut_val *info = yyjson_mut_obj(r->doc);
    if (info == NULL ||
        !yyjson_mut_obj_add_str(r->doc, info, "name", WP_SERVER_NAME) ||
        !yyjson_mut_obj_add_str(r->doc, info, "title", WP_SERVER_TITLE) ||
        !yyjson_mut_obj_add_str(r->doc, info, "version", WP_SERVER_VERSION)) {
        return NULL;
    }
    return info;
}

yyjson_mut_val *req_new_result(mcp_request *r)
{
    yyjson_mut_val *result = yyjson_mut_obj(r->doc);
    if (result == NULL) {
        return NULL;
    }
    if (r->modern && !yyjson_mut_obj_add_str(r->doc, result, "resultType", "complete")) {
        return NULL;
    }
    return result;
}

bool req_add_modern_trailer(mcp_request *r, yyjson_mut_val *result, bool cacheable)
{
    yyjson_mut_val *meta;
    if (!r->modern) {
        return true;
    }
    if (cacheable &&
        (!yyjson_mut_obj_add_uint(r->doc, result, "ttlMs", MODERN_TTL_MS) ||
         !yyjson_mut_obj_add_str(r->doc, result, "cacheScope", "public"))) {
        return false;
    }
    meta = yyjson_mut_obj(r->doc);
    return meta != NULL &&
           yyjson_mut_obj_add_val(r->doc, meta, META_SERVER_KEY, req_server_info(r)) &&
           yyjson_mut_obj_add_val(r->doc, result, "_meta", meta);
}

/* ---- validation --------------------------------------------------------------------- */

static bool is_valid_id(yyjson_val *id)
{
    /* MCP: ids are strings or integers, never null. yyjson_is_int is true for both
     * signed and unsigned integers; 1.5 or 1e3 are "real" and rejected. */
    return id != NULL && (yyjson_is_str(id) || yyjson_is_int(id));
}

/*
 * Check the modern _meta block. Returns true if the request may proceed; otherwise an
 * error reply has been sent (its status is stored in *st).
 *
 * Order matters (PROTOCOL_NOTES.md section 5.1): the version is checked first, so a
 * client speaking a version we do not serve always gets -32022 and can fall back, even
 * if the rest of its _meta follows a different revision's rules. Only a request in a
 * version we serve is then held to that version's other required fields (-32602).
 */
static bool check_modern_meta(mcp_request *r, yyjson_val *meta, wp_status *st)
{
    yyjson_val *version = json_get(meta, META_VERSION_KEY);
    yyjson_val *caps = json_get(meta, META_CAPS_KEY);
    yyjson_val *client = json_get(meta, META_CLIENT_KEY);
    char echo[ECHO_MAX + 1];

    if (!yyjson_is_str(version)) {
        /* Not a version string at all: malformed rather than unsupported. */
        *st = req_error(r, RPC_INVALID_PARAMS, "_meta " META_VERSION_KEY " must be a string", NULL);
        return false;
    }
    if (!mcp_is_modern_version(yyjson_get_str(version), yyjson_get_len(version))) {
        yyjson_mut_val *data = yyjson_mut_obj(r->doc);
        yyjson_mut_val *supported = yyjson_mut_arr(r->doc);
        size_t i;
        (void)text_sanitize(echo, sizeof echo, yyjson_get_str(version), yyjson_get_len(version), ECHO_MAX);
        if (data == NULL || supported == NULL) {
            *st = WP_ERR_NOMEM;
            return false;
        }
        for (i = 0; i < mcp_modern_version_count; i++) {
            if (!yyjson_mut_arr_add_str(r->doc, supported, mcp_modern_versions[i])) {
                *st = WP_ERR_NOMEM;
                return false;
            }
        }
        if (!yyjson_mut_obj_add_val(r->doc, data, "supported", supported) ||
            !yyjson_mut_obj_add_strcpy(r->doc, data, "requested", echo)) {
            *st = WP_ERR_NOMEM;
            return false;
        }
        *st = req_error(r, MCP_UNSUPPORTED_PROTOCOL_VERSION, "Unsupported protocol version", data);
        return false;
    }
    if (!yyjson_is_obj(caps)) {
        *st = req_error(r, RPC_INVALID_PARAMS, "_meta " META_CAPS_KEY " is required and must be an object", NULL);
        return false;
    }
    r->version = MCP_MODERN_LATEST;

    if (r->server->log->level >= LOG_DEBUG && yyjson_is_obj(client)) {
        yyjson_val *name = json_get(client, "name");
        yyjson_val *ver = json_get(client, "version");
        char n[ECHO_MAX + 1] = "?";
        char v[ECHO_MAX + 1] = "?";
        ev_names names; /* Phase 12a item 5 (L3): the client's own text, masked as inputs are */
        args_log_names(r->server->tools, &names);
        if (yyjson_is_str(name)) {
            args_echo(n, sizeof n, yyjson_get_str(name), yyjson_get_len(name), ECHO_MAX, &names);
        }
        if (yyjson_is_str(ver)) {
            args_echo(v, sizeof v, yyjson_get_str(ver), yyjson_get_len(ver), ECHO_MAX, &names);
        }
        log_msg(r->server->log, LOG_DEBUG, "modern client %s %s", n, v);
    }
    return true;
}

/* ---- routing ------------------------------------------------------------------------ */

/*
 * True if the request's method is exactly `name`.
 *
 * Why not strcmp: a JSON string may contain the escape \u0000, a zero byte. C strings end
 * at the first zero byte, so strcmp would see "tools/list\u0000junk" as "tools/list" and
 * route a method that does not exist. Comparing the stored length first, then the bytes
 * with memcmp, matches only the exact name.
 */
static bool method_is(const mcp_request *r, const char *name)
{
    size_t n = strlen(name); /* safe: `name` is a literal in our own code */
    return r->method_len == n && memcmp(r->method, name, n) == 0;
}

static wp_status route(mcp_request *r, bool has_meta_version)
{
    char echo[ECHO_MAX + 1];
    char message[ECHO_MAX + 64];

    if (method_is(r, "initialize") && !has_meta_version) {
        return handle_initialize(r);
    }
    if (method_is(r, "ping") && !has_meta_version) {
        return handle_ping(r);
    }
    if (method_is(r, "server/discover")) {
        if (!has_meta_version) {
            return req_error(r, RPC_INVALID_PARAMS,
                             "server/discover requires _meta " META_VERSION_KEY, NULL);
        }
        return handle_discover(r);
    }
    if (method_is(r, "tools/list") || method_is(r, "tools/call") || method_is(r, "prompts/list") ||
        method_is(r, "prompts/get")) {
        if (!has_meta_version && !r->server->legacy_initialized) {
            return req_error(r, RPC_INVALID_PARAMS,
                             "missing _meta " META_VERSION_KEY " (or send initialize first)", NULL);
        }
        if (method_is(r, "tools/list")) return handle_tools_list(r);
        if (method_is(r, "tools/call")) return handle_tools_call(r);
        return method_is(r, "prompts/list") ? handle_prompts_list(r) : handle_prompts_get(r);
    }

    /* text_sanitize turns any zero byte into '?', so the echo shows the whole name. */
    (void)text_sanitize(echo, sizeof echo, r->method, r->method_len, ECHO_MAX);
    (void)snprintf(message, sizeof message, "Method not found: %s", echo);
    return req_error(r, RPC_METHOD_NOT_FOUND, message, NULL);
}

static wp_status handle_parsed(mcp_server *s, mcp_request *r, yyjson_val *root)
{
    yyjson_val *id = json_get(root, "id");
    yyjson_val *method = json_get(root, "method");
    yyjson_val *params = json_get(root, "params");
    yyjson_val *meta;
    bool is_notification = (id == NULL);
    bool has_meta_version;
    wp_status st = WP_OK;

    if (!yyjson_is_obj(root)) {
        return req_error(r, RPC_INVALID_REQUEST,
                         yyjson_is_arr(root) ? "batches are not supported" : "message must be a JSON object",
                         NULL);
    }
    if (id != NULL && !is_valid_id(id)) {
        return req_error(r, RPC_INVALID_REQUEST, "id must be a string or an integer", NULL);
    }
    r->id = id; /* from here on, errors echo the id */

    if (!json_str_is(json_get(root, "jsonrpc"), "2.0")) {
        if (is_notification && yyjson_is_str(method)) {
            return WP_OK; /* never reply to a notification, even a malformed one */
        }
        return req_error(r, RPC_INVALID_REQUEST, "jsonrpc must be \"2.0\"", NULL);
    }
    if (method == NULL) {
        if (json_get(root, "result") != NULL || json_get(root, "error") != NULL) {
            /* A response object. We never send requests, so there is nothing to match it
             * with; the spec forbids replying to responses. */
            log_msg(s->log, LOG_WARN, "ignoring unexpected JSON-RPC response from client");
            return WP_OK;
        }
        return req_error(r, RPC_INVALID_REQUEST, "method is required", NULL);
    }
    if (!yyjson_is_str(method)) {
        return req_error(r, RPC_INVALID_REQUEST, "method must be a string", NULL);
    }
    r->method = yyjson_get_str(method);
    r->method_len = yyjson_get_len(method);

    if (is_notification) {
        if (method_is(r, "notifications/initialized")) {
            s->legacy_ready = true;
            log_msg(s->log, LOG_DEBUG, "legacy client sent notifications/initialized");
        } else {
            log_msg(s->log, LOG_DEBUG, "ignoring notification %s", r->method);
        }
        return WP_OK;
    }

    if (params != NULL && !yyjson_is_obj(params)) {
        return req_error(r, RPC_INVALID_PARAMS, "params must be an object", NULL);
    }
    r->params = params;

    meta = json_get(params, "_meta");
    has_meta_version = json_get(meta, META_VERSION_KEY) != NULL;
    r->modern = has_meta_version;
    r->version = s->legacy_initialized ? s->legacy_version : "";

    if (has_meta_version && !check_modern_meta(r, meta, &st)) {
        return st;
    }
    log_msg(s->log, LOG_DEBUG, "request method=%s era=%s", r->method, r->modern ? "modern" : "legacy");
    return route(r, has_meta_version);
}

/* If building a reply ran out of memory, send a minimal error from a fresh, small arena. */
static wp_status send_internal_error(mcp_server *s, yyjson_val *id, const char *why)
{
    arena a;
    yyjson_alc alc;
    yyjson_mut_doc *doc;
    wp_status st;

    arena_init(&a, 64u * 1024u);
    alc = json_arena_allocator(&a);
    doc = yyjson_mut_doc_new(&alc);
    st = doc != NULL ? rpc_send_error(&s->out, &a, doc, id, RPC_INTERNAL_ERROR, why, NULL) : WP_ERR_NOMEM;
    arena_free(&a);
    s->errors_sent++;
    log_msg(s->log, LOG_ERROR, "internal error reply: %s", why);
    return st == WP_ERR_NOMEM ? WP_OK : st; /* give up quietly if even that fails */
}

wp_status mcp_handle_message(mcp_server *s, const char *line, size_t len)
{
    arena a;
    yyjson_alc alc;
    yyjson_read_err err;
    yyjson_doc *parsed;
    mcp_request r;
    wp_status st;

    s->messages++;
    arena_init(&a, s->arena_cap);
    alc = json_arena_allocator(&a);

    memset(&r, 0, sizeof r);
    r.server = s;
    r.arena = &a;
    r.doc = yyjson_mut_doc_new(&alc);
    if (r.doc == NULL) {
        arena_free(&a);
        return send_internal_error(s, NULL, "out of memory");
    }

    /* Without the YYJSON_READ_INSITU flag yyjson never writes to the input, so passing
     * our const line as non-const is safe. Invalid UTF-8 is a parse error. */
    parsed = yyjson_read_opts((char *)line, len, YYJSON_READ_NOFLAG, &alc, &err);
    if (parsed == NULL && err.code == YYJSON_READ_ERROR_MEMORY_ALLOCATION) {
        st = WP_ERR_NOMEM;
    } else if (parsed == NULL) {
        char message[128];
        (void)snprintf(message, sizeof message, "Parse error at byte %zu: %s", err.pos, err.msg);
        st = req_error(&r, RPC_PARSE_ERROR, message, NULL);
    } else {
        st = handle_parsed(s, &r, yyjson_doc_get_root(parsed));
    }

    /* Any failure that is ours (not the client's, and not a dead stdout) still gets a
     * reply. `r.id` points into the arena, which is not freed until after this. */
    if (st == WP_ERR_NOMEM) {
        st = send_internal_error(s, r.id, "out of memory");
    } else if (st != WP_OK && st != WP_ERR_IO) {
        st = send_internal_error(s, r.id, wp_status_name(st));
    }
    arena_free(&a);
    return st;
}

wp_status mcp_handle_oversized(mcp_server *s)
{
    char message[96];
    arena a;
    yyjson_alc alc;
    mcp_request r;
    wp_status st;

    s->messages++;
    arena_init(&a, 64u * 1024u);
    alc = json_arena_allocator(&a);
    memset(&r, 0, sizeof r);
    r.server = s;
    r.arena = &a;
    r.doc = yyjson_mut_doc_new(&alc);
    (void)snprintf(message, sizeof message, "message exceeds %u bytes and was discarded", FRAME_MAX_BYTES);
    st = r.doc != NULL ? req_error(&r, RPC_INVALID_REQUEST, message, NULL) : WP_OK;
    arena_free(&a);
    return st;
}

wp_status mcp_run(mcp_server *s, framer *f)
{
    for (;;) {
        const char *line = NULL;
        size_t len = 0;
        wp_status st = WP_OK;

        switch (framer_next(f, &line, &len)) {
        case FRAME_LINE:
            st = mcp_handle_message(s, line, len);
            if (st == WP_OK && s->log->level >= LOG_DEBUG) {
                /* Our reply is written. Anything already here was sent before the client
                 * could have read it: requests in parallel (or pipelined). */
                size_t buffered = framer_buffered(f);
                size_t piped = s->input_pending != NULL ? s->input_pending() : 0u;
                if (buffered + piped > 0) {
                    log_msg(s->log, LOG_DEBUG, "input already waiting after this message: %zu bytes buffered, %zu in the pipe",
                            buffered, piped);
                }
            }
            break;
        case FRAME_TOO_LONG:
            st = mcp_handle_oversized(s);
            break;
        case FRAME_EOF:
            return WP_OK;
        case FRAME_IO_ERROR:
            return WP_ERR_IO;
        }
        if (st != WP_OK) {
            return st;
        }
    }
}
