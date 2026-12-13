/* proc_window.c - see proc_window.h. */
#include "tools/proc_window.h"

#include <string.h>

wp_status proc_window_take(tool_ctx *ctx, arena *a, uint32_t seconds, proc_window *w)
{
    wp_status st;
    memset(w, 0, sizeof *w);
    if ((st = ctx->ops->proc_snapshot(a, &w->before)) != WP_OK) {
        return st;
    }
    ctx->ops->sleep_ms(seconds * 1000u);
    if ((st = ctx->ops->proc_snapshot(a, &w->after)) != WP_OK) {
        return st;
    }
    if ((st = proc_delta_compute(&w->before, &w->after, a, &w->delta)) != WP_OK) {
        return st;
    }
    w->window_ms = (w->delta.window_100ns + 5000u) / 10000u;
    return WP_OK;
}

const proc_rate *proc_window_find(const proc_window *w, uint32_t pid)
{
    size_t i;
    for (i = 0; i < w->delta.rate_count; i++) {
        if (w->delta.rates[i].proc->pid == pid) {
            return &w->delta.rates[i];
        }
    }
    return NULL;
}

const proc_entry *proc_window_owner_at(const proc_window *w, uint32_t pid, uint64_t filetime)
{
    const proc_rate *r = proc_window_find(w, pid);
    return r != NULL && r->proc->create_time_100ns <= filetime ? r->proc : NULL;
}
