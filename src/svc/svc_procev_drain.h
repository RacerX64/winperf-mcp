/*
 * svc_procev_drain.h - the service-thread half of svc_procev_win.c that takes what the ETW
 * thread queued (split out to keep each file short): counting, writing events and losses into
 * the history ring (core/hist_etw.h), keeping the ring's periods in step with the session's
 * state, and the 10-minute clause. Internal to the svc_procev*_win.c files.
 */
#ifndef WP_SVC_PROCEV_DRAIN_H
#define WP_SVC_PROCEV_DRAIN_H

#include <stdint.h>

#include "svc/svc_procev.h"

/* Take everything queued: count it, write starts and stops into the ring, note any loss; the
 * service thread's own cost goes into `budget` (may be NULL). */
void svc_procev_drain(svc_procev *p, wp_log *log, hist_budget *budget);

/* Check for a sleep or hibernate since the last check (core/procev_sleep.h): before every drain,
 * and every tick even while the session is off, so the stretch it marks stays short. */
void svc_procev_watch_sleep(svc_procev *p, wp_log *log);

/* Bring the ring's periods in line with the controller's state (a no-op if unchanged). */
void svc_procev_sync(svc_procev *p);

/* Evidence of loss (`why`: one HIST_LOSS_* bit) into the ring. */
void svc_procev_note_loss(svc_procev *p, uint8_t why, uint64_t count);

#endif
