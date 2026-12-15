/*
 * tool_ctx.h - state that lives as long as the server process (docs/ARCHITECTURE.md, "Server state").
 *
 * Almost everything a tool does is per request and freed with the request's arena. The
 * exception is PDH: opening a query costs 100+ ms of CPU, so each counter set is opened
 * once, on first use, and kept open. That state lives here, in one struct created by
 * main() and passed to every tool call: there are no global variables (DESIGN.md §9).
 *
 * A PDH set lives in a "slot". Each slot has its own arena, freed whenever the slot
 * closes, so a query that fails and is reopened many times cannot use up memory.
 */
#ifndef WP_TOOLS_TOOL_CTX_H
#define WP_TOOLS_TOOL_CTX_H

#include <stdbool.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/gpu_adapters.h"
#include "core/gpu_vendor.h"
#include "core/hist_budget.h"
#include "core/hist_ring.h"
#include "core/log.h"
#include "core/pdh_set.h"
#include "core/ping.h"       /* Phase 11: network_latency's ops and its public target */
#include "core/procev_ctl.h" /* procev_report */
#include "core/status.h"
#include "tools/collector_ops.h"
#include "tools/power_cache.h" /* Phase 12 item 2 */

#define PDH_SLOT_ARENA_CAP (256u * 1024u) /* a set and its paths take a few KB */
#define PDH_SLOT_RETRY_MS 60000u          /* wait this long before retrying a failed open */
#define GPU_VENDOR_SLOTS 2u               /* vendor libraries kept open at once */
#define GPU_VENDOR_ARENA_CAP (64u * 1024u)

typedef struct pdh_slot {
    const char *name;          /* for log lines, e.g. "system" */
    arena arena;               /* this slot's memory; freed by pdh_slot_close */
    pdh_set *set;              /* NULL = not open */
    wp_status last_error;      /* why the last open (or collect) failed; WP_OK if none */
    uint64_t retry_after_ms;   /* now_ms() before which no open is attempted */
    uint32_t opens;            /* successful opens, for logs and tests */
    uint32_t open_attempts;    /* calls to ops->pdh_open */
    uint32_t closes;
} pdh_slot;

/* A GPU vendor library (gpu_vendor.h), kept open for the life of the server like a PDH
 * set, with the same retry wait after a failure (Phase 4 design, section 1.5). */
typedef struct gpu_vendor_slot {
    const gpu_vendor_ops *ops; /* which library; NULL = slot unused */
    arena arena;               /* the library's state; freed when it closes */
    void *state;               /* NULL = not open */
    char why[160];             /* why the last open failed; "" if it has not */
    uint64_t retry_after_ms;
} gpu_vendor_slot;

/* Where a call's foreground-window pid comes from (Phase 6). The service runs in session 0,
 * which has no desktop, so the proxy reads the pid in the user's session and sends it with
 * the call (design section 6). */
typedef enum tool_fg_source {
    FG_FROM_OPS = 0,     /* ask Windows (ops->foreground_pid): the stdio server */
    FG_FROM_CALLER,      /* the pid the proxy sent (caller_foreground_pid) */
    FG_CALLER_MISSING,   /* in the service, and the proxy sent none */
    FG_CALLER_INVALID    /* in the service, and the proxy sent a value outside 0..4294967295 */
} tool_fg_source;

/* What server_info shows of the service (Phase 6; svc_proxy.c fills it). An empty
 * version or build_id was not read, and is shown as null. */
#define TOOL_SERVICE_TOKEN_CHARS 65u /* PIPE_TOKEN_MAX + 1 (checked in svc_proxy.c) */
typedef struct tool_service_view {
    const char *state;            /* "running", "absent", "refused", "version_mismatch", ... */
    bool pid_known;
    uint32_t pid;                 /* the service's process, from the pipe */
    uint32_t win_error;           /* the Windows error of the step that failed; 0 if none */
    char version[TOOL_SERVICE_TOKEN_CHARS];  /* the service's, from its hello */
    char build_id[TOOL_SERVICE_TOKEN_CHARS];
    procev_report pev;            /* Phase 7: the service's process-event state, from its hello */
    int token_write_restricted;   /* D14: the service's own token is write-restricted: 0 not known, 1 yes, 2 no */
    int registered;               /* 0.14.1: Windows has a service named winperf-mcp: 0 not asked or not known,
                                   * 1 yes, 2 no. Asked only when state is "absent" */
    const char *windows_state;    /* 0.14.1: Windows' state for it ("stopped", "running", ...); NULL when not read */
} tool_service_view;

