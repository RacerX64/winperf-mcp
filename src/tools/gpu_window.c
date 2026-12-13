/* gpu_window.c - see gpu_window.h. */
#include "tools/gpu_window.h"

#include <string.h>

void gpu_window_begin(tool_ctx *ctx, gpu_window *w)
{
    memset(w, 0, sizeof *w);
    w->status = pdh_slot_acquire(ctx, &ctx->gpu, gpu_counter_paths, GC_COUNT, &w->set);
    if (w->set != NULL && (w->status = ctx->ops->pdh_collect(w->set, NULL, NULL)) != WP_OK) {
        pdh_slot_failed(ctx, &ctx->gpu, w->status);
        w->set = NULL;
    }
}

wp_status gpu_window_end(tool_ctx *ctx, arena *a, gpu_window *w)
{
    wp_status st;
    if (w->set == NULL) {
        return WP_OK;
    }
    st = ctx->ops->pdh_collect(w->set, NULL, NULL);
    if (st == WP_OK) {
        st = ctx->ops->pdh_read(w->set, a, w->results);
    }
    if (st == WP_ERR_NOMEM) {
        return st;
    }
    if (st != WP_OK) {
        pdh_slot_failed(ctx, &ctx->gpu, st);
        w->set = NULL;
        w->status = st;
        return WP_OK;
    }
    w->summary = arena_alloc(a, sizeof *w->summary); /* about 17 KB: not on the stack */
    if (w->summary == NULL) {
        return WP_ERR_NOMEM;
    }
    st = gpu_summarize(w->results, a, w->summary);
    if (st != WP_OK) {
        w->summary = NULL;
        if (st == WP_ERR_NOMEM) {
            return st;
        }
        w->status = st;
    }
    return WP_OK;
}
