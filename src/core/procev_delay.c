/*
 * procev_delay.c - see procev_delay.h.
 */
#include "core/procev_delay.h"

uint64_t procev_ticks_us(uint64_t from_qpc, uint64_t to_qpc, uint64_t freq)
{
    uint64_t ticks;
    if (freq == 0u || to_qpc <= from_qpc) {
        return 0u;
    }
    ticks = to_qpc - from_qpc;
    /* ticks * 1e6 / freq without overflow: whole seconds first, then the remainder. */
    return (ticks / freq) * 1000000u + (ticks % freq) * 1000000u / freq;
}

bool procev_delay_add(procev_delay *d, uint64_t us)
{
    uint64_t bin = us / PROCEV_DELAY_BIN_US;
    d->n++;
    d->bins[bin < PROCEV_DELAY_BINS ? bin : PROCEV_DELAY_BINS - 1u]++;
    if (us > d->max_us) d->max_us = us;
    if (us > PROCEV_WARN_DELAY_US) d->over_warn++;
    if (us > PROCEV_COMPLETE_MARGIN_US) {
        d->late++;
        return true;
    }
    return false;
}

uint64_t procev_delay_pct(const procev_delay *d, uint32_t pct)
{
    /* The rank of the value wanted, counted from 1: ceil(n * pct / 100). */
    uint64_t want, seen = 0;
    uint32_t i;
    if (d->n == 0u || pct == 0u) {
        return 0u;
    }
    if (pct > 100u) pct = 100u;
    want = (d->n * pct + 99u) / 100u;
    for (i = 0; i < PROCEV_DELAY_BINS; i++) {
        seen += d->bins[i];
        if (seen >= want) {
            uint64_t edge = (uint64_t)(i + 1u) * PROCEV_DELAY_BIN_US;
            return i + 1u < PROCEV_DELAY_BINS && edge < d->max_us ? edge : d->max_us;
        }
    }
    return d->max_us;
}
