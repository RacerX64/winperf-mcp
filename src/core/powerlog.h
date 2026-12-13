/*
 * powerlog.h - how and when the PC last came on, from the System log (Phase 12 item 2;
 * build\p12-batch3.md, approved by the owner and the engineering team with conditions, 2026-12-05).
 *
 * Split, as for the other collectors:
 *   powerlog.c      pure: the rule that turns power events into power-ons, and its checks.
 *   powerlog_win.c  reads the events with the Windows Event Log API (wevtapi).
 *
 * Three events, all Windows' own, and nothing else (measured in M3, build\p12-batch3.md):
 *   Microsoft-Windows-Kernel-General 12      "the operating system started", data StartTime
 *   Microsoft-Windows-Kernel-Power 42        entering a power state, data TargetState, EffectiveState
 *   Microsoft-Windows-Power-Troubleshooter 1 "returned from a low power state", data WakeTime,
 *                                            TargetState, EffectiveState
 * TargetState and EffectiveState hold SYSTEM_POWER_STATE values (Microsoft Learn, winnt.h): 2-4 are
 * S1-S3 (sleep), 5 is S4 (hibernate), 6 is S5 (off). Kernel-Power 107 is never read: its time is the
 * time the PC went down, not the wake (M3, the "trap"). Kernel-Boot 27's BootType is not read: its
 * values are not documented by Microsoft.
 *
 * The rule (engineering team's condition: exactly a documented pattern, or "unknown", never the
 * nearest match):
 *   - Kernel-General 12 with a StartTime is a full start at StartTime.
 *   - Power-Troubleshooter 1 is a wake. It has a kind only when the power event right before it is a
 *     Kernel-Power 42 with the same TargetState and EffectiveState, and it has a WakeTime:
 *       6 then 5 (asked for off, hibernated)  fast_startup
 *       5 and 5                                hibernate_resume
 *       2, 3 or 4, the same in both            sleep_resume
 *     Every other sequence, or a missing field, is "unknown".
 *   - Kernel-Power 42 alone marks no power-on: when the next power event is a full start, the PC did
 *     not resume from it (power lost, or the hibernation file was not used), and the start counts.
 */
#ifndef WP_CORE_POWERLOG_H
#define WP_CORE_POWERLOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#include "core/status.h"

#define PL_MAX_EVENTS 4096u          /* power events kept from one read (30 days on the owner's PC: 36) */
#define PL_START_SLACK_100NS (120ull * 10000000ull) /* 120 s: the last full start's StartTime against
                                                     * the boot time from GetTickCount64 (M3: 2.5 s) */

typedef enum pl_source {
    PL_OS_STARTED = 1,               /* Kernel-General 12 */
    PL_POWER_ENTRY = 2,              /* Kernel-Power 42 */
    PL_WAKE = 3                      /* Power-Troubleshooter 1 */
} pl_source;

/* One power event, as read. Times are FILETIME (100 ns since 1601, UTC). */
typedef struct pl_event {
    pl_source source;
    uint64_t record_id;              /* EventRecordID: the log's own order */
    uint64_t time_ft;                /* TimeCreated */
    uint64_t data_time_ft;           /* StartTime (12) or WakeTime (1); 0 when absent */
    int32_t target, effective;       /* TargetState, EffectiveState; -1 when absent */
} pl_event;

typedef enum pl_kind {
    PL_KIND_NONE = 0,
    PL_FULL_START,
    PL_FAST_STARTUP,
    PL_HIBERNATE_RESUME,
    PL_SLEEP_RESUME,
    PL_UNKNOWN
} pl_kind;

extern const char *const pl_kind_names[6]; /* index by pl_kind: "full_start", ... [0] "" */

/* One power-on: what the rule made of an event (and of the Kernel-Power 42 before a wake). */
typedef struct pl_power_on {
    pl_kind kind;
    uint64_t utc_ft;                 /* when it came on: StartTime or WakeTime, else the event's time */
    size_t event;                    /* index of the Kernel-General 12 or Power-Troubleshooter 1 */
    long entry;                      /* index of the matched Kernel-Power 42; -1 when none */
} pl_power_on;

/* Classify the power-ons of `ev` (n events, oldest first, by record). Writes at most `cap`, oldest
 * first; returns how many. */
size_t pl_classify(const pl_event *ev, size_t n, pl_power_on *out, size_t cap);

/* The newest power-on (last_power_on), and the newest full start, Fast Startup or unknown one
 * (last_start_from_off: an unknown one could have been from off, so it is never skipped). */
void pl_latest(const pl_power_on *on, size_t n, const pl_power_on **last, const pl_power_on **from_off);

/* Whether the read can answer at all (engineering team's conditions). */
typedef enum pl_check_result {
    PL_CHECK_OK = 0,
    PL_CHECK_LOG_SHORT,              /* the log is empty, or starts after the last full start */
    PL_CHECK_NO_START                /* the log reaches back, but holds no full start at boot time */
} pl_check_result;

/* boot_ft: now minus GetTickCount64; log_oldest_ft: the log's oldest event (0: empty or unread). On
 * PL_CHECK_OK, *first is the index of the event that is the last full start: only power-ons from
 * there on belong to this session. */
pl_check_result pl_check(const pl_event *ev, size_t n, uint64_t boot_ft, uint64_t log_oldest_ft, size_t *first);

/* The query's format (DESIGN.md section 7: numbers only): the three event ids, and one %llu for the
 * age in milliseconds, filled in by powerlog_win.c. */
extern const wchar_t pl_xpath_format[];

/* ---- Win32 (powerlog_win.c) ------------------------------------------------------------- */

typedef struct pl_read_result {
    size_t count;                    /* events kept in out, oldest first */
    uint64_t scanned;                /* events the query returned (ids match; providers not yet) */
    bool hit_cap;                    /* more than PL_MAX_EVENTS power events, or 20 000 scanned */
    uint64_t log_oldest_ft;          /* the System log's oldest event; 0 when empty or unread */
    uint32_t error;                  /* Win32 error when the log could not be queried; 0 otherwise */
    uint64_t oldest_us;              /* time spent finding the log's oldest event (measured, M4) */
    uint64_t context_us;             /* ... creating the render context (measured, M4) */
    uint64_t query_us;               /* ... in EvtQuery (measured, M4) */
    uint64_t first_next_us;          /* ... in the first EvtNext (measured, M4) */
    uint64_t next_us;                /* ... in every EvtNext together (measured, M4) */
    uint64_t render_us;              /* ... in EvtRender (measured, M4) */
    uint64_t close_us;               /* ... closing the events and the query (measured, M4) */
} pl_read_result;

/* Read the power events of the last `ms_back` milliseconds into out (room for cap). With
 * `stop_at_start_ft` nonzero, the read stops at the first full start (newest first) whose StartTime is
 * at or before it plus PL_START_SLACK_100NS: the session's own start, kept as the last event read. Windows
 * evaluates the query lazily, so stopping there spares it the rest of the log (M4). */
wp_status pl_read(uint64_t ms_back, uint64_t stop_at_start_ft, pl_event *out, size_t cap, pl_read_result *res);

/* The clocks: GetTickCount64 (ms; counts sleep and hibernation) and QueryUnbiasedInterruptTime
 * (100 ns; only time in the working state), and the wall clock now (FILETIME). */
void pl_clocks(uint64_t *tick_ms, uint64_t *unbiased_100ns, uint64_t *now_ft);

#endif
