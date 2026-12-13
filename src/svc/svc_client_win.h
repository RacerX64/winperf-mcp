/*
 * svc_client_win.h - the front-end's side of the pipe (design 3.2 and 5): connect at
 * Identification level, check that the server is the real service (session 0, owner
 * SYSTEM), exchange hellos (the exact version and build identity, D17), then one call.
 * Used by the proxy (step 8) and by the debug-only --probe-pipe.
 *
 * Every read and write has a deadline: overlapped I/O with a timed wait, cancelled on
 * timeout, so a server that stops answering can never hang the front-end. The proxy is
 * not trusted by the service, and the service is not trusted here: replies are capped at
 * PIPE_RESPONSE_MAX and checked strictly (pipe_decode_reply).
 */
#ifndef WP_SVC_CLIENT_WIN_H
#define WP_SVC_CLIENT_WIN_H

#include "svc/svc_win.h"

#include "core/arena.h"
#include "svc/pipe_proto.h"
#include "svc/svc_policy.h"

#define SVC_CLIENT_HELLO_MS 5000u

/* What the client found, for server_info and the probe. */
typedef struct svc_client_info {
    svc_state state;
    DWORD win_error;              /* the Windows error of the step that failed, 0 if none */
    svc_server_facts facts;
    ULONG server_pid;             /* 0 if it could not be read */
    bool pid_read;
    char service_version[PIPE_TOKEN_MAX + 1];
    char service_build_id[PIPE_TOKEN_MAX + 1];
    procev_report pev;            /* the hello's process-event state (Phase 7); pev.present if sent */
    int write_restricted;         /* the hello's "wr" (D14): 0 not sent, 1 yes, 2 no */
} svc_client_info;

/*
 * Connect, check the server and exchange hellos. On SVC_STATE_RUNNING, *pipe is open and
 * ready for one svc_client_call; otherwise it is INVALID_HANDLE_VALUE and info->state says
 * why (absent, refused, wrong_session, unverified_owner, version_mismatch, broken).
 * `a` holds the hello's memory.
 */
svc_state svc_client_open(arena *a, HANDLE *pipe, svc_client_info *info);

/*
 * Send call `id` and wait at most `timeout_ms` for its reply, decoded into *reply (in `a`).
 * PIPE_OK with a reply of any type (result, tool_error, error); PIPE_ERR_TOO_LARGE for a
 * reply over the cap; PIPE_ERR_BAD_FRAME for a broken pipe, a timeout or a malformed reply.
 * The caller then closes the pipe.
 */
pipe_error svc_client_call(HANDLE pipe, arena *a, uint32_t id, const char *tool, size_t tool_len, yyjson_val *args,
                           bool has_foreground_pid, uint32_t foreground_pid, uint32_t timeout_ms, pipe_reply *reply);

void svc_client_close(HANDLE pipe);

#endif
