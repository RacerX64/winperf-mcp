#include "tools/envelope.h"

#include "core/platform.h"
#include "tools/tool_ctx.h"

#define SCHEMA_VERSION 7 /* 2 since Phase 4: degraded[].fields, top.* names, truncated;
                           * 3 since Phase 5: cpu_core_activity compact by default;
                           * 4 since Phase 7: server_info service.process_events, then history's
                           *   process events (one bump for both, owner 2026-12-02, P2-1);
                           * 5 since Phase 8: history's runs, its processes period ending at
                           *   complete_through, and UTC from the nearest reading (one bump for
                           *   all three, owner 2026-12-03);
                           * 6 since Phase 9: disk_net_activity's link_bits_per_s renamed
                           *   link_rx_bits_per_s, both link speeds null unless connected, and
                           *   utilization_pct per direction (one bump, owner 2026-12-04)
                           * 7 since Phase 12: recent_events' messages_of folds identical
                           *   messages into rows with a count, read in pages (a row can be
                           *   many events; truncated no longer marks a page end) */

wp_status envelope_begin(envelope *env, tool_call *call, const char *tool_name)
{
    yyjson_mut_doc *doc = call->doc;
    char when[PLATFORM_ISO_TIME_CAP];

    env->cpu_start_us = platform_process_cpu_us();
    env->window_ms_actual = 0;
    env->truncated = false;
    platform_utc_now_iso(when, sizeof when);

    env->root = yyjson_mut_obj(doc);
    env->data = yyjson_mut_obj(doc);
    env->clamped = yyjson_mut_arr(doc);
    env->degraded = yyjson_mut_arr(doc);
    if (env->root == NULL || env->data == NULL || env->clamped == NULL || env->degraded == NULL) {
        return WP_ERR_NOMEM;
    }
    /* Field order here is the order in docs/TOOLS.md. cost_ms, window_ms_actual and
     * truncated are placeholders until envelope_finish() sets their real values. */
    if (!yyjson_mut_obj_add_int(doc, env->root, "schema_version", SCHEMA_VERSION) ||
        !yyjson_mut_obj_add_strcpy(doc, env->root, "tool", tool_name) ||
        !yyjson_mut_obj_add_strcpy(doc, env->root, "captured_at_utc", when) ||
        !yyjson_mut_obj_add_uint(doc, env->root, "window_ms_actual", 0) ||
        !yyjson_mut_obj_add_bool(doc, env->root, "elevated", platform_is_elevated()) ||
        !yyjson_mut_obj_add_bool(doc, env->root, "via_service", call->ctx != NULL && call->ctx->via_service) ||
        !yyjson_mut_obj_add_uint(doc, env->root, "cost_ms", 0) ||
        !yyjson_mut_obj_add_val(doc, env->root, "clamped", env->clamped) ||
        !yyjson_mut_obj_add_val(doc, env->root, "degraded", env->degraded) ||
        !yyjson_mut_obj_add_bool(doc, env->root, "truncated", false) ||
        !yyjson_mut_obj_add_val(doc, env->root, "data", env->data)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

/*
 * One entry per reason (schema_version 2): when `reason` is already listed, `field` joins
 * that entry's `fields` list instead of making a second entry with the same text. So a
 * refused OpenProcess is one entry naming five fields, not five copies of one reason.
 *
 * C note: yyjson_mut_arr_foreach is a macro that expands to a for loop: `i` counts, `max`
 * is the array length, and `e` points at each element in turn. yyjson_mut_equals_str
 * compares with the string's length, which is why it is allowed here and strcmp is not
 * (tests/lint.cmake rule 5).
 */
wp_status envelope_degraded(envelope *env, tool_call *call, const char *field, const char *reason)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *e, *o, *fields;
    size_t i, max;

    yyjson_mut_arr_foreach(env->degraded, i, max, e) {
        if (yyjson_mut_equals_str(yyjson_mut_obj_get(e, "reason"), reason)) {
            yyjson_mut_val *f;
            size_t j, fmax;
            fields = yyjson_mut_obj_get(e, "fields");
            yyjson_mut_arr_foreach(fields, j, fmax, f) {
                if (yyjson_mut_equals_str(f, field)) {
                    return WP_OK; /* already listed */
                }
            }
            return yyjson_mut_arr_add_strcpy(doc, fields, field) ? WP_OK : WP_ERR_NOMEM;
        }
    }
    o = yyjson_mut_obj(doc);
    fields = yyjson_mut_arr(doc);
    if (o == NULL || fields == NULL || !yyjson_mut_arr_add_strcpy(doc, fields, field) ||
        !yyjson_mut_obj_add_val(doc, o, "fields", fields) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "reason", reason) || !yyjson_mut_arr_append(env->degraded, o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

const char *envelope_reason_for(const envelope *env, const char *field)
{
    yyjson_mut_val *e, *f;
    size_t i, max, j, fmax;
    yyjson_mut_arr_foreach(env->degraded, i, max, e) {
        yyjson_mut_arr_foreach(yyjson_mut_obj_get(e, "fields"), j, fmax, f) {
            if (yyjson_mut_equals_str(f, field)) {
                return yyjson_mut_get_str(yyjson_mut_obj_get(e, "reason"));
            }
        }
    }
    return NULL;
}

wp_status envelope_finish(envelope *env, tool_call *call)
{
    uint64_t now = platform_process_cpu_us();
    uint64_t cost_ms = now > env->cpu_start_us ? (now - env->cpu_start_us) / 1000u : 0;
    yyjson_mut_val *v;

    v = yyjson_mut_obj_get(env->root, "cost_ms");
    if (v != NULL) {
        yyjson_mut_set_uint(v, cost_ms);
    }
    v = yyjson_mut_obj_get(env->root, "window_ms_actual");
    if (v != NULL) {
        yyjson_mut_set_uint(v, env->window_ms_actual);
    }
    v = yyjson_mut_obj_get(env->root, "truncated");
    if (v != NULL) {
        yyjson_mut_set_bool(v, env->truncated);
    }
    call->structured = env->root;
    return WP_OK;
}
