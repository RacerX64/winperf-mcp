/*
 * dump_versions.c - `--dump versions` (Phase 9, item 4): every program's version resource as
 * file_version_read gives it, for the three tools that will carry it - running processes
 * (their image path, through the limited open as process_detail reads it), services (their
 * program) and startup entries (their program) - before any tool contract is set. The
 * measurement behind item 4's field names and sizes; oracle: tests/oracle/compare_versions.ps1
 * (Get-Item ... .VersionInfo).
 *
 * Arguments:
 *   path    ""   one file only (an absolute path, or one starting with %ProgramFiles% and the
 *                like); without it, all three sources
 *
 * Paths and version texts are printed (they are not secret); no command arguments are.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/file_version.h"
#include "core/platform.h"
#include "core/proc_info.h"
#include "core/proc_snapshot.h"
#include "core/services_cfg.h"
#include "core/startup.h"

const char *const versions_keys[] = {"path"};
const size_t versions_key_count = sizeof versions_keys / sizeof versions_keys[0];

static bool add_str_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *v)
{
    return v != NULL ? yyjson_mut_obj_add_strcpy(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static bool add_parts(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool ok, const uint16_t p[4])
{
    yyjson_mut_val *arr;
    size_t i;
    if (!ok) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    arr = yyjson_mut_arr(doc);
    for (i = 0; arr != NULL && i < 4; i++) {
        if (!yyjson_mut_arr_add_uint(doc, arr, p[i])) {
            return false;
        }
    }
    return arr != NULL && yyjson_mut_obj_add_val(doc, o, key, arr);
}

/* Counts per source, for the summary. */
typedef struct tally {
    uint32_t rows, tried, read, fixed, no_resource, other_error, not_tried;
    uint64_t us;
} tally;

static yyjson_mut_val *row(dump_ctx *ctx, tally *t, const char *source, const char *name, uint32_t pid,
                           const char *path, const char *extra_key, const char *extra)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    file_version v;
    uint64_t t0 = platform_steady_us();
    if (o == NULL || file_version_read(ctx->arena, path, &v) != WP_OK) {
        return NULL;
    }
    t->us += platform_steady_us() - t0;
    t->rows++;
    t->tried += v.tried ? 1u : 0u;
    t->not_tried += v.tried ? 0u : 1u;
    t->read += v.tried && v.error == 0 ? 1u : 0u;
    t->fixed += v.fixed ? 1u : 0u;
    t->no_resource += v.error == 1813u || v.error == 1812u ? 1u : 0u; /* resource type / name not found */
    t->other_error += v.error != 0 && v.error != 1813u && v.error != 1812u ? 1u : 0u;
    if (!yyjson_mut_obj_add_str(doc, o, "source", source) || !add_str_or_null(doc, o, "name", name) ||
        !(pid != 0 ? yyjson_mut_obj_add_uint(doc, o, "pid", pid) : yyjson_mut_obj_add_null(doc, o, "pid")) ||
        !add_str_or_null(doc, o, "path", path) ||
        (extra_key != NULL && !add_str_or_null(doc, o, extra_key, extra)) ||
        !yyjson_mut_obj_add_bool(doc, o, "tried", v.tried) || !yyjson_mut_obj_add_uint(doc, o, "error", v.error) ||
        !yyjson_mut_obj_add_bool(doc, o, "fixed", v.fixed) ||
        !add_parts(doc, o, "file_parts", v.fixed, v.file_parts) ||
        !add_parts(doc, o, "product_parts", v.fixed, v.product_parts) ||
        !add_str_or_null(doc, o, "file_version", v.file_version) ||
        !add_str_or_null(doc, o, "product_version", v.product_version) ||
        !add_str_or_null(doc, o, "product_name", v.product_name) || !add_str_or_null(doc, o, "company", v.company) ||
        !add_str_or_null(doc, o, "description", v.description)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *tally_json(yyjson_mut_doc *doc, const tally *t)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "rows", t->rows) || !yyjson_mut_obj_add_uint(doc, o, "tried", t->tried) ||
        !yyjson_mut_obj_add_uint(doc, o, "not_tried", t->not_tried) || !yyjson_mut_obj_add_uint(doc, o, "read", t->read) ||
        !yyjson_mut_obj_add_uint(doc, o, "fixed", t->fixed) ||
        !yyjson_mut_obj_add_uint(doc, o, "no_resource", t->no_resource) ||
        !yyjson_mut_obj_add_uint(doc, o, "other_error", t->other_error) || !yyjson_mut_obj_add_uint(doc, o, "us", t->us)) {
        return NULL;
    }
    return o;
}

