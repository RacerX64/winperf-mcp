/*
 * wmi_activity.c - the `wmi_activity` tool (docs/TOOLS.md section 11): who is behind
 * WmiPrvSE's CPU, as far as the WMI-Activity/Operational log can say (owner-approved
 * 2026-11-28: a separate tool; it never enables the Trace channel, D7).
 *
 * One window of process snapshots gives each running WmiPrvSE.exe its CPU; the log, read
 * after the window, gives which providers each WmiPrvSE loaded (event 5857) and which
 * programs' WMI calls failed (5858) or hold subscriptions (5859-5861). A client is named
 * only if the running process with that pid already existed at the client's first event.
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_wmi_activity_tool.c uses the fake.
 */
#include <stdio.h>
#include <string.h>

#include "core/text.h"
#include "core/timefmt.h"
#include "core/wmi_activity.h"
#include "tools/args.h"
#include "tools/envelope.h"
#include "tools/proc_facts.h" /* tool_pc_names, proc_facts_add_shown (Phase 12a) */
#include "tools/proc_rows.h"
#include "tools/proc_window.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"minutes_back", "window_seconds", "top_n"};

static bool add_time(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, uint64_t ft)
{
    char buf[32];
    if (ft == 0) return yyjson_mut_obj_add_null(doc, o, key);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    return yyjson_mut_obj_add_strcpy(doc, o, key, buf);
}

static bool same_name_nocase(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y) return false;
    }
    return *a == *b;
}

static const wmi_host *host_for(const wmi_summary *s, const proc_entry *p)
{
    size_t i;
    for (i = 0; i < s->host_count; i++) {
        /* the loads must be this process's, not an earlier one's with the same pid */
        if (s->hosts[i].pid == p->pid && s->hosts[i].newest_filetime >= p->create_time_100ns) {
            return &s->hosts[i];
        }
    }
    return NULL;
}

/* Every running WmiPrvSE.exe, with its CPU over the window and what the log says it loaded. */
static wp_status add_hosts(tool_call *call, envelope *env, const wmi_summary *s, const proc_window *w, bool have_window)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    double total = 0.0;
    size_t i, k, count = 0;

    if (arr == NULL) return WP_ERR_NOMEM;
    for (i = 0; have_window && i < w->delta.rate_count; i++) {
        const proc_rate *r = &w->delta.rates[i];
        const wmi_host *h;
        yyjson_mut_val *o, *prov;
        if (!same_name_nocase(r->proc->name, "WmiPrvSE.exe")) continue;
        h = host_for(s, r->proc);
        o = yyjson_mut_obj(doc);
        prov = yyjson_mut_arr(doc);
        if (o == NULL || prov == NULL) return WP_ERR_NOMEM;
        for (k = 0; h != NULL && k < h->provider_count; k++) {
            if (!yyjson_mut_arr_add_strcpy(doc, prov, h->providers[k])) return WP_ERR_NOMEM;
        }
        if (h != NULL && h->providers_cut) env->truncated = true;
        total += w->delta.rates_valid ? r->cpu_pct_of_one_core : 0.0;
        if (!yyjson_mut_obj_add_uint(doc, o, "pid", r->proc->pid) ||
            !proc_rows_add_rate(doc, o, "cpu_pct_of_one_core", w->delta.rates_valid && r->status != PROC_NO_BASELINE,
                                r->cpu_pct_of_one_core, 2) ||
            !yyjson_mut_obj_add_uint(doc, o, "private_ws_bytes", r->proc->private_ws_bytes) ||
            !yyjson_mut_obj_add_uint(doc, o, "provider_loads", h != NULL ? h->loads : 0u) ||
            !yyjson_mut_obj_add_val(doc, o, "providers", prov) || !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
        count++;
    }
    return yyjson_mut_obj_add_val(doc, env->data, "hosts", arr) &&
                   proc_rows_add_rate(doc, env->data, "hosts_cpu_pct_of_one_core", have_window && w->delta.rates_valid, total, 2) &&
                   yyjson_mut_obj_add_uint(doc, env->data, "host_count", count)
               ? WP_OK
               : WP_ERR_NOMEM;
}

