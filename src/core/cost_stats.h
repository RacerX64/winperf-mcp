/*
 * cost_stats.h - summarise a list of measured costs (cycles or microseconds): minimum,
 * median, 95th and 99th percentile, maximum and mean.
 *
 * Pure C, no Windows calls, unit-tested (tests/test_cost_stats.c). Used by
 * `--dump sampler` to report what one sampler tick costs (design section 8.3).
 *
 * A percentile here is the "nearest rank" one: sort the n values, and the p-th percentile
 * is the value at position ceil(p/100 * n), counting from 1. It is always one of the
 * measured values, never an interpolation between two.
 */
#ifndef WP_CORE_COST_STATS_H
#define WP_CORE_COST_STATS_H

#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

typedef struct cost_summary {
    size_t count;
    uint64_t min;
    uint64_t p50;   /* the median */
    uint64_t p95;
    uint64_t p99;
    uint64_t max;
    double mean;
} cost_summary;

/*
 * Summarise `values[0..n-1]`. The input is not changed: a sorted copy is made in `a`.
 * n == 0 gives an all-zero summary and WP_OK. WP_ERR_NOMEM if the arena is full.
 */
wp_status cost_stats_summarize(const uint64_t *values, size_t n, arena *a, cost_summary *out);

/* The nearest-rank percentile `pct` (1-100) of an already sorted list; 0 if n == 0. */
uint64_t cost_stats_percentile(const uint64_t *sorted, size_t n, unsigned pct);

#endif
