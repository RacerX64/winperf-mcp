/*
 * pd_cmdline.c - process_detail's opt-in command line (Phase 9, Issue #4; docs/TOOLS.md
 * section 3). Owner's decisions, batch 1 (build\p9-batch1.md):
 *
 *  - read with the front-end's own rights only: a call with include_command_line never
 *    reaches the service (svc_policy.c), and this file refuses to read inside the service
 *    as well, in case that rule is ever broken;
 *  - the text ends at the first NUL (core/proc_cmdline.c, pc_finish): never more than Task
 *    Manager shows; command_line_chars is the visible length;
 *  - an empty visible text is null with a reason, not "" (as startup_items' empty
 *    executable in Phase 6); the reason does not say whether a NUL caused it;
 *  - cut at PD_COMMAND_LINE_MAX characters, with the envelope's `truncated`.
 *
 * Nothing here logs: neither the text nor its length reaches the server log.
 */
#include <stdio.h>
#include <string.h>

#include "core/text.h" /* TEXT_KEEP_SPACES (Phase 12a: the command line is cleaned here) */
#include "tools/pd_parts.h"
#include "tools/proc_facts.h"

#define NT_STATUS_NOT_FOUND 0xC0000225u
#define NT_STATUS_PARTIAL_COPY 0x8000000Du

static const char *const fields[] = {"command_line", "command_line_chars"};

/* Both fields null, with one degraded[] entry (one reason) naming both. */
static wp_status both_null(tool_call *call, envelope *env, const char *reason)
{
    size_t i;
    wp_status st;
    for (i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        if (!yyjson_mut_obj_add_null(call->doc, env->data, fields[i])) {
            return WP_ERR_NOMEM;
        }
        if ((st = envelope_degraded(env, call, fields[i], reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

/* The reason for a read that did not give a visible text (measured codes: batch 1). */
static void reason_for(const proc_cmdline *c, const proc_info *pi, uint32_t pid, char *buf, size_t cap)
{
    switch (c->stage) {
    case PC_STAGE_DONE: /* only reached with an empty visible text */
        (void)snprintf(buf, cap, "%s", "empty command line: Task Manager shows none");
        break;
    case PC_STAGE_UNAVAILABLE:
        (void)snprintf(buf, cap, "%s",
                       "command lines cannot be read on this Windows (NtQueryInformationProcess not found in ntdll)");
        break;
    case PC_STAGE_OPEN: { /* the earlier open succeeded and this one did not: same wording */
        proc_info again = *pi;
        again.open_error = c->error;
        again.same_process = true;
        proc_facts_open_reason(&again, pid, buf, cap);
        break;
    }
    case PC_STAGE_NOT_SAME: {
        proc_info again = *pi;
        again.open_error = 0;
        again.same_process = false;
        proc_facts_open_reason(&again, pid, buf, cap);
        break;
    }
    case PC_STAGE_QUERY:
        if (c->error == NT_STATUS_NOT_FOUND) {
            (void)snprintf(buf, cap, "%s",
                           "no command line: a minimal process with no image file "
                           "(NtQueryInformationProcess, NTSTATUS 0xC0000225)");
        } else if (c->error == NT_STATUS_PARTIAL_COPY) {
            (void)snprintf(buf, cap, "%s",
                           "refused by Windows: an isolated process (NtQueryInformationProcess, NTSTATUS 0x8000000D)");
        } else {
            (void)snprintf(buf, cap, "NtQueryInformationProcess(ProcessCommandLineInformation) refused (NTSTATUS 0x%08X)",
                           (unsigned)c->error);
        }
        break;
    case PC_STAGE_MALFORMED:
    default:
        (void)snprintf(buf, cap, "%s", "Windows' answer was out of bounds; not read");
        break;
    }
}

wp_status pd_add_command_line(tool_call *call, envelope *env, tool_ctx *ctx, const proc_info *pi, uint32_t pid,
                              uint64_t create_100ns)
{
    proc_cmdline c;
    char reason[200];
    wp_status st;

    if (ctx->via_service) {
        /* Not reachable while svc_policy.c holds (D16); never read with the service's token. */
        return both_null(call, env, "command lines are read only with your own rights, never by the service");
    }
    if (pi->open_error != 0 || !pi->same_process) {
        /* The limited open was refused for the other fields: the same reason, one entry. */
        proc_facts_open_reason(pi, pid, reason, sizeof reason);
        return both_null(call, env, reason);
    }
    if ((st = ctx->ops->command_line(call->arena, pid, create_100ns, PC_WANT_TEXT, PD_COMMAND_LINE_MAX, &c)) != WP_OK) {
        return st;
    }
    if (c.stage != PC_STAGE_DONE || c.chars == 0u || c.text == NULL || c.text[0] == '\0') {
        reason_for(&c, pi, pid, reason, sizeof reason);
        return both_null(call, env, reason);
    }
    {
        /* Phase 12a item 2, rule P1: shown through the masks, from the text before cleaning and the
         * cut (a fake collector gives only the cleaned text: masked as it is). command_line_chars
         * still counts the text Windows returned. */
        ev_names names;
        bool cut = false;
        tool_pc_names(call, &names);
        if (!proc_facts_add_shown(call->doc, env->data, "command_line", c.text_raw != NULL ? c.text_raw : c.text,
                                  PD_COMMAND_LINE_MAX, TEXT_KEEP_SPACES, call->arena, &names, &cut)) {
            return WP_ERR_NOMEM;
        }
        if (cut || (c.text_raw != NULL ? c.text_raw_short : c.cut)) {
            env->truncated = true; /* a server cap: the request asked for the command line */
        }
    }
    return yyjson_mut_obj_add_uint(call->doc, env->data, "command_line_chars", c.chars) ? WP_OK : WP_ERR_NOMEM;
}
