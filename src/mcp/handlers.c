/*
 * handlers.c - one function per MCP method. Shapes are in docs/PROTOCOL_NOTES.md.
 */
#include <stdio.h>
#include <string.h>

#include "core/text.h"
#include "mcp/request.h"
#include "mcp/versions.h"
#include "tools/playbook.h"
#include "tools/args.h"
#include "tools/tool.h"
#include "version.h"

#define ECHO_MAX 64u

/* ---- legacy: initialize, ping ------------------------------------------------------- */

wp_status handle_initialize(mcp_request *r)
{
    mcp_server *s = r->server;
    yyjson_val *requested = json_get(r->params, "protocolVersion");
    yyjson_val *client = json_get(r->params, "clientInfo");
    const char *chosen = MCP_LEGACY_LATEST;
    yyjson_mut_val *result, *caps, *tools_cap, *prompts_cap;
    size_t i;

    if (!yyjson_is_str(requested)) {
        return req_error(r, RPC_INVALID_PARAMS, "initialize: params.protocolVersion must be a string", NULL);
    }
    /* Answer with the client's version if we support it, else our latest (the client then
     * decides whether it can continue). */
    for (i = 0; i < mcp_legacy_version_count; i++) {
        if (yyjson_equals_str(requested, mcp_legacy_versions[i])) {
            chosen = mcp_legacy_versions[i];
            break;
        }
    }
    s->legacy_initialized = true;
    (void)text_sanitize(s->legacy_version, sizeof s->legacy_version, chosen, strlen(chosen),
                        sizeof s->legacy_version - 1u);
    r->version = s->legacy_version;

    {
        char req_echo[ECHO_MAX + 1];
        char name[ECHO_MAX + 1] = "?";
        char ver[ECHO_MAX + 1] = "?";
        yyjson_val *n = json_get(client, "name");
        yyjson_val *v = json_get(client, "version");
        (void)text_sanitize(req_echo, sizeof req_echo, yyjson_get_str(requested),
                            yyjson_get_len(requested), ECHO_MAX);
        ev_names names; /* Phase 12a item 5 (L3): the client's own text, masked as inputs are */
        args_log_names(s->tools, &names);
        if (yyjson_is_str(n)) {
            args_echo(name, sizeof name, yyjson_get_str(n), yyjson_get_len(n), ECHO_MAX, &names);
        }
        if (yyjson_is_str(v)) {
            args_echo(ver, sizeof ver, yyjson_get_str(v), yyjson_get_len(v), ECHO_MAX, &names);
        }
        log_msg(s->log, LOG_INFO, "legacy initialize from %s %s: requested %s, answered %s",
                name, ver, req_echo, chosen);
    }

    result = yyjson_mut_obj(r->doc);
    caps = yyjson_mut_obj(r->doc);
    tools_cap = yyjson_mut_obj(r->doc);
    prompts_cap = yyjson_mut_obj(r->doc); /* {}: a fixed list, no listChanged (PROTOCOL_NOTES 10) */
    if (result == NULL || caps == NULL || tools_cap == NULL || prompts_cap == NULL ||
        !yyjson_mut_obj_add_val(r->doc, caps, "tools", tools_cap) ||
        !yyjson_mut_obj_add_val(r->doc, caps, "prompts", prompts_cap) ||
        !yyjson_mut_obj_add_str(r->doc, result, "protocolVersion", chosen) ||
        !yyjson_mut_obj_add_val(r->doc, result, "capabilities", caps) ||
        !yyjson_mut_obj_add_val(r->doc, result, "serverInfo", req_server_info(r)) ||
        !yyjson_mut_obj_add_str(r->doc, result, "instructions", wp_server_instructions)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}

wp_status handle_ping(mcp_request *r)
{
    yyjson_mut_val *result = yyjson_mut_obj(r->doc);
    if (result == NULL) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}

/* ---- modern: server/discover -------------------------------------------------------- */

wp_status handle_discover(mcp_request *r)
{
    yyjson_mut_val *result = req_new_result(r);
    yyjson_mut_val *versions = yyjson_mut_arr(r->doc);
    yyjson_mut_val *caps = yyjson_mut_obj(r->doc);
    yyjson_mut_val *tools_cap = yyjson_mut_obj(r->doc);
    yyjson_mut_val *prompts_cap = yyjson_mut_obj(r->doc);
    size_t i;

    if (result == NULL || versions == NULL || caps == NULL || tools_cap == NULL || prompts_cap == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < mcp_modern_version_count; i++) {
        if (!yyjson_mut_arr_add_str(r->doc, versions, mcp_modern_versions[i])) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(r->doc, caps, "tools", tools_cap) ||
        !yyjson_mut_obj_add_val(r->doc, caps, "prompts", prompts_cap) ||
        !yyjson_mut_obj_add_val(r->doc, result, "supportedVersions", versions) ||
        !yyjson_mut_obj_add_val(r->doc, result, "capabilities", caps) ||
        !yyjson_mut_obj_add_str(r->doc, result, "instructions", wp_server_instructions) ||
        !req_add_modern_trailer(r, result, true)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}

/* ---- tools/list --------------------------------------------------------------------- */

static yyjson_mut_val *tool_annotations(yyjson_mut_doc *doc)
{
    yyjson_mut_val *a = yyjson_mut_obj(doc);
    if (a == NULL ||
        !yyjson_mut_obj_add_bool(doc, a, "readOnlyHint", true) ||
        !yyjson_mut_obj_add_bool(doc, a, "destructiveHint", false) ||
        !yyjson_mut_obj_add_bool(doc, a, "idempotentHint", true) ||
        !yyjson_mut_obj_add_bool(doc, a, "openWorldHint", false)) {
        return NULL;
    }
    return a;
}

static yyjson_mut_val *tool_to_json(mcp_request *r, const tool_def *t)
{
    yyjson_mut_doc *doc = r->doc;
    yyjson_mut_val *obj = yyjson_mut_obj(doc);
    yyjson_mut_val *input = json_mut_from_literal(doc, r->arena, t->input_schema_json);

    if (obj == NULL || input == NULL ||
        !yyjson_mut_obj_add_str(doc, obj, "name", t->name) ||
        !yyjson_mut_obj_add_str(doc, obj, "title", t->title) ||
        !yyjson_mut_obj_add_str(doc, obj, "description", t->description) ||
        !yyjson_mut_obj_add_val(doc, obj, "inputSchema", input)) {
        return NULL;
    }
    if (t->output_schema_json != NULL) {
        yyjson_mut_val *output = json_mut_from_literal(doc, r->arena, t->output_schema_json);
        if (output == NULL || !yyjson_mut_obj_add_val(doc, obj, "outputSchema", output)) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_val(doc, obj, "annotations", tool_annotations(doc))) {
        return NULL;
    }
    return obj;
}

wp_status handle_tools_list(mcp_request *r)
{
    yyjson_mut_val *result;
    yyjson_mut_val *tools;
    size_t i;

    if (json_get(r->params, "cursor") != NULL) {
        /* Everything fits on one page, so we never hand out a cursor. */
        return req_error(r, RPC_INVALID_PARAMS, "Invalid cursor", NULL);
    }
    result = req_new_result(r);
    tools = yyjson_mut_arr(r->doc);
    if (result == NULL || tools == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < all_tools_count; i++) {
        if (!tool_listed(all_tools[i], r->server->tools)) continue; /* a gated tool that is off */
        if (!yyjson_mut_arr_append(tools, tool_to_json(r, all_tools[i]))) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(r->doc, result, "tools", tools) ||
        !req_add_modern_trailer(r, result, true)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}

/* ---- tools/call --------------------------------------------------------------------- */

/* The arguments in the "tools/call" log line: args_describe (tools/args.h). */

static yyjson_mut_val *text_content(yyjson_mut_doc *doc, const char *text, size_t len)
{
    yyjson_mut_val *content = yyjson_mut_arr(doc);
    yyjson_mut_val *item = yyjson_mut_obj(doc);
    if (content == NULL || item == NULL ||
        !yyjson_mut_obj_add_str(doc, item, "type", "text") ||
        !yyjson_mut_obj_add_strncpy(doc, item, "text", text, len) ||
        !yyjson_mut_arr_append(content, item)) {
        return NULL;
    }
    return content;
}

wp_status handle_tools_call(mcp_request *r)
{
    yyjson_val *name = json_get(r->params, "name");
    yyjson_val *args = json_get(r->params, "arguments");
    const tool_def *tool;
    tool_call call;
    yyjson_mut_val *result;
    yyjson_mut_val *content;
    wp_status st;

    if (!yyjson_is_str(name)) {
        return req_error(r, RPC_INVALID_PARAMS, "tools/call: params.name must be a string", NULL);
    }
    /* A gated tool that is off answers exactly as an unknown name does (Phase 11, F4). */
    tool = tool_find_listed(yyjson_get_str(name), yyjson_get_len(name), r->server->tools);
    if (tool == NULL) {
        char echo[ECHO_MAX + 1];
        char message[ECHO_MAX + 32];
        (void)text_sanitize(echo, sizeof echo, yyjson_get_str(name), yyjson_get_len(name), ECHO_MAX);
        (void)snprintf(message, sizeof message, "Unknown tool: %s", echo);
        return req_error(r, RPC_INVALID_PARAMS, message, NULL);
    }
    if (args != NULL && !yyjson_is_obj(args)) {
        return req_error(r, RPC_INVALID_PARAMS, "tools/call: params.arguments must be an object", NULL);
    }
    if (args == NULL) {
        /* Give the handler an empty object rather than NULL. */
        static const char empty[] = "{}";
        yyjson_alc alc = json_arena_allocator(r->arena);
        yyjson_doc *d = yyjson_read_opts((char *)empty, sizeof empty - 1u, YYJSON_READ_NOFLAG, &alc, NULL);
        if (d == NULL) {
            return WP_ERR_NOMEM;
        }
        args = yyjson_doc_get_root(d);
    }

    memset(&call, 0, sizeof call);
    call.arena = r->arena;
    call.doc = r->doc;
    call.args = args;
    call.log = r->server->log;
    call.era = r->modern ? "modern" : "legacy";
    call.protocol_version = r->version;
    call.ctx = r->server->tools;

    {
        char described[384];
        ev_names names; /* Phase 12a item 5 (L2): inputs masked in the log line */
        args_log_names(r->server->tools, &names);
        args_describe(args, described, sizeof described, &names);
        log_msg(r->server->log, LOG_INFO, "tools/call %s%s", tool->name, described);
        if (r->server->log->level >= LOG_DEBUG) {
            /* 0.14.1: at --log-level debug the items of a list or an object are written too,
             * masked the same way (args_full.c). No line when the call has neither. */
            char full[768];
            args_describe_lists(args, full, sizeof full, &names);
            if (full[0] != '\0') {
                log_msg(r->server->log, LOG_DEBUG, "call arguments of %s:%s", tool->name, full);
            }
        }
    }
    st = tool_run(tool, &call); /* through the service, or in-process (tools/tool.h) */
    if (st != WP_OK) {
        return st; /* server fault: becomes -32603 in mcp_handle_message */
    }

    result = req_new_result(r);
    if (result == NULL) {
        return WP_ERR_NOMEM;
    }
    if (call.is_error || call.structured == NULL) {
        const char *text = call.is_error ? call.error_text : "tool produced no result";
        content = text_content(r->doc, text, strlen(text));
        if (content == NULL ||
            !yyjson_mut_obj_add_val(r->doc, result, "content", content) ||
            !yyjson_mut_obj_add_bool(r->doc, result, "isError", true)) {
            return WP_ERR_NOMEM;
        }
    } else {
        /* The spec asks for the structured result to be repeated as serialised JSON text,
         * for clients that only read `content`. */
        yyjson_alc alc = json_arena_allocator(r->arena);
        size_t len = 0;
        char *json = yyjson_mut_val_write_opts(call.structured, YYJSON_WRITE_NOFLAG, &alc, &len, NULL);
        if (json == NULL) {
            return WP_ERR_NOMEM;
        }
        content = text_content(r->doc, json, len);
        if (content == NULL ||
            !yyjson_mut_obj_add_val(r->doc, result, "content", content) ||
            !yyjson_mut_obj_add_val(r->doc, result, "structuredContent", call.structured) ||
            !yyjson_mut_obj_add_bool(r->doc, result, "isError", false)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!req_add_modern_trailer(r, result, false)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}
