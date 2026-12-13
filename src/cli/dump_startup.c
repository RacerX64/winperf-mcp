/*
 * dump_startup.c - `--dump startup` (Phase 5): every startup entry this user can read, with
 * how its on/off state was decided and what each source costs, before startup_items
 * depends on it. Compare with Task Manager > Startup apps. Arguments are never printed,
 * only their length (DESIGN.md section 7). Scheduled tasks are always read here, so their
 * cost is measured (tasks_us).
 *
 * No arguments.
 */
#include "cli/dump.h"
#include "core/startup.h"
#include "core/timefmt.h"

static const char *const state_names[] = {"unknown", "enabled", "disabled"};
static const char *const problem_names[] = {"ok", "empty", "no_program", "unclosed_quote"};

static bool add_str_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *v)
{
    return v != NULL ? yyjson_mut_obj_add_strcpy(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *item_json(yyjson_mut_doc *doc, const startup_item *it)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    char when[32];
    if (it->changed_filetime != 0) {
        wp_filetime_to_iso(it->changed_filetime, when, sizeof when);
    }
    if (o == NULL || !yyjson_mut_obj_add_str(doc, o, "source", startup_source_names[it->source]) ||
        !add_str_or_null(doc, o, "name", it->name) || !add_str_or_null(doc, o, "executable", it->executable) ||
        !yyjson_mut_obj_add_uint(doc, o, "args_chars", it->args_chars) ||
        !yyjson_mut_obj_add_str(doc, o, "command_problem", problem_names[it->command_problem]) ||
        !yyjson_mut_obj_add_str(doc, o, "state", state_names[it->state]) ||
        !yyjson_mut_obj_add_int(doc, o, "approved_byte", it->approved_byte) ||
        !(it->changed_filetime != 0 ? yyjson_mut_obj_add_strcpy(doc, o, "changed_utc", when)
                                    : yyjson_mut_obj_add_null(doc, o, "changed_utc")) ||
        !yyjson_mut_obj_add_int(doc, o, "packaged_state", it->packaged_state) ||
        !yyjson_mut_obj_add_int(doc, o, "show_notification", it->show_notification) ||
        !add_str_or_null(doc, o, "display_name", it->display_name) ||
        !add_str_or_null(doc, o, "company", it->company) ||
        !yyjson_mut_obj_add_uint(doc, o, "version_error", it->version_error)) {
        return NULL;
    }
    if (it->source == SRC_TASK &&
        (!add_str_or_null(doc, o, "task_path", it->task_path) || !yyjson_mut_obj_add_bool(doc, o, "logon", it->task_logon) ||
         !yyjson_mut_obj_add_bool(doc, o, "boot", it->task_boot) || !yyjson_mut_obj_add_int(doc, o, "task_state", it->task_state))) {
        return NULL;
    }
    return o;
}

wp_status dump_startup(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *items = yyjson_mut_arr(doc), *errors = yyjson_mut_obj(doc), *counts = yyjson_mut_obj(doc);
    startup_list l;
    size_t per[SRC_COUNT];
    size_t i;
    wp_status st;

    if (items == NULL || errors == NULL || counts == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = startup_read(ctx->arena, true, &l)) != WP_OK) {
        return st;
    }
    memset(per, 0, sizeof per);
    for (i = 0; i < l.count; i++) {
        per[l.items[i].source]++;
        if (!yyjson_mut_arr_append(items, item_json(doc, &l.items[i]))) return WP_ERR_NOMEM;
    }
    for (i = 0; i < SRC_COUNT; i++) {
        if (!yyjson_mut_obj_add_uint(doc, counts, startup_source_names[i], per[i]) ||
            !yyjson_mut_obj_add_uint(doc, errors, startup_source_names[i], l.source_error[i])) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "item_count", l.count) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "cut", l.cut) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "count_by_source", counts) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "source_errors", errors) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "tasks_unreadable", l.tasks_unreadable) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "tasks_us", l.tasks_us) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "versions_us", l.versions_us) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "items", items)
               ? WP_OK
               : WP_ERR_NOMEM;
}