/*
 * The stdio front-end's link to the service (src/svc/svc_proxy.c; DESIGN.md D14). NULL in
 * the service itself, in the tests, and with --no-service: every call runs in-process.
 * C note: these are function pointers. The tools layer calls them without knowing about
 * pipes; src/svc fills them in. That keeps src/tools free of any include from src/svc.
 */
struct tool_def;
struct tool_call;
typedef struct tool_remote {
    void *ctx;
    /* Run the call where its route says (svc_policy.h), falling back to def->handler. */
    wp_status (*run)(void *ctx, const struct tool_def *def, struct tool_call *call);
    /* Connect, check and hello now, for server_info. */
    void (*status)(void *ctx, arena *a, tool_service_view *out);
} tool_remote;

/*
 * The history ring, as the `history` tool sees it (Phase 6; svc_history_win.c fills it in the
 * service). NULL everywhere else: the stdio server, --no-service, and tests that do not set
 * it; the tool then answers that it needs the service. Read-only: the tool runs on the
 * service's one thread, between sampler ticks, so nothing changes while it reads (D18).
 */
/* What the service says about its process-event session, for `history` (svc_procev_drain_win.c
 * fills it). Times are 0 when null. */
typedef struct tool_pev_status {
    bool live;                      /* procev_live.h: all three conditions hold */
    const char *reason;             /* not live: why (procev_live_text); NULL when live */
    uint64_t complete_through_qpc;  /* live: now minus 5 s, on the ring's QPC clock */
    uint64_t complete_through_100ns;/* ... and as FILETIME (UTC) */
    uint64_t last_check_qpc;        /* the last passing snapshot cross-check */
    uint64_t last_check_100ns;
    uint64_t late_since_start;      /* events whose ETW delay was over 5 s, since the service started */
} tool_pev_status;

typedef struct tool_history_view {
    const hist_ring *ring;
    const hist_budget *budget;
    const uint64_t *events_dropped;  /* hist_sampler's count */
    /* "now" on the ring's two clocks: QPC and the wall clock (FILETIME, UTC). A function
     * pointer, so a test can fix the time. */
    void (*now)(uint64_t *qpc, uint64_t *wall_100ns);
    /* Bring the ring up to date before it is read (Phase 7): the service drains the process
     * events its session has already delivered (svc_procev_refresh), so an answer includes
     * them. Called from the tool, which runs on the service's loop thread like every drain
     * (D18), so the queue keeps a single consumer. NULL: nothing to bring in. */
    void (*refresh)(void *ctx);
    void *refresh_ctx;
    /* The process-event session's liveness, for metric=processes (Phase 7, P1-1, P3-2): called
     * after refresh, on the same thread. NULL: not available (complete_through is null). */
    void (*pev_status)(void *ctx, struct tool_pev_status *out);
    void *pev_ctx;
} tool_history_view;

