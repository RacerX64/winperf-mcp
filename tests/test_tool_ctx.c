/* test_tool_ctx.c - the PDH slot lifecycle: lazy open, keep open, retry wait, reopen. */
#include <string.h>

#include "support/check.h"
#include "support/collector_ops_fake.h"
#include "tools/tool_ctx.h"

static const char *const paths[] = {
    "\\Processor Information(_Total)\\% DPC Time",
    "\\Memory\\Page Reads/sec",
};
#define PATH_COUNT (sizeof paths / sizeof paths[0])

static wp_log quiet_log; /* drops warnings: the reopen test would print 10 000 lines */

static void setup(tool_ctx *ctx)
{
    fake_reset();
    log_init(&quiet_log, LOG_ERROR);
    quiet_log.to_stderr = 0;
    tool_ctx_init(ctx, &collector_ops_fake, &quiet_log);
}

/* Nothing opens at start-up; the first acquire opens; later acquires reuse the set. */
static void test_lazy_open_and_reuse(void)
{
    tool_ctx ctx;
    pdh_set *a = NULL, *b = NULL;
    setup(&ctx);
    CHECK_EQ_INT(fake.open_calls, 0);
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &a) == WP_OK && a != NULL);
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &b) == WP_OK && b == a);
    CHECK_EQ_INT(fake.open_calls, 1);
    CHECK_EQ_INT(ctx.system.opens, 1);
    tool_ctx_close(&ctx);
    CHECK_EQ_INT(fake.close_calls, 1);
    CHECK_EQ_INT(fake.live_sets, 0);
    CHECK_EQ_INT(ctx.system.arena.total_bytes, 0);
    tool_ctx_close(&ctx); /* twice is harmless */
    CHECK_EQ_INT(fake.close_calls, 1);
}

/* A failed open is not retried for PDH_SLOT_RETRY_MS; callers get the stored error. */
static void test_failed_open_waits(void)
{
    tool_ctx ctx;
    pdh_set *s = NULL;
    setup(&ctx);
    fake.fail_open = true;
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_ERR_IO && s == NULL);
    CHECK_EQ_INT(fake.open_calls, 1);
    CHECK_EQ_INT(ctx.system.arena.total_bytes, 0); /* the failed open's memory is gone */

    fake.now_ms += PDH_SLOT_RETRY_MS - 1u;
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_ERR_IO && s == NULL);
    CHECK_EQ_INT(fake.open_calls, 1); /* still waiting: no new attempt */

    fake.fail_open = false;
    fake.now_ms += 1u;
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_OK && s != NULL);
    CHECK_EQ_INT(fake.open_calls, 2);
    CHECK(ctx.system.last_error == WP_OK);
    tool_ctx_close(&ctx);
    CHECK_EQ_INT(fake.live_sets, 0);
}

/* A collect failure closes the set at once and starts the wait. */
static void test_collect_failure_closes(void)
{
    tool_ctx ctx;
    pdh_set *s = NULL;
    setup(&ctx);
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_OK);
    fake.fail_collect = true;
    if (ctx.ops->pdh_collect(s, NULL, NULL) != WP_OK) {
        pdh_slot_failed(&ctx, &ctx.system, WP_ERR_IO);
    }
    CHECK(ctx.system.set == NULL);
    CHECK_EQ_INT(fake.live_sets, 0);
    CHECK_EQ_INT(ctx.system.arena.total_bytes, 0);
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_ERR_IO);
    CHECK_EQ_INT(fake.open_calls, 1);
    tool_ctx_close(&ctx);
}

/*
 * Fail and reopen 5000 times. Each open takes 8 KB of a 256 KiB slot arena, so if a
 * close forgot to free the arena the opens would run out of room after about 30 cycles
 * (test_leak_would_be_caught shows it). Opens and closes must balance at every step.
 */
static void test_slot_reopen_many(void)
{
    tool_ctx ctx;
    pdh_set *s = NULL;
    int i;
    long bad_open = 0, bad_memory = 0, bad_balance = 0;
    setup(&ctx);
    for (i = 0; i < 5000; i++) {
        if (pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) != WP_OK || s == NULL) {
            bad_open++;
        }
        fake.fail_collect = true;
        if (ctx.ops->pdh_collect(s, NULL, NULL) != WP_OK) {
            pdh_slot_failed(&ctx, &ctx.system, WP_ERR_IO);
        }
        fake.fail_collect = false;
        if (ctx.system.arena.total_bytes != 0) {
            bad_memory++;
        }
        if (fake.live_sets != 0 || fake.open_calls != fake.close_calls) {
            bad_balance++;
        }
        fake.now_ms += PDH_SLOT_RETRY_MS; /* the wait is over */
    }
    CHECK_EQ_INT(bad_open, 0);
    CHECK_EQ_INT(bad_memory, 0);
    CHECK_EQ_INT(bad_balance, 0);
    CHECK_EQ_INT(ctx.system.opens, 5000);
    /* the 5001st open still succeeds, with the same cap as the first */
    CHECK(pdh_slot_acquire(&ctx, &ctx.system, paths, PATH_COUNT, &s) == WP_OK && s != NULL);
    CHECK(ctx.system.arena.cap_bytes == PDH_SLOT_ARENA_CAP);
    tool_ctx_close(&ctx);
    CHECK_EQ_INT(fake.live_sets, 0);
}

/* The control case: one arena shared across reopens, never freed, does run out. This
 * proves the test above would catch a leak rather than pass by accident. */
static void test_leak_would_be_caught(void)
{
    arena shared;
    pdh_set *s = NULL;
    int opens = 0;
    fake_reset();
    arena_init(&shared, PDH_SLOT_ARENA_CAP);
    while (opens < 5000 && collector_ops_fake.pdh_open(&shared, paths, PATH_COUNT, &s) == WP_OK) {
        collector_ops_fake.pdh_close(s);
        opens++;
    }
    CHECK(opens < 5000);
    arena_free(&shared);
}

int main(void)
{
    test_lazy_open_and_reuse();
    test_failed_open_waits();
    test_collect_failure_closes();
    test_slot_reopen_many();
    test_leak_would_be_caught();
    return CHECK_DONE();
}
