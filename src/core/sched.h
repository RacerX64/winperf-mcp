/*
 * sched.h - the one rule for periodic work in the service: the next due time is counted from
 * the previous DUE time, never from the moment the work actually ran. Pure; tests in
 * tests/test_sched.c.
 *
 * Why: the loop wakes a little early or late every time. Counting from "now" lets that
 * lateness add up (Phase 6: a 10 s snapshot interval came out as 10.5 s), and a job that is
 * due a moment after a wake waits a whole extra period (Phase 7: the 1 s drain ran 2 s apart).
 * Counting from the due time keeps every job on a fixed grid: start, start + period, ...
 *
 * After a stall (a long tool call, a sleep, a debugger) the job runs ONCE and the next due
 * time is the first grid point after now: no burst of "missed" runs to catch up.
 *
 * Times are plain numbers in one unit (microseconds or milliseconds); the caller picks the
 * clock. `period` must be above 0.
 */
#ifndef WP_CORE_SCHED_H
#define WP_CORE_SCHED_H

#include <stdbool.h>
#include <stdint.h>

/* The first grid point (due + k * period, k >= 0) that is after `now`. When `now` is before
 * `due`, that is `due` itself: the job is not due yet and its time does not move. */
uint64_t sched_after(uint64_t due, uint64_t period, uint64_t now);

/*
 * The usual way to use it, once per wake:
 *     if (sched_take(&next_tick, PERIOD, now)) { ...do the work... }
 * Returns false (and leaves *due alone) while now < *due. Otherwise moves *due to
 * sched_after(*due, period, now) and returns true: the caller runs the work once.
 * `*due` is a pointer so the function can change the caller's variable.
 */
bool sched_take(uint64_t *due, uint64_t period, uint64_t now);

#endif
