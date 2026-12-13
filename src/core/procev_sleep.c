/*
 * procev_sleep.c - see procev_sleep.h.
 */
#include "core/procev_sleep.h"

#include "core/procev_delay.h" /* procev_ticks_us */

bool procev_sleep_check(procev_sleep_watch *w, uint64_t qpc, uint64_t freq, uint64_t unbiased_100ns)
{
    /* Both clocks start near zero at boot, so the difference is small and may be either sign:
     * a signed 64-bit number holds it (int64_t: the same size as uint64_t, but can be negative). */
    int64_t asleep_us = (int64_t)procev_ticks_us(0u, qpc, freq) - (int64_t)(unbiased_100ns / 10u);
    bool slept = false;
    if (w->have && qpc > w->last_qpc && asleep_us - w->last_asleep_us > (int64_t)PROCEV_SLEEP_MIN_US) {
        w->seen = true;
        w->from_qpc = w->last_qpc;
        w->to_qpc = qpc;
        w->asleep_us = (uint64_t)(asleep_us - w->last_asleep_us);
        w->sleeps++;
        slept = true;
    }
    w->have = true;
    w->last_qpc = qpc;
    w->last_asleep_us = asleep_us;
    return slept;
}

bool procev_sleep_spans(const procev_sleep_watch *w, uint64_t from_qpc, uint64_t to_qpc)
{
    return w->seen && from_qpc < w->to_qpc && to_qpc > w->from_qpc;
}
