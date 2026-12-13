/*
 * tool_ctx.c - see tool_ctx.h. Pure: everything Windows-specific goes through ctx->ops,
 * so tests/test_tool_ctx.c runs this file against a fake with a fake clock.
 */
#include "tools/tool_ctx.h"

#include <stdio.h>
#include <string.h>

static void slot_init(pdh_slot *slot, const char *name)
{
    memset(slot, 0, sizeof *slot);
    slot->name = name;
    slot->last_error = WP_OK;
    arena_init(&slot->arena, PDH_SLOT_ARENA_CAP);
}

bool tool_ctx_foreground_pid(const tool_ctx *ctx, uint32_t *pid, const char **why)
{
    *pid = 0;
    *why = NULL;
    switch (ctx->foreground_source) {
    case FG_FROM_OPS:
        *pid = ctx->ops->foreground_pid();
        return true;
    case FG_FROM_CALLER:
        *pid = ctx->caller_foreground_pid;
        return true;
    case FG_CALLER_INVALID:
        *why = "the front-end sent an invalid foreground window pid";
        return false;
    default:
        *why = "the front-end sent no foreground window pid";
        return false;
    }
}

bool tool_ctx_may_open(const tool_ctx *ctx, uint32_t session)
{
    return !ctx->limit_sessions || session == 0u || session == ctx->caller_session;
}

void tool_ctx_init(tool_ctx *ctx, const collector_ops *ops, wp_log *log)
{
    size_t i;
    memset(ctx, 0, sizeof *ctx);
    ctx->ops = ops;
    ctx->log = log;
    slot_init(&ctx->system, "system");
    slot_init(&ctx->gpu, "gpu");
    slot_init(&ctx->cores, "cores");
    slot_init(&ctx->disks, "disks");
    for (i = 0; i < GPU_VENDOR_SLOTS; i++) {
        arena_init(&ctx->gpu_vendors[i].arena, GPU_VENDOR_ARENA_CAP);
    }
}

void pdh_slot_close(tool_ctx *ctx, pdh_slot *slot)
{
    if (slot->set != NULL) {
        ctx->ops->pdh_close(slot->set);
        slot->set = NULL;
        slot->closes++;
    }
    /* Everything the set used (its struct, the wide copies of its paths) came from this
     * arena, so one call releases it all, whether or not the open had succeeded. */
    arena_free(&slot->arena);
}

void tool_ctx_close(tool_ctx *ctx)
{
    size_t i;
    if (ctx->ops != NULL) {
        pdh_slot_close(ctx, &ctx->system);
        pdh_slot_close(ctx, &ctx->gpu);
        pdh_slot_close(ctx, &ctx->cores);
        pdh_slot_close(ctx, &ctx->disks);
    }
    for (i = 0; i < GPU_VENDOR_SLOTS; i++) {
        gpu_vendor_slot *v = &ctx->gpu_vendors[i];
        if (v->ops != NULL && v->state != NULL) {
            v->ops->close(v->state);
        }
        v->state = NULL;
        arena_free(&v->arena);
    }
}

void *gpu_vendor_acquire(tool_ctx *ctx, const gpu_vendor_ops *ops, const char **why)
{
    gpu_vendor_slot *v = NULL;
    size_t i;

    for (i = 0; i < GPU_VENDOR_SLOTS && v == NULL; i++) {
        if (ctx->gpu_vendors[i].ops == ops || ctx->gpu_vendors[i].ops == NULL) {
            v = &ctx->gpu_vendors[i]; /* this library's slot, or the first free one */
        }
    }
    if (v == NULL) {
        *why = "more vendor libraries than the server keeps open";
        return NULL;
    }
    v->ops = ops;
    if (v->state != NULL) {
        return v->state;
    }
    if (v->why[0] != '\0' && ctx->ops->now_ms() < v->retry_after_ms) {
        *why = v->why; /* failed recently: do not pay the load again yet */
        return NULL;
    }
    arena_free(&v->arena); /* whatever an earlier failed open left */
    if (!ops->open(&v->arena, &v->state, v->why, sizeof v->why)) {
        v->state = NULL;
        if (v->why[0] == '\0') {
            (void)snprintf(v->why, sizeof v->why, "%s did not open", ops->source);
        }
        v->retry_after_ms = ctx->ops->now_ms() + PDH_SLOT_RETRY_MS;
        log_msg(ctx->log, LOG_WARN, "GPU vendor %s: %s; next attempt in %u s", ops->source, v->why,
                (unsigned)(PDH_SLOT_RETRY_MS / 1000u));
        *why = v->why;
        return NULL;
    }
    v->why[0] = '\0';
    return v->state;
}

static void schedule_retry(tool_ctx *ctx, pdh_slot *slot, wp_status why)
{
    uint64_t now = ctx->ops->now_ms();
    slot->last_error = why;
    slot->retry_after_ms = now + PDH_SLOT_RETRY_MS;
}

wp_status pdh_slot_acquire(tool_ctx *ctx, pdh_slot *slot, const char *const *paths, size_t count,
                           pdh_set **out)
{
    wp_status st;
    pdh_set *set = NULL;

    *out = NULL;
    if (slot->set != NULL) {
        *out = slot->set;
        return WP_OK;
    }
    if (slot->last_error != WP_OK && ctx->ops->now_ms() < slot->retry_after_ms) {
        return slot->last_error; /* failed recently: do not pay the open cost again yet */
    }

    slot->open_attempts++;
    st = ctx->ops->pdh_open(&slot->arena, paths, count, &set);
    if (st != WP_OK || set == NULL) {
        if (set != NULL) {
            ctx->ops->pdh_close(set);
        }
        arena_free(&slot->arena); /* whatever the failed open allocated */
        if (st == WP_OK) {
            st = WP_ERR_IO;
        }
        schedule_retry(ctx, slot, st);
        log_msg(ctx->log, LOG_WARN, "PDH %s set: open failed (%s); next attempt in %u s",
                slot->name, wp_status_name(st), (unsigned)(PDH_SLOT_RETRY_MS / 1000u));
        return st;
    }
    slot->set = set;
    slot->opens++;
    slot->last_error = WP_OK;
    if (slot->opens > 1u) {
        log_msg(ctx->log, LOG_INFO, "PDH %s set: reopened (open %u)", slot->name, (unsigned)slot->opens);
    }
    *out = set;
    return WP_OK;
}

void pdh_slot_failed(tool_ctx *ctx, pdh_slot *slot, wp_status why)
{
    pdh_slot_close(ctx, slot);
    if (why == WP_OK) {
        why = WP_ERR_IO;
    }
    schedule_retry(ctx, slot, why);
    log_msg(ctx->log, LOG_WARN, "PDH %s set: failed (%s); closed, next attempt in %u s",
            slot->name, wp_status_name(why), (unsigned)(PDH_SLOT_RETRY_MS / 1000u));
}

bool tool_ctx_vendor_loaded(const tool_ctx *ctx)
{
    size_t i;
    for (i = 0; i < GPU_VENDOR_SLOTS; i++) {
        if (ctx->gpu_vendors[i].ops != NULL && ctx->gpu_vendors[i].state != NULL) {
            return true;
        }
    }
    return false;
}
