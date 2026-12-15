/*
 * svc_proxy.c - where a front-end call runs, and the fallback (svc_proxy.h).
 * Tests: tests/test_svc_proxy.c (fake pipe, fake collectors).
 */
#include "svc/svc_proxy.h"

#include <stdio.h>
#include <string.h>

#include "tools/service_words.h" /* the installer's label that the messages below quote */

_Static_assert(TOOL_SERVICE_TOKEN_CHARS == PIPE_TOKEN_MAX + 1u, "tool_service_view holds a pipe token");

const char *const proxy_scm_names[PROXY_SCM_COUNT] = {
    NULL, NULL, NULL, "stopped", "start_pending", "running", "stop_pending", "paused",
};

/* 0.14.1: ask the service manager, once, after the pipe did not answer. Not known when the
 * front-end has no way to ask (tests, or an ops table without the function). */
static proxy_scm ask_registered(const svc_proxy *p)
{
    proxy_scm r = p->ops->registered != NULL ? p->ops->registered(p->ops->ctx) : PROXY_SCM_UNKNOWN;
    return r < PROXY_SCM_COUNT ? r : PROXY_SCM_UNKNOWN;
}

void svc_proxy_init(svc_proxy *p, const proxy_ops *ops, wp_log *log)
{
    memset(p, 0, sizeof *p);
    p->ops = ops;
    p->log = log;
    p->remote.ctx = p;
    p->remote.run = svc_proxy_run;
    p->remote.status = svc_proxy_status;
}

uint32_t svc_proxy_timeout_ms(yyjson_val *args)
{
    yyjson_val *w = args != NULL ? yyjson_obj_get(args, "window_seconds") : NULL;
    double s = PROXY_DEFAULT_WINDOW_S;
    if (yyjson_is_num(w)) {
        s = yyjson_get_num(w);
        if (!(s >= 0.0)) s = PROXY_DEFAULT_WINDOW_S; /* NaN cannot come from JSON, but be safe */
        if (s > PROXY_MAX_WINDOW_S) s = PROXY_MAX_WINDOW_S;
    }
    return ((uint32_t)s + PROXY_SLACK_SECONDS + 1u) * 1000u; /* +1: a fraction rounds up */
}

#define AGAIN "; measured again in this process, with its own rights"

const char *svc_proxy_failure_reason(pipe_error call_result, const pipe_reply *reply)
{
    if (call_result == PIPE_ERR_TOO_LARGE) {
        return "the service's result was over the pipe's 1 MiB cap" AGAIN;
    }
    if (call_result != PIPE_OK) {
        return "the service stopped or did not answer during the call" AGAIN;
    }
    if (reply->type != PIPE_REPLY_ERROR) {
        return "the service's reply did not match the call" AGAIN;
    }
    switch (reply->code) {
    case PIPE_ERR_BUSY:
    case PIPE_ERR_UNKNOWN_TOOL:
    case PIPE_ERR_VERSION:
    case PIPE_ERR_BAD_FRAME:
        return NULL; /* refused before it started: run here, as if absent */
    case PIPE_ERR_STOPPING:
        return "the service stopped during the call" AGAIN;
    case PIPE_ERR_ABORTED_SLEEP:
        return "the PC went to sleep during the service's measuring window" AGAIN;
    case PIPE_ERR_TOO_LARGE:
        return "the service's result was over the pipe's 1 MiB cap" AGAIN;
    default:
        return "the service failed during the call (internal error)" AGAIN;
    }
}

/* One log line per change of state, so a missing service does not log on every call. */
static void note_state(svc_proxy *p, const proxy_link *l)
{
    if (p->logged && p->last_state == l->state) return;
    p->logged = true;
    p->last_state = l->state;
    if (l->state == SVC_STATE_RUNNING) {
        log_msg(p->log, LOG_INFO, "service: running (pid %u); calls go through it", (unsigned)l->pid);
    } else if (l->state == SVC_STATE_ABSENT) {
        log_msg(p->log, LOG_INFO, "service: absent; calls run in this process");
    } else if (l->state == SVC_STATE_VERSION_MISMATCH) {
        log_msg(p->log, LOG_WARN, "service: version mismatch (service %s %s); calls run in this process",
                l->identity_read ? l->version : "?", l->identity_read ? l->build_id : "?");
    } else {
        log_msg(p->log, LOG_WARN, "service: %s (Windows error %u); calls run in this process",
                svc_state_names[l->state], (unsigned)l->win_error);
    }
}

