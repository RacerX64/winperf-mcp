/* test_cost_stats.c - nearest-rank percentiles and the summary used by --dump sampler. */
#include <math.h>

#include "core/cost_stats.h"
#include "support/check.h"

static void test_empty(void)
{
    arena a;
    cost_summary s;
    arena_init(&a, 1u << 20);
    CHECK(cost_stats_summarize(NULL, 0, &a, &s) == WP_OK);
    CHECK(s.count == 0 && s.min == 0 && s.max == 0 && s.mean == 0.0);
    CHECK(cost_stats_percentile(NULL, 0, 50) == 0);
    arena_free(&a);
}

/* 1..100 in reverse order: p50 is 50, p95 is 95, p99 is 99 (nearest rank). */
static void test_hundred(void)
{
    uint64_t v[100];
    arena a;
    cost_summary s;
    size_t i;
    for (i = 0; i < 100; i++) {
        v[i] = 100u - i;
    }
    arena_init(&a, 1u << 20);
    CHECK(cost_stats_summarize(v, 100, &a, &s) == WP_OK);
    CHECK_EQ_INT(s.count, 100);
    CHECK_EQ_INT(s.min, 1);
    CHECK_EQ_INT(s.max, 100);
    CHECK_EQ_INT(s.p50, 50);
    CHECK_EQ_INT(s.p95, 95);
    CHECK_EQ_INT(s.p99, 99);
    CHECK(fabs(s.mean - 50.5) < 1e-9);
    CHECK_EQ_INT(v[0], 100); /* the input is left unsorted */
    arena_free(&a);
}

/* A few values: ranks round up, so p50 of 3 values is the 2nd, p99 the 3rd. */
static void test_small(void)
{
    uint64_t v[3] = {30, 10, 20};
    arena a;
    cost_summary s;
    arena_init(&a, 1u << 20);
    CHECK(cost_stats_summarize(v, 3, &a, &s) == WP_OK);
    CHECK_EQ_INT(s.p50, 20);
    CHECK_EQ_INT(s.p95, 30);
    CHECK_EQ_INT(s.p99, 30);
    CHECK(cost_stats_summarize(v, 1, &a, &s) == WP_OK);
    CHECK_EQ_INT(s.min, 30);
    CHECK_EQ_INT(s.p50, 30);
    CHECK_EQ_INT(s.max, 30);
    arena_free(&a);
}

/* An arena too small for the sorted copy fails cleanly. */
static void test_nomem(void)
{
    uint64_t v[1000] = {0};
    arena a;
    cost_summary s;
    arena_init(&a, 1024);
    CHECK(cost_stats_summarize(v, 1000, &a, &s) == WP_ERR_NOMEM);
    arena_free(&a);
}

int main(void)
{
    test_empty();
    test_hundred();
    test_small();
    test_nomem();
    return CHECK_DONE();
}
