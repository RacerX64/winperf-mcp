/*
 * dump_services.c - `--dump services` (Phase 5): every Win32 service with its start type,
 * state, pid, program, account (masked) and origin, plus what reading the configuration
 * and the version resources costs, before services_overview depends on it. Run it
 * unelevated and elevated: config_refused is the difference. Arguments are never printed,
 * only their length. Oracle: Get-Service + Get-CimInstance Win32_Service (ORACLE.md).
 *
 * No arguments.
 */
#include "cli/dump.h"
#include "core/services_cfg.h"

static bool add_str_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *v)
{
    return v != NULL ? yyjson_mut_obj_add_strcpy(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *svc_json(yyjson_mut_doc *doc, const svc_cfg *c)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", c->name) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "display_name", c->display_name) ||
        !yyjson_mut_obj_add_str(doc, o, "state", svc_state_name(c->state)) ||
        !yyjson_mut_obj_add_uint(doc, o, "pid", c->pid) || !yyjson_mut_obj_add_uint(doc, o, "type", c->type) ||
        !yyjson_mut_obj_add_bool(doc, o, "config_ok", c->config_ok) ||
        !yyjson_mut_obj_add_uint(doc, o, "config_error", c->config_error) ||
        !yyjson_mut_obj_add_str(doc, o, "start_type", c->config_ok ? svc_start_name(c->start_type, c->delayed) : "unknown") ||
        !yyjson_mut_obj_add_uint(doc, o, "trigger_count", c->trigger_count) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "executable", c->executable) ||
        !yyjson_mut_obj_add_uint(doc, o, "args_chars", c->args_chars) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "account", c->account) ||
        !yyjson_mut_obj_add_str(doc, o, "origin", c->windows_origin ? "windows" : "other") ||
        !add_str_or_null(doc, o, "description", c->description) || !add_str_or_null(doc, o, "company", c->company)) {
        return NULL;
    }
    return o;
}

wp_status dump_services(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    svc_cfg_list l;
    size_t i, running = 0, auto_other = 0;
    wp_status st;

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = svc_cfg_read(ctx->arena, true, &l)) != WP_OK) {
        return st;
    }
    for (i = 0; i < l.count; i++) {
        const svc_cfg *c = &l.items[i];
        running += c->state == 4u ? 1u : 0u;
        auto_other += c->config_ok && c->start_type == 2u && !c->windows_origin ? 1u : 0u;
        if (!yyjson_mut_arr_append(arr, svc_json(doc, c))) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "service_count", l.count) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "running", running) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "auto_other", auto_other) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "enum_error", l.enum_error) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "config_refused", l.config_refused) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "cut", l.cut) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "config_us", l.config_us) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "version_us", l.version_us) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "services", arr)
               ? WP_OK
               : WP_ERR_NOMEM;
}
