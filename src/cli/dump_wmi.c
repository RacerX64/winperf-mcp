/*
 * dump_wmi.c - `--dump wmi` (Phase 5): the WMI-Activity/Operational log grouped by WmiPrvSE
 * host and by client pid, before wmi_activity depends on it. Shows whether the channel is
 * readable at this level of rights, which event ids occur, and what the read costs.
 *
 * Arguments: minutes_back 60 (1-1440).
 */
#include "cli/dump.h"

#include <string.h>

#include "core/privacy_text.h" /* Phase 12a: sample_operation masked, as the tool shows it */
#include "core/timefmt.h"
#include "core/wmi_activity.h"

const char *const wmi_keys[] = {"minutes_back"};
const size_t wmi_key_count = sizeof wmi_keys / sizeof wmi_keys[0];

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    if (ft == 0) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static yyjson_mut_val *host_json(yyjson_mut_doc *doc, const wmi_host *h)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *p = yyjson_mut_arr(doc);
    size_t i;
    if (o == NULL || p == NULL) return NULL;
    for (i = 0; i < h->provider_count; i++) {
        if (!yyjson_mut_arr_add_strcpy(doc, p, h->providers[i])) return NULL;
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "pid", h->pid) || !yyjson_mut_obj_add_uint(doc, o, "provider_loads", h->loads) ||
        !add_time(doc, o, "newest_utc", h->newest_filetime) || !yyjson_mut_obj_add_val(doc, o, "providers", p) ||
        !yyjson_mut_obj_add_bool(doc, o, "providers_cut", h->providers_cut)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *client_json(yyjson_mut_doc *doc, arena *a, const ev_names *names, const wmi_client *c)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    const char *src = c->sample_operation_raw != NULL ? c->sample_operation_raw : c->sample_operation;
    const char *op = src != NULL ? privacy_shown(a, src, strlen(src), WMI_TEXT_MAX, 0u, names, NULL, NULL) : NULL;
    if (src != NULL && op == NULL) return NULL;
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", c->pid) ||
        !yyjson_mut_obj_add_uint(doc, o, "failures", c->failures) ||
        !yyjson_mut_obj_add_uint(doc, o, "subscriptions", c->subscriptions) ||
        !add_time(doc, o, "first_utc", c->first_filetime) || !add_time(doc, o, "newest_utc", c->newest_filetime) ||
        !(c->newest_result ? yyjson_mut_obj_add_strcpy(doc, o, "newest_result", c->newest_result)
                           : yyjson_mut_obj_add_null(doc, o, "newest_result")) ||
        !(op != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "sample_operation", op)
                     : yyjson_mut_obj_add_null(doc, o, "sample_operation")) ||
        !(c->user ? yyjson_mut_obj_add_strcpy(doc, o, "user", c->user) : yyjson_mut_obj_add_null(doc, o, "user"))) {
        return NULL;
    }
    return o;
}

wp_status dump_wmi(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *hosts = yyjson_mut_arr(doc), *clients = yyjson_mut_arr(doc), *ids = yyjson_mut_obj(doc);
    wmi_summary *s = arena_alloc(ctx->arena, sizeof *s);
    ev_names names;
    wmi_read_result r;
    uint32_t minutes = 60;
    size_t i;
    wp_status st;

    if (hosts == NULL || clients == NULL || ids == NULL || s == NULL) {
        return WP_ERR_NOMEM;
    }
    ev_this_pc_names(&names);
    if ((st = dump_arg_uint(ctx, "minutes_back", 60, 1, 1440, &minutes)) != WP_OK) {
        return st;
    }
    if ((st = wmi_read(minutes, s, ctx->arena, &r)) != WP_OK) {
        return st;
    }
    if (!r.ok) {
        char reason[96];
        (void)snprintf(reason, sizeof reason, "the WMI-Activity/Operational channel could not be read (Win32 error %u)",
                       (unsigned)r.error);
        if (!dump_degraded(ctx, "wmi", reason)) return WP_ERR_NOMEM;
    }
    for (i = 0; i < 5; i++) {
        /* literals: yyjson keeps a pointer to the key, so it must outlive this loop */
        static const char *const id_names[5] = {"5857", "5858", "5859", "5860", "5861"};
        if (!yyjson_mut_obj_add_uint(doc, ids, id_names[i], s->by_id[i])) return WP_ERR_NOMEM;
    }
    for (i = 0; i < s->host_count; i++) {
        if (!yyjson_mut_arr_append(hosts, host_json(doc, &s->hosts[i]))) return WP_ERR_NOMEM;
    }
    for (i = 0; i < s->client_count; i++) {
        if (!yyjson_mut_arr_append(clients, client_json(doc, ctx->arena, &names, &s->clients[i]))) return WP_ERR_NOMEM;
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "minutes_back", minutes) &&
                   add_time(doc, ctx->root, "query_utc", r.query_filetime) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "read_ok", r.ok) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "read_error", r.error) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "scanned", r.scanned) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "unreadable", r.unreadable) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "hit_limit", r.hit_limit) &&
                   yyjson_mut_obj_add_uint(doc, ctx->root, "without_pid", s->without_pid) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "by_event_id", ids) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "hosts", hosts) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "hosts_cut", s->hosts_cut) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "clients", clients) &&
                   yyjson_mut_obj_add_bool(doc, ctx->root, "clients_cut", s->clients_cut)
               ? WP_OK
               : WP_ERR_NOMEM;
}
