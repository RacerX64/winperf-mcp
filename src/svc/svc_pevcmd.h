/*
 * svc_pevcmd.h - `--process-events on|off` (Phase 7, D20; owner 2026-12-02, P2-1 to P2-4):
 * turn the service's process-event session on or off without reinstalling, from an elevated
 * terminal (never an MCP tool). Pure: every change goes through pevcmd_ops, which
 * svc_pevcmd_win.c implements and tests/test_svc_pevcmd.c fakes, so every outcome is tested.
 *
 * The order (owner, 2026-12-01; the registry is the single source of truth, D20):
 *   on:  write ProcessEvents = 1, grant the session permission, ask the running service to
 *        reload (control code 200), wait for it to report running or failed;
 *   off: write ProcessEvents = 0, ask it to reload, wait for a confirmed stop, and only then
 *        remove the permission (a stop not confirmed keeps it, and says how to remove it).
 * With the service not running, only the switch and the permission change, and it says so.
 * Already on (or off) changes nothing and says so. Each change is printed with its undo; at
 * the end, whatever happened, the resulting state in three lines.
 *
 * The state is read from the service's pipe greeting (what server_info shows); when the pipe
 * refuses or cannot be reached, from a session query by exact name, worded as "a session named
 * winperf-mcp-procevents is present / absent" (presence does not prove delivery). The source
 * is printed.
 */
#ifndef WP_SVC_PEVCMD_H
#define WP_SVC_PEVCMD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/procev_ctl.h"
#include "core/status.h"
#include "svc/svc_install.h" /* inst_svc_state */

/* Exit codes (BUILDING.md lists them). */
enum {
    PEVCMD_OK = 0,              /* done, or already in that state */
    PEVCMD_WIN_ERROR = 1,       /* Windows refused a step (the registry, the permission, the control code) */
    PEVCMD_NOT_ELEVATED = 3,    /* nothing changed (2 is a usage error, as for every option) */
    PEVCMD_FAILED = 4,          /* on: the service reports the session failed to start */
    PEVCMD_NO_ANSWER = 5,       /* on: neither running nor failed within PEVCMD_WAIT_S */
    PEVCMD_STOP_UNCONFIRMED = 6,/* off: no confirmed stop within PEVCMD_WAIT_S; the permission is kept */
    PEVCMD_NOT_RUNNING = 7,     /* the service is not running: only the switch and the permission changed */
    PEVCMD_NOT_INSTALLED = 8    /* no service: nothing changed */
};

#define PEVCMD_WAIT_S 30u        /* the longest wait for the service's answer, polled once a second */
#define PEVCMD_FAILED_AFTER_S 3u /* "failed" is believed only this long after the reload: until the
                                  * service handles it, an earlier failure may still be reported */

typedef enum pevcmd_presence { PEV_SESSION_UNKNOWN = -1, PEV_SESSION_ABSENT = 0, PEV_SESSION_PRESENT = 1 } pevcmd_presence;

typedef struct pevcmd_ops {
    void *ctx;
    bool (*elevated)(void *ctx);
    int (*param_read)(void *ctx, uint32_t *value);   /* ProcessEvents: 1 present, 0 absent, -1 unreadable */
    wp_status (*param_write)(void *ctx, uint32_t value);
    bool (*grant_present)(void *ctx);                /* our grant on our session GUID is stored */
    wp_status (*grant)(void *ctx);                   /* prints the descriptor before and after */
    wp_status (*grant_remove)(void *ctx);            /* prints the descriptor before and after */
    inst_svc_state (*service_state)(void *ctx);
    wp_status (*send_reload)(void *ctx);             /* control code 200 to the running service */
    /* The service's greeting: true with `out` filled; false with `why` saying what stopped it. */
    bool (*report)(void *ctx, procev_report *out, char *why, size_t why_cap);
    pevcmd_presence (*session_query)(void *ctx);     /* by exact name, winperf-mcp-procevents */
    void (*sleep_ms)(void *ctx, uint32_t ms);
    void (*say)(void *ctx, const char *line);
} pevcmd_ops;

int pevcmd_run(const pevcmd_ops *o, bool on);

#endif
