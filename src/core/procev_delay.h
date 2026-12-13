/*
 * procev_delay.h - how late the process-event session's events are (Phase 7, D20). Pure,
 * unit-tested (tests/test_procev_delay.c).
 *
 * `history` says its process events are complete up to complete_through_utc = now - 5 s (owner,
 * 2026-12-01). Each event carries three times on one clock (QPC):
 *   ts   when it happened (the kernel's timestamp);
 *   enq  when the ETW thread put it in our queue (read in the callback);
 *   now  when the service thread drained it.
 * ETW's delivery delay is enq - ts: that part we cannot shorten. The queue wait is now - enq:
 * ours, at most about a second between drains, and nothing at all for a `history` call, which
 * drains the queue first (owner, 2026-12-02). So an event is **late** when ETW's own delay is
 * over the 5 s margin: an answer that already called its time complete could have missed it. A
 * delay over 4 s is counted too; either brings a proposed margin to the owner before 5 s changes.
 *
 * Each delay goes into a distribution (10 ms bins up to 10.24 s, the last bin holding anything
 * longer) so the 10-minute line can give the median, the 99th percentile and the maximum.
 */
#ifndef WP_CORE_PROCEV_DELAY_H
#define WP_CORE_PROCEV_DELAY_H

#include <stdbool.h>
#include <stdint.h>

#define PROCEV_COMPLETE_MARGIN_US 5000000ull /* complete_through_utc = now - this */
#define PROCEV_WARN_DELAY_US 4000000ull      /* a delay above this is reported to the owner */
#define PROCEV_DELAY_BIN_US 10000u           /* 10 ms */
#define PROCEV_DELAY_BINS 1024u              /* 10.24 s */

typedef struct procev_delay {
    uint64_t n;           /* delays added */
    uint64_t over_warn;   /* above PROCEV_WARN_DELAY_US */
    uint64_t late;        /* above PROCEV_COMPLETE_MARGIN_US */
    uint64_t max_us;
    uint32_t bins[PROCEV_DELAY_BINS];
} procev_delay;

/* Microseconds from QPC `from` to QPC `to` (`freq` ticks a second); 0 if `to` is not later or
 * `freq` is 0. Exact for any 64-bit tick values (no overflow in ticks x 1e6). */
uint64_t procev_ticks_us(uint64_t from_qpc, uint64_t to_qpc, uint64_t freq);

/* Add one delay. Returns true if it is over the 5 s margin. */
bool procev_delay_add(procev_delay *d, uint64_t us);

/* The `pct`th percentile (1-100) of the delays added, to the bin: the upper edge of the bin it
 * falls in, never above the maximum seen. 0 if none were added. */
uint64_t procev_delay_pct(const procev_delay *d, uint32_t pct);

#endif
