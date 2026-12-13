/*
 * procev_live.c - the process-event session's liveness (procev_live.h).
 */
#include "core/procev_live.h"

#include "core/procev_delay.h" /* PROCEV_COMPLETE_MARGIN_US, the 5 s margin */

uint64_t procev_check_window_us(uint32_t interval_s)
{
    return (uint64_t)interval_s * 1000000u + PROCEV_LIVE_CHECK_SLACK_US;
}

procev_live_reason procev_live(const procev_live_in *in)
{
    if (!in->running) return PROCEV_LIVE_NOT_RUNNING;
    if (!in->complete) return PROCEV_LIVE_LOSS;
    if (in->query_age_us == PROCEV_AGE_NEVER) return PROCEV_LIVE_QUERY_NONE;
    if (in->query_age_us > PROCEV_LIVE_WINDOW_US) return PROCEV_LIVE_QUERY_OLD;
    if (in->thread_age_us == PROCEV_AGE_NEVER) return PROCEV_LIVE_THREAD_NONE;
    if (in->thread_age_us > PROCEV_LIVE_WINDOW_US) return PROCEV_LIVE_THREAD_OLD;
    if (in->check_age_us == PROCEV_AGE_NEVER) return PROCEV_LIVE_NO_CHECK;
    if (in->check_age_us > procev_check_window_us(in->interval_s)) return PROCEV_LIVE_CHECK_OLD;
    return PROCEV_LIVE_YES;
}

const char *procev_live_text(procev_live_reason r)
{
    switch (r) {
    case PROCEV_LIVE_YES:
        return "live";
    case PROCEV_LIVE_NOT_RUNNING:
        return "session not running";
    case PROCEV_LIVE_LOSS:
        return "events lost: snapshots cover this time";
    case PROCEV_LIVE_QUERY_OLD:
        return "session query not answered within 15 s";
    case PROCEV_LIVE_THREAD_OLD:
        return "consumer thread not seen in ProcessTrace within 15 s";
    case PROCEV_LIVE_NO_CHECK:
        return "no snapshot cross-check yet";
    case PROCEV_LIVE_CHECK_OLD:
        return "cross-check too old (a snapshot was missed)";
    case PROCEV_LIVE_QUERY_NONE:
        return "session not queried yet since it started";
    case PROCEV_LIVE_THREAD_NONE:
        return "consumer thread not seen in ProcessTrace yet since the session started";
    default:
        return "unknown";
    }
}

uint64_t procev_complete_through_100ns(procev_live_reason r, uint64_t now_100ns)
{
    uint64_t margin = PROCEV_COMPLETE_MARGIN_US * 10u; /* microseconds to 100 ns units */
    if (r != PROCEV_LIVE_YES || now_100ns <= margin) return 0u;
    return now_100ns - margin;
}
