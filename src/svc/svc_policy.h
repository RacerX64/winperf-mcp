/*
 * svc_policy.h - the decisions of Phase 6, as pure functions (design build\p6-design.md
 * sections 3, 4 and 6; DESIGN.md D15-D17). The Windows halves gather the facts (tokens,
 * session ids, owners); these functions decide, so every rule is unit-tested.
 */
#ifndef WP_SVC_POLICY_H
#define WP_SVC_POLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mcp/json.h" /* yyjson only */

/* ---- where a tool runs (design section 6) ------------------------------------------------ */

typedef enum svc_route {
    ROUTE_FRONT_END = 0, /* always in the user's session: per-user reads, or the user's own rights */
    ROUTE_SERVICE,       /* in the service when it is available, else in-process */
    ROUTE_SERVICE_ONLY   /* needs the service (history): a tool error without it */
} svc_route;

/* The route for one call. `args` may be NULL. An unknown tool is ROUTE_FRONT_END (the
 * front-end reports it; the service never runs it). services_overview with
 * include_arguments, and process_detail with include_command_line (Phase 9), anything but
 * absent or false, run in the front-end (A5: command arguments and command lines are only
 * ever read with the user's own rights). */
svc_route svc_route_for(const char *tool, size_t tool_len, yyjson_val *args);

/* The service's own check of a call, made again inside the service (the proxy is not
 * trusted): true only for ROUTE_SERVICE and ROUTE_SERVICE_ONLY. */
bool svc_service_may_run(const char *tool, size_t tool_len, yyjson_val *args);

/* ---- what the service reveals (design section 4, A4) ------------------------------------- */

/* Handle-based facts on a process are revealed only for session 0 (services) and for the
 * caller's own session, as the kernel reports it for the pipe client. */
bool svc_reveal_process(uint32_t process_session, uint32_t caller_session);

/* ---- who may call the service (design 3.1) ----------------------------------------------- */

#define SVC_INTEGRITY_MEDIUM 0x2000u /* SECURITY_MANDATORY_MEDIUM_RID (winnt.h) */

/* Facts read from the caller's token while impersonating it at Identification level. */
typedef struct svc_caller {
    bool impersonated;     /* ImpersonateNamedPipeClient and OpenThreadToken succeeded */
    bool user_matches;     /* the token user equals Parameters\AllowedUserSid */
    uint32_t integrity;    /* the token's integrity RID */
    bool app_container;    /* TokenIsAppContainer */
} svc_caller;

typedef enum svc_refusal {
    SVC_ACCEPT = 0,
    SVC_REFUSE_ANONYMOUS,   /* the client could not be identified */
    SVC_REFUSE_OTHER_USER,
    SVC_REFUSE_LOW_INTEGRITY,
    SVC_REFUSE_APP_CONTAINER,
    SVC_REFUSAL_COUNT
} svc_refusal;

extern const char *const svc_refusal_names[SVC_REFUSAL_COUNT]; /* for the service log */

svc_refusal svc_check_caller(const svc_caller *c);

/* ---- is this the real service? (design 3.2) ---------------------------------------------- */

/* Facts the proxy reads from its end of the pipe. */
typedef struct svc_server_facts {
    bool connected;         /* CreateFileW opened the pipe */
    bool refused;           /* CreateFileW failed with access denied */
    bool session_read;      /* GetNamedPipeServerSessionId succeeded */
    uint32_t session;
    bool owner_read;        /* GetSecurityInfo returned an owner */
    bool owner_expected;    /* that owner is LocalSystem (S-1-5-18) */
} svc_server_facts;

/* server_info's service.state values (design 3.2 and 5.3). */
typedef enum svc_state {
    SVC_STATE_RUNNING = 0,
    SVC_STATE_ABSENT,
    SVC_STATE_REFUSED,
    SVC_STATE_WRONG_SESSION,
    SVC_STATE_UNVERIFIED_OWNER,
    SVC_STATE_VERSION_MISMATCH,
    SVC_STATE_BROKEN,        /* a malformed or unexpected reply */
    SVC_STATE_COUNT
} svc_state;

extern const char *const svc_state_names[SVC_STATE_COUNT];

/* SVC_STATE_RUNNING when the pipe may carry a request; otherwise why not. The version is
 * checked separately, after the hello (svc_identity_equal). */
svc_state svc_check_server(const svc_server_facts *f);

/* ---- the pipe's security descriptor (D15) ------------------------------------------------ */

/*
 * The pipe's security descriptor as SDDL text, for the installing user `user_sid`
 * ("S-1-5-21-...") with access `user_mask`, and the service's own SID with `service_mask`
 * (pipe_win.c builds both masks from winnt.h names):
 *
 *   O:SYG:SYD:P(D;;GA;;;NU)(A;;GA;;;SY)(A;;0x<service_mask>;;;<service_sid>)
 *             (A;;0x<user_mask>;;;<user_sid>)S:(ML;;NW;;;ME)
 *
 * Owner SYSTEM; a protected DACL (nothing inherited); NETWORK logons denied; SYSTEM full
 * control; the service's SID what it needs to create the second to fourth instances (its
 * token is write-restricted, so a write right must also be granted to a restricting SID:
 * measured 2026-11-29, error 5 on instance 1 without it); the user only `user_mask`; an
 * explicit Medium no-write-up label.
 * False when a SID is not a plain SID text ("S-1-" then digits and single dashes, at most
 * 184 characters), so nothing else can be written into the descriptor, or when `out` is
 * too small.
 */
bool svc_pipe_sddl(char *out, size_t cap, const char *user_sid, uint32_t user_mask, const char *service_sid,
                   uint32_t service_mask);

/* True for a plain SID text: "S-1-", then digits and single dashes, at most 184 characters. */
bool svc_plain_sid(const char *sid);

/*
 * The data folder's security descriptor (%ProgramData%\winperf-mcp; design 2.2 step 3), as
 * SDDL, inherited by the logs folder and the log files:
 *
 *   O:BAG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x001301BF;;;<service SID>)(A;OICI;FR;;;<user SID>)
 *
 * Owner Administrators; protected (ProgramData's "Users may create" is not inherited);
 * SYSTEM and Administrators full control; the service's own SID modify (the
 * write-restricted service writes only where its SID is granted); the installing user
 * read. False when either SID is not plain, or `out` is too small.
 */
bool svc_data_dir_sddl(char *out, size_t cap, const char *service_sid, const char *user_sid);

/* ---- the exact-match rule (D17) ---------------------------------------------------------- */

typedef struct svc_identity {
    const char *version;   size_t version_len;
    const char *build_id;  size_t build_id_len;
} svc_identity;

/* True only when both the version and the build identity are byte-for-byte equal. */
bool svc_identity_equal(const svc_identity *a, const svc_identity *b);

#endif
