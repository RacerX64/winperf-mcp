/*
 * hist_etw.h - process events from the ETW session into the history ring (Phase 7, D20,
 * build\p7-design.md 2.3). Pure: the service hands over each parsed event with its QPC
 * timestamp, the session's state and any sign of loss; tests hand over made-up ones.
 *
 * Rows. One per process (C3: 16 384 rows; measured, they hold about 2 hours at idle and about
 * 3.2 minutes of a heavy build, COLLECTOR_NOTES 23; `history` states the reach): a start writes a
 * row with the exact start (the event's QPC time, CreateTime) and the parent (pid, and its name
 * when the last snapshot or a recent row has it); its exit completes that row (exit time, exit
 * code) when its start is among the last HIST_ETW_RECENT ETW rows, otherwise it writes an
 * exit-only row. `history` merges rows of one process by identity (pid + create time).
 *
 * Source. The session is the complete source of starts and exits while it runs and nothing is
 * lost; the snapshots then write none. Every other time is a period in the ring (`pev`), and
 * the snapshots cover it:
 *   DISABLED  switched off (a choice, not a loss);
 *   FAILED    could not start, or died, with the Windows error;
 *   LOSS      running, but events were lost: an ETW lost notice, our queue full, an event
 *             version we do not read, a malformed event, the session's own lost counters
 *             rising, or a snapshot seeing a start the session never delivered. It closes at
 *             the first snapshot after a whole snapshot interval without any of those.
 * Around a change of source, for two snapshots, each side checks for the other's row before
 * writing, so no process is counted twice.
 */
#ifndef WP_CORE_HIST_ETW_H
#define WP_CORE_HIST_ETW_H

#include <stdbool.h>
#include <stdint.h>

#include "core/hist_sampler.h"
#include "core/proc_delta.h"
#include "core/procev_parse.h"

/* The session's state, as the service's controller has it (core/procev_ctl.h). */
typedef enum hist_etw_state { HIST_ETW_RUNNING = 0, HIST_ETW_DISABLED, HIST_ETW_FAILED } hist_etw_state;

/* Any time the state may have changed (a no-op when it has not): opens or closes the periods.
 * `error` is the Windows error for FAILED; qpc and wall are now. */
void hist_etw_set_state(hist_sampler *s, hist_etw_state state, uint32_t error, uint64_t qpc, uint64_t wall_100ns);

/* Evidence of loss while running: `why` is one HIST_LOSS_* bit, `count` how many were lost (at
 * least). Opens a LOSS period, or adds to the open one. */
void hist_etw_loss(hist_sampler *s, uint8_t why, uint32_t count, uint64_t qpc, uint64_t wall_100ns);

/* A start (id 1) or stop (id 2) at a version with no table: a loss (HIST_LOSS_UNSUPPORTED, one
 * event) whose period also names the event and its version, so `history` can say "start (id 1)
 * version 5: not read" for that time. Other ids are ignored. */
void hist_etw_unread(hist_sampler *s, uint16_t id, uint8_t version, uint64_t qpc, uint64_t wall_100ns);

/* A parsed start or stop, with its timestamp (QPC, the ring's clock). Other kinds are ignored. */
void hist_etw_event(hist_sampler *s, const procev_event *ev, uint64_t ts_qpc);

/* For hist_sampler.c at each snapshot, before it writes events: the cross-check (a start the
 * snapshot saw, created since the session became the source and at least HIST_ETW_SETTLE_100NS
 * before the snapshot, must have its ETW row; younger ones are checked at the next snapshot),
 * and the close of a LOSS period after a whole interval without loss. */
void hist_etw_snapshot(hist_sampler *s, const proc_snapshot *now, const proc_delta *d);

/* For hist_sampler.c: true if an ETW row already holds this process's start (HIST_EV_STARTED)
 * or exit (HIST_EV_EXITED). */
bool hist_etw_recorded(const hist_sampler *s, hist_event_kind kind, uint32_t pid, uint64_t create_100ns);

/* Events arrive up to 3.0 s late (measured, D20): a start younger than this at a snapshot is not
 * expected to be delivered yet. 5 s, as complete_through_utc. */
#define HIST_ETW_SETTLE_100NS (5ull * 10000000ull)

#endif
