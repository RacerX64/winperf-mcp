/*
 * svc_proxy.h - the stdio front-end's side of Phase 6 (design build\p6-design.md 5.4, 5.5
 * and 6; DESIGN.md D14-D17). For each tools/call it decides where the tool runs and falls
 * back to running it in this process whenever the service cannot give the answer.
 *
 * The decisions are pure and tested on fakes (tests/test_svc_proxy.c); the pipe itself is
 * behind proxy_ops, which svc_proxy_win.c fills with svc_client_win.c.
 *
 *   route FRONT_END             -> the handler here, the service is not contacted
 *   service not usable          -> the handler here; history: a tool error
 *     (absent, refused, wrong session, unverified owner, version mismatch, busy)
 *   a result from the service   -> that result, as the service built it (via_service true)
 *   a tool error from it        -> that tool error
 *   it failed during the call   -> the handler here, plus one degraded[] entry, fields ["*"]
 *     (broken pipe, timeout, stopping, sleep, too large, internal, a reply that does not match)
 */
#ifndef WP_SVC_PROXY_H
#define WP_SVC_PROXY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/log.h"
#include "svc/pipe_proto.h"
#include "svc/svc_policy.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define PROXY_SLACK_SECONDS 30u     /* the reply may take the window plus this (design 5.5) */
#define PROXY_DEFAULT_WINDOW_S 10u  /* when the call names no window_seconds */
#define PROXY_MAX_WINDOW_S 60u      /* larger values are clamped by the tools anyway */

/* What one connection attempt found (svc_client_info, without Windows types). */
typedef struct proxy_link {
    svc_state state;
    uint32_t win_error;
    bool pid_known;
    uint32_t pid;
    bool identity_read;                        /* the service's hello was read */
    char version[PIPE_TOKEN_MAX + 1];
    char build_id[PIPE_TOKEN_MAX + 1];
    procev_report pev;                         /* the hello's process-event state, if sent */
    int write_restricted;                      /* the hello's "wr" (D14): 0 not sent, 1 yes, 2 no */
} proxy_link;

typedef struct proxy_ops {
    void *ctx;
    /* Connect, check the server and exchange hellos (svc_client_open). On
     * SVC_STATE_RUNNING one call may follow; close is called either way. */
    svc_state (*open)(void *ctx, arena *a, proxy_link *out);
    /* One call and its reply, within timeout_ms (svc_client_call). */
    pipe_error (*call)(void *ctx, arena *a, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                       bool has_foreground_pid, uint32_t foreground_pid, uint32_t timeout_ms, pipe_reply *reply);
    void (*close)(void *ctx);
    /* The foreground window's pid in the user's session (0 = none). False if not known. */
    bool (*foreground)(void *ctx, uint32_t *pid);
} proxy_ops;

typedef struct svc_proxy {
    const proxy_ops *ops;
    wp_log *log;
    uint32_t next_id;
    bool logged;         /* a state was logged; log again only when it changes */
    svc_state last_state;
    tool_remote remote;  /* for tool_ctx.remote: run = svc_proxy_run, status = svc_proxy_status */
} svc_proxy;

void svc_proxy_init(svc_proxy *p, const proxy_ops *ops, wp_log *log);

/* tool_remote.run: see the table at the top. Returns what the handler would. */
wp_status svc_proxy_run(void *proxy, const tool_def *def, tool_call *call);

/* tool_remote.status: connect and hello now (the hello's memory in `a`). */
void svc_proxy_status(void *proxy, arena *a, tool_service_view *out);

/* How long to wait for a reply: the call's window_seconds (default 10, at most 60) plus 30 s. */
uint32_t svc_proxy_timeout_ms(yyjson_val *args);

/* The degraded[] reason when a call the service had started cannot be used, or NULL when
 * the service never started it (busy, unknown_tool, version): then the call runs here
 * without a note, as if the service were absent. */
const char *svc_proxy_failure_reason(pipe_error call_result, const pipe_reply *reply);

#endif
