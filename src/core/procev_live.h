/*
 * procev_live.h - is the process-event session "live" right now, so that `history` may say its
 * events are complete up to now minus 5 s (`complete_through_utc`)? Pure; tests in
 * tests/test_procev_live.c. Owner's definition, 2026-12-02 (P1-1 (b) and P1-1a (a)):
 *
 *   1. the session query (ControlTrace QUERY) succeeded within the last 15 s;
 *   2. the consumer thread was seen still inside ProcessTrace within the last 15 s;
 *   3. the most recent snapshot cross-check passed, and ran no more than one process interval
 *      plus 5 s ago (10 s interval: 15 s; 30 s interval: 35 s).
 *
 * The session must also be running, and no loss period may be open (a failed cross-check opens
 * one, back-dated to the last passing check: hist_etw.c). Between cross-checks, completeness
 * rests on conditions 1 and 2 only, so at a 30 s process interval a silent stall can go
 * unnoticed for up to 35 s (DESIGN D20).
 *
 * Ages are in microseconds; PROCEV_AGE_NEVER means "has not happened".
 */
#ifndef WP_CORE_PROCEV_LIVE_H
#define WP_CORE_PROCEV_LIVE_H

#include <stdbool.h>
#include <stdint.h>

#define PROCEV_LIVE_WINDOW_US 15000000ull     /* conditions 1 and 2 */
#define PROCEV_LIVE_CHECK_SLACK_US 5000000ull /* condition 3: one process interval plus this */
#define PROCEV_AGE_NEVER UINT64_MAX

typedef enum procev_live_reason {
    PROCEV_LIVE_YES = 0,
    PROCEV_LIVE_NOT_RUNNING,  /* switched off, failed, or not started */
    PROCEV_LIVE_LOSS,         /* a loss period is open: snapshots cover this time */
    PROCEV_LIVE_QUERY_OLD,    /* condition 1 */
    PROCEV_LIVE_THREAD_OLD,   /* condition 2 */
    PROCEV_LIVE_NO_CHECK,     /* condition 3: no passing cross-check since the session became the source */
    PROCEV_LIVE_CHECK_OLD,    /* condition 3: the last passing cross-check is too old (a missed snapshot) */
    PROCEV_LIVE_QUERY_NONE,   /* condition 1: no successful query yet since the session started */
    PROCEV_LIVE_THREAD_NONE,  /* condition 2: the thread not seen in ProcessTrace yet since it started */
    PROCEV_LIVE_REASONS
} procev_live_reason;

typedef struct procev_live_in {
    bool running;             /* the session state is running */
    bool complete;            /* no loss period is open (hist_sampler.etw_on) */
    uint64_t query_age_us;    /* since the last successful session query */
    uint64_t thread_age_us;   /* since the consumer thread was last seen inside ProcessTrace */
    uint64_t check_age_us;    /* since the last passing cross-check */
    uint32_t interval_s;      /* the process interval: the larger of the one in force at that
                               * check and the current one */
} procev_live_in;

/* The first condition that fails, in the order of the enum, or PROCEV_LIVE_YES. */
procev_live_reason procev_live(const procev_live_in *in);

/* Condition 3's limit for a process interval: interval + 5 s, in microseconds. */
uint64_t procev_check_window_us(uint32_t interval_s);

/* A short phrase for `source` and the log, e.g. "cross-check too old". Never NULL. */
const char *procev_live_text(procev_live_reason r);

/* complete_through as FILETIME (100 ns): now minus the 5 s margin when live, else 0 (null). */
uint64_t procev_complete_through_100ns(procev_live_reason r, uint64_t now_100ns);

#endif
