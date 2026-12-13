/*
 * svc_pending.h - the requests the SCM handler leaves for the service thread (D18): one 32-bit
 * word of flags, nothing else. Pure (core/atomic32.h, no Windows headers), so the test can run
 * it with real threads (tests/test_svc_pending.c).
 *
 * The handler ORs a flag in and returns; the service thread takes the whole word, setting it to
 * 0, in one step, and acts on what it found. A request is a BIT, not a count: any number of the
 * same request made before the thread takes the word is one request. That is the owner's rule for
 * reloads (2026-12-01): reloads that arrive while one is being handled collapse into exactly one
 * re-read afterwards. Taking the word BEFORE doing the work is what makes "afterwards" true: a
 * request made during the work sets the bit again, for the next take.
 */
#ifndef WP_SVC_PENDING_H
#define WP_SVC_PENDING_H

#include <stdint.h>

#include "core/atomic32.h"

#define SVC_PEND_STOP 0x01u
#define SVC_PEND_SUSPEND 0x02u
#define SVC_PEND_RESUME 0x04u
#define SVC_PEND_TIME 0x08u
#define SVC_PEND_SESSION 0x10u
#define SVC_PEND_RELOAD 0x20u /* control code SVC_CONTROL_RELOAD: re-read ProcessEvents (D20) */

/* The user-defined control code (Learn: 128-255) that asks for SVC_PEND_RELOAD. It means only
 * "reload the ProcessEvents parameter" (COLLECTOR_NOTES 21). */
#define SVC_CONTROL_RELOAD 200u

/* The handler: add `flag` to the word. */
static WP_INLINE void svc_pending_set(volatile uint32_t *word, uint32_t flag)
{
    (void)wp_fetch_or_u32(word, flag);
}

/* The service thread: every flag set since the last take, and the word cleared. */
static WP_INLINE uint32_t svc_pending_take(volatile uint32_t *word)
{
    return wp_exchange_u32(word, 0u);
}

#endif
