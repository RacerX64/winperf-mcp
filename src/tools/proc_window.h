/*
 * proc_window.h - two process snapshots `seconds` apart and their rates, for the Phase 5
 * tools that join a list (services, startup entries, WMI hosts) to what those processes
 * are doing now. Pure: Windows is reached through ctx->ops.
 */
#ifndef WP_TOOLS_PROC_WINDOW_H
#define WP_TOOLS_PROC_WINDOW_H

#include <stdint.h>

#include "core/proc_delta.h"
#include "tools/tool_ctx.h"

typedef struct proc_window {
    proc_snapshot before, after;
    proc_delta delta;
    uint64_t window_ms;      /* measured (QPC), for window_ms_actual */
} proc_window;

/* Take the window. A failed snapshot is returned as its status (the caller turns it into a
 * degraded[] entry and carries on without process figures). */
wp_status proc_window_take(tool_ctx *ctx, arena *a, uint32_t seconds, proc_window *w);

/* The rate of `pid` in the second snapshot, or NULL if it is not running. */
const proc_rate *proc_window_find(const proc_window *w, uint32_t pid);

/* The process with this pid in the second snapshot, if it was created before `filetime`
 * (FILETIME, UTC): the event that named the pid came from this process, not from an older
 * one whose pid was reused. NULL otherwise. */
const proc_entry *proc_window_owner_at(const proc_window *w, uint32_t pid, uint64_t filetime);

#endif