static wp_status add_clients(tool_call *call, envelope *env, const wmi_summary *s, const proc_window *w,
                             bool have_window, uint32_t top_n)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;

    ev_names names; /* Phase 12a item 2, rule P1: sample_operation shown through the masks */
    if (arr == NULL) return WP_ERR_NOMEM;
    tool_pc_names(call, &names);
    for (i = 0; i < s->client_count && i < top_n; i++) {
        const wmi_client *c = &s->clients[i];
        const proc_entry *p = have_window ? proc_window_owner_at(w, c->pid, c->first_filetime) : NULL;
        char name[PROC_NAME_MAX];
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (p != NULL) (void)text_clean(name, sizeof name, p->name, strlen(p->name), PROC_NAME_MAX - 1u, 0u);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "pid", c->pid) ||
            !(p != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "name", name) : yyjson_mut_obj_add_null(doc, o, "name")) ||
            !yyjson_mut_obj_add_bool(doc, o, "running", p != NULL) ||
            !yyjson_mut_obj_add_uint(doc, o, "failures", c->failures) ||
            !yyjson_mut_obj_add_uint(doc, o, "subscriptions", c->subscriptions) ||
            !add_time(doc, o, "first_utc", c->first_filetime) || !add_time(doc, o, "newest_utc", c->newest_filetime) ||
            !(c->newest_result != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "newest_result", c->newest_result)
                                       : yyjson_mut_obj_add_null(doc, o, "newest_result")) ||
            !proc_facts_add_shown(doc, o, "sample_operation",
                                  c->sample_operation_raw != NULL ? c->sample_operation_raw : c->sample_operation,
                                  WMI_TEXT_MAX, 0u, call->arena, &names, NULL) ||
            !(c->user != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "user", c->user) : yyjson_mut_obj_add_null(doc, o, "user")) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    if (s->clients_cut) env->truncated = true;
    return yyjson_mut_obj_add_val(doc, env->data, "clients", arr) &&
                   yyjson_mut_obj_add_uint(doc, env->data, "client_count", s->client_count)
               ? WP_OK
               : WP_ERR_NOMEM;
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    envelope env;
    arg_reader r;
    uint32_t minutes = 60, window_seconds = 2, top_n = 10;
    proc_window *w;
    wmi_summary *s;
    wmi_read_result rr;
    bool have_window;
    yyjson_mut_val *ids;
    char reason[160];
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) {
        return tool_fail(call, "wmi_activity is not available in this server mode");
    }
    if ((st = envelope_begin(&env, call, "wmi_activity")) != WP_OK) return st;
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_uint(&r, "minutes_back", 60, 1, 1440, &minutes);
    if (st == WP_OK) st = arg_uint(&r, "window_seconds", 2, 1, 10, &window_seconds);
    if (st == WP_OK) st = arg_uint(&r, "top_n", 10, 1, 50, &top_n);
    if (st == WP_ERR_INVALID) return tool_fail(call, "%s", r.error);
    if (st != WP_OK) return st;

    w = arena_alloc(call->arena, sizeof *w);
    s = arena_alloc(call->arena, sizeof *s);
    if (w == NULL || s == NULL) return WP_ERR_NOMEM;
    st = proc_window_take(ctx, call->arena, window_seconds, w);
    if (st == WP_ERR_NOMEM) return st;
    have_window = st == WP_OK;
    if (!have_window) {
        (void)snprintf(reason, sizeof reason, "the process snapshots failed (%s)", wp_status_name(st));
        if ((st = envelope_degraded(&env, call, "hosts", reason)) != WP_OK ||
            (st = envelope_degraded(&env, call, "clients.name", reason)) != WP_OK) {
            return st;
        }
    } else {
        env.window_ms_actual = w->window_ms;
    }
    if ((st = ctx->ops->wmi_read(minutes, s, call->arena, &rr)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the WMI-Activity log could not be read (%s)", wp_status_name(st));
    }
    if (!rr.ok) {
        (void)snprintf(reason, sizeof reason,
                       "the Microsoft-Windows-WMI-Activity/Operational log could not be read (Win32 error %u)%s",
                       (unsigned)rr.error, rr.error == 5u ? "; elevation may reveal it" : "");
        if ((st = envelope_degraded(&env, call, "clients", reason)) != WP_OK ||
            (st = envelope_degraded(&env, call, "hosts.providers", reason)) != WP_OK) {
            return st;
        }
    }
    if (rr.hit_limit) {
        env.truncated = true;
        if ((st = envelope_degraded(&env, call, "clients", "the read stopped at 20000 events: counts are lower bounds")) != WP_OK) return st;
    }
    if (rr.unreadable > 0) {
        (void)snprintf(reason, sizeof reason, "%u events could not be read", (unsigned)rr.unreadable);
        if ((st = envelope_degraded(&env, call, "clients", reason)) != WP_OK) return st;
    }
    if ((st = add_hosts(call, &env, s, w, have_window)) != WP_OK ||
        (st = add_clients(call, &env, s, w, have_window, top_n)) != WP_OK) {
        return st;
    }
    if ((ids = yyjson_mut_obj(call->doc)) == NULL) return WP_ERR_NOMEM;
    {
        static const char *const id_names[5] = {"5857", "5858", "5859", "5860", "5861"};
        size_t i;
        for (i = 0; i < 5; i++) {
            if (!yyjson_mut_obj_add_uint(call->doc, ids, id_names[i], s->by_id[i])) return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_uint(call->doc, env.data, "minutes_back", minutes) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "events_scanned", rr.scanned) ||
        !yyjson_mut_obj_add_val(call->doc, env.data, "events_by_id", ids)) {
        return WP_ERR_NOMEM;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_wmi_activity = {
    "wmi_activity",
    "Who is behind WmiPrvSE: WMI hosts, failing callers and subscriptions",
    "WmiPrvSE.exe runs WMI queries for other programs, so its CPU belongs to whichever program "
    "is asking. This tool gives partial attribution from the Microsoft-Windows-WMI-Activity/"
    "Operational log over minutes_back (default 60): hosts = every running WmiPrvSE.exe with its "
    "CPU over window_seconds (default 2) and the WMI providers it loaded (event 5857); clients = "
    "the programs whose WMI calls failed (5858) or that hold event subscriptions (5859-5861), "
    "most active first, with a sample operation (text from other software; quoted values replaced "
    "by '...'), the newest result code (0x80041003 access denied, 0x80041032 cancelled) and the "
    "account (only SYSTEM, LOCAL SERVICE, NETWORK SERVICE by name). A client is named only if the "
    "running process with that pid existed at its first event; otherwise name is null. Successful "
    "calls are not in this log: they are only in the WMI Trace channel, which is off by default "
    "and which this server never turns on, so a busy WmiPrvSE whose callers all succeed shows "
    "no client here. Use it when WmiPrvSE.exe is high in top_processes. The server changes "
    "nothing: stopping or uninstalling the calling program is the user's step.",
    wp_schema_wmi_activity_input,
    wp_schema_wmi_activity_output,
    handler,
};
