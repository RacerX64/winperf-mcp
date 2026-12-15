/*
 * svc_proxy_win.c - proxy_ops on the real pipe (svc_proxy_win.h). Kept small: every
 * decision is in svc_proxy.c, which the tests run on a fake pipe.
 */
#include "svc/svc_proxy_win.h"

#include <stdio.h>
#include <string.h>

#include "core/desktop.h"
#include "svc/svc_client_win.h"

static svc_state w_open(void *ctx, arena *a, proxy_link *out)
{
    svc_proxy_win *w = ctx;
    svc_client_info info;
    svc_state st = svc_client_open(a, &w->pipe, &info);
    out->state = st;
    out->win_error = (uint32_t)info.win_error;
    out->pid_known = info.pid_read;
    out->pid = (uint32_t)info.server_pid;
    out->identity_read = info.service_version[0] != '\0';
    (void)snprintf(out->version, sizeof out->version, "%s", info.service_version);
    (void)snprintf(out->build_id, sizeof out->build_id, "%s", info.service_build_id);
    out->pev = info.pev;
    out->write_restricted = info.write_restricted;
    return st;
}

static pipe_error w_call(void *ctx, arena *a, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                         bool has_fg, uint32_t fg, uint32_t timeout_ms, pipe_reply *reply)
{
    svc_proxy_win *w = ctx;
    if (w->pipe == INVALID_HANDLE_VALUE) return PIPE_ERR_BAD_FRAME;
    return svc_client_call(w->pipe, a, id, tool, tool_len, args, has_fg, fg, timeout_ms, reply);
}

static void w_close(void *ctx)
{
    svc_proxy_win *w = ctx;
    svc_client_close(w->pipe);
    w->pipe = INVALID_HANDLE_VALUE;
}

/* Read here, in the user's session: the service in session 0 has no desktop (D14). */
static bool w_foreground(void *ctx, uint32_t *pid)
{
    (void)ctx;
    *pid = desktop_foreground_pid();
    return true; /* 0 = no foreground window, which is an answer too */
}

/* 0.14.1: asked only after the pipe did not answer (svc_proxy.c); the read is svc_scm_query_win.c */
static proxy_scm w_registered(void *ctx)
{
    (void)ctx;
    return svc_proxy_win_scm(SVC_NAME);
}

void svc_proxy_win_init(svc_proxy_win *w, wp_log *log)
{
    memset(w, 0, sizeof *w);
    w->pipe = INVALID_HANDLE_VALUE;
    w->ops.ctx = w;
    w->ops.open = w_open;
    w->ops.call = w_call;
    w->ops.close = w_close;
    w->ops.foreground = w_foreground;
    w->ops.registered = w_registered;
    svc_proxy_init(&w->proxy, &w->ops, log);
}
