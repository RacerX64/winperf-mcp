/*
 * pd_threads.c - process_detail's "threads" section (docs/TOOLS.md section 3): the busiest
 * threads over the window with their state and wait reason, and, opt-in, the module each
 * started in. Moved out of process_detail.c unchanged in Phase 4 (file size).
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/proc_delta.h"
#include "core/proc_info.h"
#include "core/text.h"
#include "tools/pd_parts.h"
#include "tools/proc_facts.h"
#include "tools/proc_rows.h"

#define WIN32_ACCESS_DENIED 5u /* for the start_module reason */

/* ---- threads ------------------------------------------------------------------------- */

/* Busiest first; unknown rates last; ties by tid. */
static int cmp_thread_rate(const void *x, const void *y)
{
    const thread_rate *a = x;
    const thread_rate *b = y;
    if (a->known != b->known) {
        return a->known ? -1 : 1;
    }
    if (a->known && a->cpu_pct_of_one_core != b->cpu_pct_of_one_core) {
        return a->cpu_pct_of_one_core > b->cpu_pct_of_one_core ? -1 : 1;
    }
    return a->thread->tid < b->thread->tid ? -1 : (a->thread->tid > b->thread->tid ? 1 : 0);
}

static bool add_code_name(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *name,
                          uint32_t code)
{
    char buf[24];
    if (name == NULL) {
        (void)snprintf(buf, sizeof buf, "code %u", (unsigned)code);
        name = buf;
    }
    return yyjson_mut_obj_add_strcpy(doc, o, key, name);
}

/* One degraded entry summing up the threads whose start module was not found. */
static wp_status modules_degraded(envelope *env, tool_call *call, const thread_module *m, size_t n)
{
    size_t failed = 0, i, first = n;
    char reason[200];
    for (i = 0; i < n; i++) {
        if (m[i].stage != PI_STAGE_DONE) {
            if (failed++ == 0) {
                first = i;
            }
        }
    }
    if (failed == 0) {
        return WP_OK;
    }
    if (m[first].error == PI_OPEN_WITHHELD) {
        (void)snprintf(reason, sizeof reason, "%zu of %zu threads: another user's session; not revealed by the service",
                       failed, n);
    } else if (m[first].stage == PI_STAGE_START_ADDRESS) {
        (void)snprintf(reason, sizeof reason, "%zu of %zu threads: %s failed (NTSTATUS 0x%08" PRIX32 ")", failed, n,
                       pi_stage_name(m[first].stage), m[first].error);
    } else if (m[first].stage == PI_STAGE_UNAVAILABLE) {
        (void)snprintf(reason, sizeof reason, "%zu of %zu threads: %s", failed, n, pi_stage_name(m[first].stage));
    } else {
        (void)snprintf(reason, sizeof reason, "%zu of %zu threads: %s %s (Win32 error %u)", failed, n,
                       pi_stage_name(m[first].stage),
                       m[first].error == WIN32_ACCESS_DENIED ? "refused: access denied" : "failed",
                       (unsigned)m[first].error);
    }
    return envelope_degraded(env, call, "start_module", reason);
}

wp_status pd_add_threads(tool_call *call, envelope *env, tool_ctx *ctx, const proc_snapshot *before,
                         const proc_snapshot *after, const proc_delta *d, const proc_rate *r,
                         uint32_t top_threads, bool with_modules)
{
    thread_rate *tr = NULL;
    thread_module *mods = NULL;
    size_t n = 0, shown, i;
    yyjson_mut_val *arr;
    wp_status st;

    if ((st = proc_thread_rates(before, after, d, r, call->arena, &tr, &n)) != WP_OK) {
        return st;
    }
    if (n > 1) {
        qsort(tr, n, sizeof tr[0], cmp_thread_rate);
    }
    shown = n < top_threads ? n : top_threads; /* not truncation: thread_count says how many */
    if (with_modules && shown > 0) {
        mods = arena_alloc(call->arena, shown * sizeof mods[0]);
        if (mods == NULL) {
            return WP_ERR_NOMEM;
        }
        for (i = 0; i < shown; i++) {
            mods[i].tid = tr[i].thread->tid;
            mods[i].stage = PI_STAGE_OPEN_PROCESS; /* until read, or if withheld */
            mods[i].error = PI_OPEN_WITHHELD;
            mods[i].module = NULL;
        }
        if (tool_ctx_may_open(ctx, r->proc->session_id) &&
            (st = ctx->ops->thread_modules(call->arena, r->proc->pid, PI_THREAD_QUERY_INFORMATION, mods, shown)) !=
                WP_OK) {
            return st;
        }
    }

    arr = yyjson_mut_arr(call->doc);
    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < shown; i++) {
        const proc_thread *t = tr[i].thread;
        bool waiting = t->state == PROC_THREAD_WAITING;
        yyjson_mut_val *o = yyjson_mut_obj(call->doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(call->doc, o, "tid", t->tid) ||
            !proc_rows_add_rate(call->doc, o, "cpu_pct_of_one_core", tr[i].known, tr[i].cpu_pct_of_one_core, 2) ||
            !yyjson_mut_obj_add_int(call->doc, o, "priority", t->priority) ||
            !proc_rows_add_rate(call->doc, o, "ctx_switches_per_s", tr[i].known, tr[i].ctx_switches_per_s, 1) ||
            !add_code_name(call->doc, o, "state", pi_thread_state_name(t->state), t->state) ||
            !(waiting ? add_code_name(call->doc, o, "wait_reason", pi_wait_reason_name(t->wait_reason),
                                      t->wait_reason)
                      : yyjson_mut_obj_add_null(call->doc, o, "wait_reason"))) {
            return WP_ERR_NOMEM;
        }
        if (mods != NULL &&
            !proc_facts_add_text(call->doc, o, "start_module", mods[i].stage == PI_STAGE_DONE ? mods[i].module : NULL,
                              PI_MODULE_MAX_CHARS, TEXT_KEEP_SPACES, call->arena)) {
            return WP_ERR_NOMEM;
        }
        if (!yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    if (mods != NULL && (st = modules_degraded(env, call, mods, shown)) != WP_OK) {
        return st;
    }
    return yyjson_mut_obj_add_uint(call->doc, env->data, "thread_count", r->proc->thread_count) &&
                   yyjson_mut_obj_add_val(call->doc, env->data, "threads", arr)
               ? WP_OK
               : WP_ERR_NOMEM;
}