static svc_state link_open(svc_proxy *p, arena *a, proxy_link *l)
{
    svc_state st;
    memset(l, 0, sizeof *l);
    st = p->ops->open(p->ops->ctx, a, l);
    if (st >= SVC_STATE_COUNT) st = SVC_STATE_BROKEN;
    l->state = st;
    note_state(p, l);
    return st;
}

/* The fallback's one degraded[] entry, on the envelope the handler built. */
static wp_status add_note(tool_call *call, const char *reason)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_obj_get(call->structured, "degraded");
    yyjson_mut_val *o, *fields;
    if (!yyjson_mut_is_arr(arr)) return WP_OK;
    o = yyjson_mut_obj(doc);
    fields = yyjson_mut_arr(doc);
    if (o == NULL || fields == NULL || !yyjson_mut_arr_add_str(doc, fields, "*") ||
        !yyjson_mut_obj_add_val(doc, o, "fields", fields) || !yyjson_mut_obj_add_str(doc, o, "reason", reason) ||
        !yyjson_mut_arr_append(arr, o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static wp_status run_here(tool_call *call, const tool_def *def, const char *note)
{
    wp_status st = def->handler(call);
    if (st == WP_OK && note != NULL && !call->is_error && call->structured != NULL) {
        st = add_note(call, note);
    }
    return st;
}

/* A tool that only the service can answer (`history`), and no service to send it to: say
 * what the person can do about it, for each state (Phase 14; the sentences are the design
 * reviewer's of 2026-12-12, build\p14-batch1.md). No document and no path is named: the
 * reader installed the program and may never have seen its source. The state's name ends
 * the message, as server_info spells it, for whoever reads a bug report.
 *
 * C note: `switch` picks one branch by the value of `state`; `default:` takes every value
 * not listed, so a state added later still gets a true, if general, sentence. */
static wp_status service_only_fail(const svc_proxy *p, tool_call *call, const char *tool, svc_state state)
{
    const char *name = svc_state_names[state < SVC_STATE_COUNT ? state : SVC_STATE_BROKEN];
    proxy_scm scm;
    switch (state) {
    case SVC_STATE_ABSENT:
        /* 0.14.1: nothing answered at the pipe. Windows is asked whether the service is
         * registered: in the first minutes after Windows starts it is, and has not started yet
         * (a delayed start), and "run the installer" would be wrong advice. Not registered and
         * not known keep the sentence of 0.14.0. */
        scm = ask_registered(p);
        if (scm == PROXY_SCM_START_PENDING || scm == PROXY_SCM_RUNNING) {
            return tool_fail(call, "%s needs the background service. It is installed, and Windows reports it starting "
                                   "or running, but it does not answer yet: ask again in a few minutes. "
                                   "(service state: %s)", tool, name);
        }
        if (scm >= PROXY_SCM_REGISTERED) {
            /* What the second sentence rests on (svc_install.c, inst_install_ex): the service is an
             * automatic (delayed) start, so a restart of Windows starts it; and the installer's
             * administrator step passes --start, which starts a registered, stopped service. */
            return tool_fail(call, "%s needs the background service. It is installed and not running now. Windows "
                                   "starts it a few minutes after the PC starts: ask again in a few minutes. If it is "
                                   "still not running then, restart Windows; or run the winperf-mcp installer again "
                                   "and choose \"" WP_INSTALLER_SERVICE_CHOICE "\", which starts it (Windows asks "
                                   "for an administrator's approval once). (service state: %s)", tool, name);
        }
        return tool_fail(call, "%s needs the background service, which is not installed or not started on this PC. "
                               "Run the winperf-mcp installer and choose \"" WP_INSTALLER_SERVICE_CHOICE "\". "
                               "The other tools work without it. (service state: %s)", tool, name);
    case SVC_STATE_REFUSED:
        return tool_fail(call, "%s needs the background service. It is running on this PC but allows a different "
                               "Windows account than this one. Run the winperf-mcp installer from the account that "
                               "uses the AI app and choose \"" WP_INSTALLER_SERVICE_CHOICE "\". (service state: %s)",
                         tool, name);
    case SVC_STATE_VERSION_MISMATCH:
        return tool_fail(call, "%s needs the background service. The one on this PC is a different build than this "
                               "program, so it is not used. Run the newest winperf-mcp installer. If this message "
                               "stays, this copy of the program did not come from the installer (for example, it is "
                               "inside an AI app's bundle) and cannot use the service. (service state: %s)", tool, name);
    case SVC_STATE_WRONG_SESSION:
    case SVC_STATE_UNVERIFIED_OWNER:
        return tool_fail(call, "%s is not available: something on this PC answered in the background service's place "
                               "and was not trusted, so nothing was sent to it. Run the --verify-install command shown "
                               "on the installer's last screen and report what it says. (service state: %s)", tool, name);
    default:
        return tool_fail(call, "%s is not available: the background service answered in a way this program could not "
                               "use. Run the winperf-mcp installer; if this stays, make a --diagnostics file and "
                               "report it. (service state: %s)", tool, name);
    }
}

wp_status svc_proxy_run(void *proxy, const tool_def *def, tool_call *call)
{
    svc_proxy *p = proxy;
    size_t len = strlen(def->name);
    svc_route route = svc_route_for(def->name, len, call->args);
    proxy_link link;
    pipe_reply reply;
    pipe_error pe;
    uint32_t id, fg = 0;
    bool has_fg;
    const char *why;

    if (route == ROUTE_FRONT_END) {
        return def->handler(call);
    }
    if (link_open(p, call->arena, &link) != SVC_STATE_RUNNING) {
        p->ops->close(p->ops->ctx);
        if (route == ROUTE_SERVICE_ONLY) {
            return service_only_fail(p, call, def->name, link.state);
        }
        return def->handler(call);
    }
    if (++p->next_id == 0) p->next_id = 1; /* 0 is never an id */
    id = p->next_id;
    has_fg = p->ops->foreground != NULL && p->ops->foreground(p->ops->ctx, &fg);
    memset(&reply, 0, sizeof reply);
    pe = p->ops->call(p->ops->ctx, call->arena, id, def->name, len, call->args, has_fg, fg,
                      svc_proxy_timeout_ms(call->args), &reply);
    p->ops->close(p->ops->ctx);

    if (pe == PIPE_OK && pipe_result_matches(&reply, id, def->name, len)) {
        /* C note: the reply lives in a read-only document; the response is built in the
         * request's mutable one, so the result is copied across. */
        call->structured = yyjson_val_mut_copy(call->doc, reply.result);
        return call->structured != NULL ? WP_OK : WP_ERR_NOMEM;
    }
    if (pe == PIPE_OK && reply.type == PIPE_REPLY_TOOL_ERROR && reply.has_id && reply.id == id) {
        return tool_fail(call, "%.*s", (int)(reply.text_len < 511u ? reply.text_len : 511u), reply.text);
    }
    why = svc_proxy_failure_reason(pe, &reply);
    if (why == NULL) {
        log_msg(p->log, LOG_INFO, "service did not take %s (%s); running it in this process", def->name,
                pipe_error_codes[reply.code < PIPE_ERR_COUNT ? reply.code : PIPE_ERR_INTERNAL]);
    } else {
        log_msg(p->log, LOG_WARN, "service call %s: %s", def->name, why);
    }
    if (route == ROUTE_SERVICE_ONLY) {
        return tool_fail(call, "%s: the service could not complete the call; try again", def->name);
    }
    return run_here(call, def, why);
}

void svc_proxy_status(void *proxy, arena *a, tool_service_view *out)
{
    svc_proxy *p = proxy;
    proxy_link link;
    svc_state st = link_open(p, a, &link);
    p->ops->close(p->ops->ctx);
    memset(out, 0, sizeof *out);
    out->state = svc_state_names[st];
    out->pid_known = link.pid_known;
    out->pid = link.pid;
    out->win_error = link.win_error;
    if (link.identity_read) {
        (void)snprintf(out->version, sizeof out->version, "%s", link.version);
        (void)snprintf(out->build_id, sizeof out->build_id, "%s", link.build_id);
        out->pev = link.pev;
        out->token_write_restricted = link.write_restricted;
    }
    if (st == SVC_STATE_ABSENT) { /* 0.14.1: only then is Windows asked about the service */
        proxy_scm scm = ask_registered(p);
        out->registered = scm == PROXY_SCM_UNKNOWN ? 0 : scm == PROXY_SCM_NOT_REGISTERED ? 2 : 1;
        out->windows_state = proxy_scm_names[scm];
    }
}
