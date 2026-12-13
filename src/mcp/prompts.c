/*
 * prompts.c - prompts/list and prompts/get (docs/PROTOCOL_NOTES.md section 10). One fixed
 * prompt, diagnose_slow_pc, whose text is in tools/playbook.c. Both eras: the legacy
 * result is {"prompts": [...]} / {"description", "messages"}; a modern result adds
 * resultType, and the list (which never varies) also ttlMs and cacheScope.
 * Errors, as the notes give them: an unknown prompt name or a bad argument is -32602.
 */
#include <stdio.h>
#include <string.h>

#include "core/text.h"
#include "mcp/request.h"
#include "tools/playbook.h"

#define ECHO_MAX 64u

wp_status handle_prompts_list(mcp_request *r)
{
    yyjson_mut_doc *doc = r->doc;
    yyjson_mut_val *result, *prompts, *prompt, *args, *arg;

    if (json_get(r->params, "cursor") != NULL) {
        return req_error(r, RPC_INVALID_PARAMS, "Invalid cursor", NULL); /* one page only */
    }
    result = req_new_result(r);
    prompts = yyjson_mut_arr(doc);
    prompt = yyjson_mut_obj(doc);
    args = yyjson_mut_arr(doc);
    arg = yyjson_mut_obj(doc);
    if (result == NULL || prompts == NULL || prompt == NULL || args == NULL || arg == NULL ||
        !yyjson_mut_obj_add_str(doc, arg, "name", PLAYBOOK_SYMPTOM_ARG) ||
        !yyjson_mut_obj_add_str(doc, arg, "description", PLAYBOOK_SYMPTOM_DESCRIPTION) ||
        !yyjson_mut_obj_add_bool(doc, arg, "required", false) || !yyjson_mut_arr_append(args, arg) ||
        !yyjson_mut_obj_add_str(doc, prompt, "name", PLAYBOOK_PROMPT_NAME) ||
        !yyjson_mut_obj_add_str(doc, prompt, "title", PLAYBOOK_PROMPT_TITLE) ||
        !yyjson_mut_obj_add_str(doc, prompt, "description", PLAYBOOK_PROMPT_DESCRIPTION) ||
        !yyjson_mut_obj_add_val(doc, prompt, "arguments", args) || !yyjson_mut_arr_append(prompts, prompt) ||
        !yyjson_mut_obj_add_val(doc, result, "prompts", prompts) || !req_add_modern_trailer(r, result, true)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}

/* params.arguments: absent, or an object whose only key is "symptom", a string. On success
 * *symptom is NULL (none given) or points at the string, with its length (a JSON string
 * may contain a zero byte, so the length is the truth). */
static const char *check_arguments(yyjson_val *args, const char **symptom, size_t *len)
{
    yyjson_val *key, *val;
    yyjson_obj_iter it;

    *symptom = NULL;
    *len = 0;
    if (args == NULL) {
        return NULL;
    }
    if (!yyjson_is_obj(args)) {
        return "prompts/get: params.arguments must be an object";
    }
    yyjson_obj_iter_init(args, &it);
    while ((key = yyjson_obj_iter_next(&it)) != NULL) {
        val = yyjson_obj_iter_get_val(key);
        if (yyjson_get_len(key) != sizeof PLAYBOOK_SYMPTOM_ARG - 1u ||
            memcmp(yyjson_get_str(key), PLAYBOOK_SYMPTOM_ARG, sizeof PLAYBOOK_SYMPTOM_ARG - 1u) != 0) {
            return "prompts/get: unknown argument (the only one is symptom)";
        }
        if (!yyjson_is_str(val)) {
            return "prompts/get: argument symptom must be a string";
        }
        *symptom = yyjson_get_str(val);
        *len = yyjson_get_len(val);
    }
    return NULL;
}

wp_status handle_prompts_get(mcp_request *r)
{
    yyjson_mut_doc *doc = r->doc;
    yyjson_val *name = json_get(r->params, "name");
    const char *symptom = NULL, *problem;
    size_t symptom_len = 0;
    yyjson_mut_val *result, *messages, *message, *content;
    char *text;

    if (!yyjson_is_str(name)) {
        return req_error(r, RPC_INVALID_PARAMS, "prompts/get: params.name must be a string", NULL);
    }
    if (yyjson_get_len(name) != sizeof PLAYBOOK_PROMPT_NAME - 1u ||
        memcmp(yyjson_get_str(name), PLAYBOOK_PROMPT_NAME, sizeof PLAYBOOK_PROMPT_NAME - 1u) != 0) {
        char echo[ECHO_MAX + 1];
        char msg[ECHO_MAX + 32];
        (void)text_sanitize(echo, sizeof echo, yyjson_get_str(name), yyjson_get_len(name), ECHO_MAX);
        (void)snprintf(msg, sizeof msg, "Unknown prompt: %s", echo);
        return req_error(r, RPC_INVALID_PARAMS, msg, NULL);
    }
    if ((problem = check_arguments(json_get(r->params, "arguments"), &symptom, &symptom_len)) != NULL) {
        return req_error(r, RPC_INVALID_PARAMS, problem, NULL);
    }
    text = arena_alloc(r->arena, PLAYBOOK_MESSAGE_MAX);
    if (text == NULL) {
        return WP_ERR_NOMEM;
    }
    if (!playbook_message(text, PLAYBOOK_MESSAGE_MAX, symptom, symptom_len)) {
        return WP_ERR_INTERNAL;
    }
    result = req_new_result(r);
    messages = yyjson_mut_arr(doc);
    message = yyjson_mut_obj(doc);
    content = yyjson_mut_obj(doc);
    if (result == NULL || messages == NULL || message == NULL || content == NULL ||
        !yyjson_mut_obj_add_str(doc, content, "type", "text") ||
        !yyjson_mut_obj_add_strcpy(doc, content, "text", text) ||
        !yyjson_mut_obj_add_str(doc, message, "role", "user") ||
        !yyjson_mut_obj_add_val(doc, message, "content", content) || !yyjson_mut_arr_append(messages, message) ||
        !yyjson_mut_obj_add_str(doc, result, "description", PLAYBOOK_PROMPT_DESCRIPTION) ||
        !yyjson_mut_obj_add_val(doc, result, "messages", messages) || !req_add_modern_trailer(r, result, false)) {
        return WP_ERR_NOMEM;
    }
    return req_result(r, result);
}
