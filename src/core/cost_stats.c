/*
 * cost_stats.c - see cost_stats.h.
 */
#include "core/cost_stats.h"

#include <stdlib.h>
#include <string.h>

static int cmp_u64(const void *pa, const void *pb)
{
    uint64_t a = *(const uint64_t *)pa;
    uint64_t b = *(const uint64_t *)pb;
    return a < b ? -1 : (a > b ? 1 : 0);
}

uint64_t cost_stats_percentile(const uint64_t *sorted, size_t n, unsigned pct)
{
    size_t rank;
    if (n == 0) {
        return 0;
    }
    if (pct > 100u) {
        pct = 100u;
    }
    /* ceil(pct * n / 100) without floating point; at least rank 1 */
    rank = ((size_t)pct * n + 99u) / 100u;
    if (rank == 0) {
        rank = 1;
    }
    return sorted[rank - 1u];
}

wp_status cost_stats_summarize(const uint64_t *values, size_t n, arena *a, cost_summary *out)
{
    uint64_t *copy;
    double sum = 0.0;
    size_t i;

    memset(out, 0, sizeof *out);
    if (n == 0) {
        return WP_OK;
    }
    if (n > SIZE_MAX / sizeof copy[0]) {
        return WP_ERR_NOMEM;
    }
    copy = arena_alloc(a, n * sizeof copy[0]);
    if (copy == NULL) {
        return WP_ERR_NOMEM;
    }
    memcpy(copy, values, n * sizeof copy[0]);
    qsort(copy, n, sizeof copy[0], cmp_u64);
    for (i = 0; i < n; i++) {
        sum += (double)copy[i];
    }
    out->count = n;
    out->min = copy[0];
    out->max = copy[n - 1u];
    out->p50 = cost_stats_percentile(copy, n, 50);
    out->p95 = cost_stats_percentile(copy, n, 95);
    out->p99 = cost_stats_percentile(copy, n, 99);
    out->mean = sum / (double)n;
    return WP_OK;
}
