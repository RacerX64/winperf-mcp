/*
 * hist_time.h - the UTC time of a history time (Phase 8, owner 2026-12-03, C1; schema 5). Every
 * ring row is on QPC; its UTC time is the wall clock of the nearest system reading at or before
 * it, plus the QPC difference (at most about 1 s at the 1 Hz readings). So a time keeps what
 * the clock read when its row was written: a later clock correction (4.5-4.86 s after a Fast
 * Startup power-on, COLLECTOR_NOTES 27) no longer moves older rows, and they agree with ETW's
 * exact times and the event log. Order, rates and gaps stay on QPC. Two consequences, in
 * TOOLS.md section 12: across a backward clock change, UTC can repeat inside the
 * `clock_changed` gap; and a bucket across a correction can be a few seconds wider or narrower
 * in UTC than bucket_width_seconds. Pure.
 */
#ifndef WP_CORE_HIST_TIME_H
#define WP_CORE_HIST_TIME_H

#include <stdint.h>

#include "core/hist_ring.h"

/*
 * `axis_qpc` is on a query's axis (ring QPC + shift_qpc, hist_query.h). Before the oldest reading
 * (a period reaching back before the service's start or the boot) the oldest reading is the
 * anchor, counted back from it. With no reading at all: `now_wall` minus the age from
 * `now_axis_qpc`, the v0.7.0 rule.
 */
uint64_t hist_axis_to_wall(const hist_ring *r, uint64_t shift_qpc, uint64_t axis_qpc, uint64_t now_axis_qpc,
                           uint64_t now_wall_100ns);

#endif