typedef struct tool_ctx {
    const collector_ops *ops;
    wp_log *log;
    pdh_slot system;           /* system_snapshot's counter set */
    pdh_slot gpu;              /* gpu_activity's (core/gpu_counters.h) */
    pdh_slot cores;            /* cpu_core_activity's (core/cpu_cores.h) */
    pdh_slot disks;            /* disk_net_activity's (core/disk_counters.h) */

    /* GPU adapters (DXGI), read on first use and again when a counter names an adapter the
     * list does not have (a driver restart gives new LUIDs). */
    gpu_adapter_list gpu_adapters;
    bool gpu_adapters_known;
    gpu_vendor_slot gpu_vendors[GPU_VENDOR_SLOTS];
    bool gpu_vendor_off;       /* --gpu-vendor off: no vendor library is ever loaded */
    /* Phase 11 (DESIGN D21), set only by the stdio front-end (main.c) from its own arguments,
     * never in the service: the TOOL_GATE_* bits of the flags given (tool.h), the ICMP calls
     * (NULL unless --enable-ping), and --ping-public's address, which is never printed or
     * logged. */
    unsigned gates;
    bool from_bundle;          /* 0.14.1: started with --bundle, from an AI app's bundle: never the service
                                * (remote is NULL), no log file. history and server_info say so */
    const ping_ops *ping;
    bool ping_public_set;
    ping_addr ping_public;

    /* Test hook (debug builds, --test-slow-ms): server_info sleeps this long before
     * answering, to measure a client's request timeout (docs/CLIENTS.md). 0 = off. */
    uint32_t test_slow_ms;

    /* Phase 6, set only by the service (src/svc/svc_dispatch.c); zero in the stdio server.
     * via_service is the envelope's via_service; the foreground fields are set per call and
     * cleared after it. */
    bool via_service;
    tool_fg_source foreground_source;
    uint32_t caller_foreground_pid;
    /* D16: in the service, per call, processes of another user's session are not opened.
     * caller_session is the pipe client's session as the kernel reports it. */
    bool limit_sessions;
    uint32_t caller_session;

    /* Phase 6, set only by the stdio front-end (main.c): see tool_remote above. */
    const tool_remote *remote;
    /* Phase 6, set only by the service once its sampler runs: see tool_history_view above. */
    const tool_history_view *history;

    /* Phase 12 item 2: system_snapshot's power-on fields, kept between calls (power_cache.h). */
    power_cache power;
} tool_ctx;

void tool_ctx_init(tool_ctx *ctx, const collector_ops *ops, wp_log *log);

/* The foreground window's pid for this call (0 = none). False when it is not known (in the
 * service, the proxy sent none or a bad one): *pid is 0 and *why is the degraded[] reason. */
bool tool_ctx_foreground_pid(const tool_ctx *ctx, uint32_t *pid, const char **why);

/* May this call open a process in `session`? Always in the stdio server; in the service only
 * for session 0 and the caller's own session (D16; the same rule as svc_reveal_process). */
bool tool_ctx_may_open(const tool_ctx *ctx, uint32_t session);

/* Close every open slot. Safe to call more than once. */
void tool_ctx_close(tool_ctx *ctx);

/*
 * Give the slot's open set in *out, opening it first if needed. `paths` (count entries)
 * must stay valid while the set is open; pass a static table.
 *
 * Returns WP_OK with *out set, or the reason there is no set: the error of an open that
 * failed now, or - inside the retry wait after an earlier failure - that earlier error,
 * without trying again. On failure *out is NULL. Never returns WP_ERR_NOMEM for the
 * caller's request: the slot's memory is its own.
 */
wp_status pdh_slot_acquire(tool_ctx *ctx, pdh_slot *slot, const char *const *paths, size_t count,
                           pdh_set **out);

/* A collect or read on the slot's set failed: close it and wait PDH_SLOT_RETRY_MS before
 * the next open. `why` is reported by later acquires inside the wait. */
void pdh_slot_failed(tool_ctx *ctx, pdh_slot *slot, wp_status why);

/* Close the set (if open) and free the slot's memory. Safe on a closed slot. */
void pdh_slot_close(tool_ctx *ctx, pdh_slot *slot);

/*
 * The open state of vendor library `ops`, opening it on first use. NULL when it cannot be
 * opened now: *why says why (the failure of an open tried now, or the earlier one inside
 * the retry wait). Never NULL with *why empty.
 */
void *gpu_vendor_acquire(tool_ctx *ctx, const gpu_vendor_ops *ops, const char **why);

/* True while any GPU vendor library is open: the service's memory alarm is then 48 MiB, not
 * 24 (core/mem_check.h; the library alone keeps about 21 MiB, COLLECTOR_NOTES 22). */
bool tool_ctx_vendor_loaded(const tool_ctx *ctx);

#endif