static wp_status add_processes(dump_ctx *ctx, yyjson_mut_val *rows, tally *t)
{
    proc_snapshot s;
    size_t i;
    wp_status st = proc_snapshot_take(ctx->arena, &s);
    if (st != WP_OK) {
        return st;
    }
    for (i = 0; i < s.proc_count; i++) {
        const proc_entry *p = &s.procs[i];
        proc_info pi;
        if (p->pid == 0 || (st = proc_info_read(ctx->arena, p->pid, p->create_time_100ns, &pi)) != WP_OK) {
            if (st != WP_OK) return st;
            continue;
        }
        if (pi.open_error != 0 || !pi.same_process || !pi.image.ok) {
            continue; /* no path: process_detail would report image_path null, and the version with it */
        }
        if (!yyjson_mut_arr_append(rows, row(ctx, t, "process", p->name, p->pid, pi.image_path, NULL, NULL))) {
            return WP_ERR_NOMEM;
        }
    }
    return WP_OK;
}

static wp_status add_services(dump_ctx *ctx, yyjson_mut_val *rows, tally *t)
{
    svc_cfg_list l;
    size_t i;
    wp_status st = svc_cfg_read(ctx->arena, false, &l);
    if (st != WP_OK) {
        return st;
    }
    for (i = 0; i < l.count; i++) {
        const svc_cfg *c = &l.items[i];
        if (!yyjson_mut_arr_append(rows, row(ctx, t, "service", c->name, c->pid, c->executable, "origin",
                                             c->windows_origin ? "windows" : "other"))) {
            return WP_ERR_NOMEM;
        }
    }
    return WP_OK;
}

static wp_status add_startup(dump_ctx *ctx, yyjson_mut_val *rows, tally *t)
{
    startup_list l;
    size_t i;
    wp_status st = startup_read(ctx->arena, true, &l);
    if (st != WP_OK) {
        return st;
    }
    for (i = 0; i < l.count; i++) {
        const startup_item *it = &l.items[i];
        if (it->command_problem != CMD_OK || it->executable == NULL || it->executable[0] == '\0') {
            continue; /* packaged entries and tasks without a program, and broken commands */
        }
        if (!yyjson_mut_arr_append(rows, row(ctx, t, "startup", it->name, 0, it->executable, "entry_source",
                                             startup_source_names[it->source]))) {
            return WP_ERR_NOMEM;
        }
    }
    return WP_OK;
}

wp_status dump_versions(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *rows = yyjson_mut_arr(doc), *summary = yyjson_mut_obj(doc);
    const char *path = NULL;
    tally tp, ts, tu, t1;
    wp_status st;

    if (rows == NULL || summary == NULL) {
        return WP_ERR_NOMEM;
    }
    {
        yyjson_val *v = yyjson_obj_get(ctx->args, "path");
        if (v != NULL && !yyjson_is_str(v)) {
            (void)snprintf(ctx->error, sizeof ctx->error, "%s", "path must be text");
            return WP_ERR_INVALID;
        }
        path = v != NULL ? yyjson_get_str(v) : NULL;
    }
    memset(&tp, 0, sizeof tp);
    ts = tu = t1 = tp;
    if (path != NULL && path[0] != '\0') {
        if (!yyjson_mut_arr_append(rows, row(ctx, &t1, "path", NULL, 0, path, NULL, NULL)) ||
            !yyjson_mut_obj_add_val(doc, summary, "path", tally_json(doc, &t1))) {
            return WP_ERR_NOMEM;
        }
    } else {
        if ((st = add_processes(ctx, rows, &tp)) != WP_OK || (st = add_services(ctx, rows, &ts)) != WP_OK ||
            (st = add_startup(ctx, rows, &tu)) != WP_OK) {
            return st;
        }
        if (!yyjson_mut_obj_add_val(doc, summary, "process", tally_json(doc, &tp)) ||
            !yyjson_mut_obj_add_val(doc, summary, "service", tally_json(doc, &ts)) ||
            !yyjson_mut_obj_add_val(doc, summary, "startup", tally_json(doc, &tu))) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "summary", summary) && yyjson_mut_obj_add_val(doc, ctx->root, "rows", rows)
               ? WP_OK
               : WP_ERR_NOMEM;
}
