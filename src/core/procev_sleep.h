/*
 * procev_sleep.h - whether a process event's delay spans a sleep or hibernate (Phase 7; owner,
 * 2026-12-03). Pure, unit-tested (tests/test_procev_sleep.c).
 *
 * Why: the delays are measured on QPC, which counts through sleep and hibernate (Microsoft
 * Learn, "Acquiring high-resolution time stamps"). An event that happened just before a Fast
 * Startup shutdown was delivered 49.98 s "late" after the wake (2026-12-03). That says nothing
 * about the 5 s margin, so such an event is counted apart (delayed across a sleep) and kept out
 * of the late count, the over-4 s warning and the delay distributions.
 *
 * How: the unbiased interrupt time leaves sleep and hibernate out (Learn,
 * QueryUnbiasedInterruptTime), QPC does not. So "QPC time minus unbiased time" is the time spent
 * asleep since boot: flat while awake, and it jumps by the length of each sleep. Checked before
 * every drain (on the service loop thread), a jump of more than PROCEV_SLEEP_MIN_US since the
 * previous check means the machine slept between the two checks. An event whose delay overlaps
 * that stretch spans the sleep. Only the latest sleep is kept: a delay that spans an older one
 * also overlaps the latest (the queue is drained after every check).
 */
#ifndef WP_CORE_PROCEV_SLEEP_H
#define WP_CORE_PROCEV_SLEEP_H

#include <stdbool.h>
#include <stdint.h>

#define PROCEV_SLEEP_MIN_US 1000000ull /* asleep-time jump that counts as a sleep: 1 s */

typedef struct procev_sleep_watch {
    bool have;              /* a previous check exists */
    uint64_t last_qpc;      /* the previous check (QPC) */
    int64_t last_asleep_us; /* QPC time minus unbiased time at the previous check */
    bool seen;              /* a sleep was seen since the service started */
    uint64_t from_qpc;      /* the latest sleep lies between these two checks */
    uint64_t to_qpc;
    uint64_t asleep_us;     /* its length */
    uint32_t sleeps;        /* sleeps seen since the service started */
} procev_sleep_watch;

/* One check: QPC now (`freq` ticks a second) and the unbiased interrupt time now (100 ns
 * units, QueryUnbiasedInterruptTime), read together. True if a sleep is seen since the last. */
bool procev_sleep_check(procev_sleep_watch *w, uint64_t qpc, uint64_t freq, uint64_t unbiased_100ns);

/* Does the stretch from QPC `from` to QPC `to` overlap the latest sleep? */
bool procev_sleep_spans(const procev_sleep_watch *w, uint64_t from_qpc, uint64_t to_qpc);

#endif
