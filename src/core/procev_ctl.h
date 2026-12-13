/*
 * procev_ctl.h - what the service does with its process-event session, decided from the switch
 * (Phase 7, D20; COLLECTOR_NOTES 21). Pure: no Windows calls. The service thread reads the
 * registry and runs the session; this decides when, and which history marker to write.
 *
 * Inputs:  a reload (the registry value just read), the result of a start or a stop it asked
 *          for, the session found dead, and the clock (for the retry after a failure).
 * Outputs: an action (start, stop or nothing) and a marker for the event history. A marker is
 *          returned only when the state changes, or a failure's error changes, so each change is
 *          logged once (owner, 2026-12-01) and a period without ETW events is labelled:
 *            PEV_MARK_ENABLED   the session started; events from here are ETW's
 *            PEV_MARK_DISABLED  switched off: no ETW events by choice, not a loss
 *            PEV_MARK_FAILED    the session could not start or died: snapshot events only
 *
 * A reload never turns anything on or off by itself: only the value read from the registry
 * does. A reload with the value unchanged is a no-op (counted).
 */
#ifndef WP_CORE_PROCEV_CTL_H
#define WP_CORE_PROCEV_CTL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROCEV_RETRY_MS 600000u /* a failed session is tried again every 10 minutes (design 2.4) */

typedef enum procev_state {
    PEV_STATE_DISABLED = 0, /* switch off (or never read) */
    PEV_STATE_RUNNING,
    PEV_STATE_FAILED        /* switch on, session not running: `error` and `failed_step` say why */
} procev_state;

typedef enum procev_action { PEV_ACT_NONE = 0, PEV_ACT_START, PEV_ACT_STOP } procev_action;

typedef enum procev_marker {
    PEV_MARK_NONE = 0,
    PEV_MARK_ENABLED,
    PEV_MARK_DISABLED,
    PEV_MARK_FAILED
} procev_marker;

typedef struct procev_ctl {
    uint8_t state;          /* procev_state */
    bool switch_on;         /* the value read at the last reload */
    uint32_t error;         /* PEV_STATE_FAILED: the Windows error */
    uint8_t failed_step;    /* PEV_STATE_FAILED: which step (the caller's numbering) */
    uint64_t since_ms;      /* when the current state began (steady clock, ms) */
    uint64_t next_retry_ms; /* PEV_STATE_FAILED: the next start attempt */
    uint32_t reloads;       /* every reload handled */
    uint32_t reload_noops;  /* of which changed nothing */
    uint32_t changes;       /* state changes since init: procev_since_utc notices a new state by it */
} procev_ctl;

void procev_ctl_init(procev_ctl *c, uint64_t now_ms);

/* The registry was just read: `switch_on` is ProcessEvents == 1. */
procev_action procev_ctl_reload(procev_ctl *c, bool switch_on, uint64_t now_ms, procev_marker *marker);

/* The start the controller asked for has finished: `ok`, or the Windows error and the step. */
procev_marker procev_ctl_started(procev_ctl *c, bool ok, uint32_t error, uint8_t step, uint64_t now_ms);

/* The stop it asked for has finished (the session is gone). */
procev_marker procev_ctl_stopped(procev_ctl *c, uint64_t now_ms);

/* The running session was found gone or its thread ended (after a resume, a crash of the
 * consumer, someone else stopping it): FAILED, retried after PROCEV_RETRY_MS. */
procev_marker procev_ctl_lost(procev_ctl *c, uint32_t error, uint8_t step, uint64_t now_ms);

/* Once a tick: after a failure, the time to try again. */
procev_action procev_ctl_tick(procev_ctl *c, uint64_t now_ms);

/*
 * When the current state began, in wall-clock time (FILETIME, UTC), recorded once per state
 * (owner, 2026-12-03, P4-2). Working it out again at every greeting as "the wall clock now minus
 * the state's age" moved it by a few ms between calls (the two clocks tick at different
 * granularity) and by 0.7 s across a wall-clock correction; recorded once, it cannot move.
 *
 * Call it every tick and when reporting: the first call after a state change records
 * `wall_100ns - (now_ms - since_ms)` and later calls return that same value, whatever the wall
 * clock does, until the next change. 0 if the wall time is before the state's age (unknown).
 */
typedef struct procev_since_stamp {
    bool set;              /* false until the first call */
    uint32_t changes;      /* procev_ctl.changes when recorded */
    uint64_t since_100ns;  /* the recorded value */
} procev_since_stamp;

uint64_t procev_since_utc(procev_since_stamp *s, const procev_ctl *c, uint64_t now_ms, uint64_t wall_100ns);

/* "running", "disabled", "failed": for server_info and history. */
const char *procev_state_name(uint8_t state);

/* The step a start failed at, by the numbering svc_procev_win.c uses (1 StartTrace ... 6 the
 * session query); "" for 0 or an unknown number. */
const char *procev_step_name(uint8_t step);

/* PEV_STATE_* from its name ("running", "disabled", "failed"); false for any other text. */
bool procev_state_from_name(const char *s, size_t len, uint8_t *state);

/*
 * The service's process-event state as it reports it to the front-end in the pipe greeting
 * (Phase 7, P2-2), for `server_info` and `--process-events`. Pure data: the service fills it,
 * pipe_proto carries it, the tools layer prints it.
 */
#define PROCEV_SESSION_NAME "winperf-mcp-procevents" /* the same as PROCEV_NAME_SERVICE (procev_win.h) */
#define PROCEV_REPORT_UNREAD_MAX 8u
typedef struct procev_report {
    bool present;               /* false: the greeting had none (an older service) */
    uint8_t state;              /* procev_state */
    uint32_t win_error;         /* PEV_STATE_FAILED: the Windows error */
    uint8_t step;               /* PEV_STATE_FAILED: procev_step_name */
    uint64_t since_100ns;       /* when the state began, FILETIME (UTC); 0 if unknown */
    uint8_t unread_n;           /* unread (id, version) pairs seen while the service runs */
    bool unread_more;           /* ... and more than PROCEV_REPORT_UNREAD_MAX */
    uint16_t unread_id[PROCEV_REPORT_UNREAD_MAX];
    uint8_t unread_version[PROCEV_REPORT_UNREAD_MAX];
} procev_report;

#endif
