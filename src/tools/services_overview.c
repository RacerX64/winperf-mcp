/*
 * services_overview.c - the `services_overview` tool (docs/TOOLS.md section 9): services,
 * by default the auto-starting ones from outside the Windows folder, with their state,
 * start type, program, account and what their process uses now.
 *
 * Checked against Get-Service and Win32_Service (ORACLE.md). A service in a shared process
 * (svchost) has its process's figures, which belong to all its services together.
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_services_overview.c uses the fake.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/privacy_text.h"
#include "core/services_cfg.h"
#include "core/startup.h"
#include "core/text.h"
#include "tools/args.h"
#include "tools/envelope.h"
#include "tools/proc_facts.h" /* tool_pc_names (Phase 12a) */
#include "tools/proc_rows.h"
#include "tools/proc_window.h"
#include "tools/pv_versions.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

static const char *const keys[] = {"filter", "window_seconds", "top_n", "include_arguments", "include_versions"};
static const char *const filters[] = {"auto_other", "auto", "running", "all"};
enum { F_AUTO_OTHER, F_AUTO, F_RUNNING, F_ALL };

#define SVC_RUNNING 4u
#define SVC_AUTO_START 2u

typedef struct svc_row {
    const svc_cfg *c;
    const proc_rate *rate;      /* NULL: not running, or no window */
    size_t in_process;          /* services sharing its pid (1 = its own process) */
} svc_row;

static bool auto_start(const svc_cfg *c)
{
    return c->config_ok && (c->start_type == SVC_AUTO_START || c->trigger_count > 0);
}

static bool wanted(const svc_cfg *c, size_t filter)
{
    switch (filter) {
    case F_AUTO_OTHER: return auto_start(c) && !c->windows_origin;
    case F_AUTO: return auto_start(c);
    case F_RUNNING: return c->state == SVC_RUNNING;
    default: return true;
    }
}

/* Busiest first: CPU, then private working set, then name. */
static int cmp_row(const void *pa, const void *pb)
{
    const svc_row *a = pa, *b = pb;
    double ca = a->rate != NULL ? a->rate->cpu_pct_total : -1.0, cb = b->rate != NULL ? b->rate->cpu_pct_total : -1.0;
    uint64_t wa = a->rate != NULL ? a->rate->proc->private_ws_bytes : 0u, wb = b->rate != NULL ? b->rate->proc->private_ws_bytes : 0u;
    if (ca != cb) return ca > cb ? -1 : 1;
    if (wa != wb) return wa > wb ? -1 : 1;
    {
        /* by name: lengths first, then bytes (the project's rule for comparing text) */
        size_t na = strlen(a->c->name), nb = strlen(b->c->name);
        int c = memcmp(a->c->name, b->c->name, na < nb ? na : nb);
        return c != 0 ? c : (na < nb ? -1 : (na > nb ? 1 : 0));
    }
}

/* Phase 12a item 2, rule P1: shown through the masks, from the raw text when the collector kept it
 * (else the cleaned text: a fake collector). The cleaned executable stays unmasked for the version
 * read and the Windows check. NULL only when the arena is full. */
static const char *masked_field(arena *a, const char *raw, const char *cleaned, size_t max_chars, unsigned flags,
                         const ev_names *names)
{
    const char *src = raw != NULL ? raw : (cleaned != NULL ? cleaned : "");
    return privacy_shown(a, src, strlen(src), max_chars, flags, names, NULL, NULL);
}

/* `ver` is NULL unless include_versions (then the five fields follow company). */
static yyjson_mut_val *row_json(yyjson_mut_doc *doc, arena *a, const ev_names *names, const svc_row *r, bool rates_valid,
                                bool args, const file_version *ver)
{
    const svc_cfg *c = r->c;
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    bool known = r->rate != NULL && rates_valid && r->rate->status != PROC_NO_BASELINE;
    const char *exe = masked_field(a, c->executable_raw, c->executable, STARTUP_EXE_MAX, TEXT_KEEP_SPACES, names);
    const char *arg = args ? masked_field(a, c->arguments_raw, c->arguments, STARTUP_ARGS_MAX, 0u, names) : "";
    if (exe == NULL || arg == NULL) return NULL;
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "name", c->name) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "display_name", c->display_name) ||
        !yyjson_mut_obj_add_str(doc, o, "state", svc_state_name(c->state)) ||
        !yyjson_mut_obj_add_str(doc, o, "start_type", c->config_ok ? svc_start_name(c->start_type, c->delayed) : "unknown") ||
        !yyjson_mut_obj_add_bool(doc, o, "trigger_start", c->trigger_count > 0) ||
        !(c->pid != 0 ? yyjson_mut_obj_add_uint(doc, o, "pid", c->pid) : yyjson_mut_obj_add_null(doc, o, "pid")) ||
        !yyjson_mut_obj_add_uint(doc, o, "services_in_process", r->in_process) ||
        !proc_rows_add_rate(doc, o, "cpu_pct_total", known, known ? r->rate->cpu_pct_total : 0.0, 3) ||
        !(r->rate != NULL ? yyjson_mut_obj_add_uint(doc, o, "private_ws_bytes", r->rate->proc->private_ws_bytes)
                          : yyjson_mut_obj_add_null(doc, o, "private_ws_bytes")) ||
        !yyjson_mut_obj_add_str(doc, o, "origin", c->windows_origin ? "windows" : "other") ||
        !(c->company != NULL ? yyjson_mut_obj_add_strcpy(doc, o, "company", c->company) : yyjson_mut_obj_add_null(doc, o, "company")) ||
        (ver != NULL && !versions_add(doc, o, ver)) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "executable", exe) ||
        !yyjson_mut_obj_add_uint(doc, o, "args_chars", c->args_chars) ||
        (args && !yyjson_mut_obj_add_strcpy(doc, o, "arguments", arg)) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "account", c->account)) {
        return NULL;
    }
    return o;
}

static wp_status handler(tool_call *call)
{
    tool_ctx *ctx = call->ctx;
    ev_names names; /* Phase 12a, P1: this PC's names for the masks */
    envelope env;
    arg_reader r;
    size_t filter = F_AUTO_OTHER, i, j, n = 0, running = 0;
    uint32_t window_seconds = 2, top_n = 40;
    bool include_arguments = false, include_versions = false, have_window;
    versions_tally vt;
    svc_cfg_list l;
    proc_window *w;
    svc_row *rows;
    yyjson_mut_val *arr;
    char reason[160];
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) return tool_fail(call, "services_overview is not available in this server mode");
    if ((st = envelope_begin(&env, call, "services_overview")) != WP_OK) return st;
    tool_pc_names(call, &names);
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    st = arg_check_keys(&r, keys, sizeof keys / sizeof keys[0]);
    if (st == WP_OK) st = arg_choice(&r, "filter", filters, sizeof filters / sizeof filters[0], F_AUTO_OTHER, &filter);
    if (st == WP_OK) st = arg_uint(&r, "window_seconds", 2, 1, 10, &window_seconds);
    if (st == WP_OK) st = arg_uint(&r, "top_n", 40, 1, 200, &top_n);
    if (st == WP_OK) st = arg_bool(&r, "include_arguments", false, &include_arguments);
    if (st == WP_OK) st = arg_bool(&r, "include_versions", false, &include_versions);
    if (st == WP_ERR_INVALID) return tool_fail(call, "%s", r.error);
    if (st != WP_OK) return st;

    if ((w = arena_alloc(call->arena, sizeof *w)) == NULL) return WP_ERR_NOMEM;
    st = proc_window_take(ctx, call->arena, window_seconds, w);
    if (st == WP_ERR_NOMEM) return st;
    have_window = st == WP_OK;
    if (have_window) {
        env.window_ms_actual = w->window_ms;
    } else if ((st = envelope_degraded(&env, call, "services.cpu_pct_total", "the process snapshots failed")) != WP_OK) {
        return st;
    }
    if ((st = ctx->ops->svc_cfg_read(call->arena, true, &l)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the services could not be read (%s)", wp_status_name(st));
    }
    if (l.enum_error != 0) {
        (void)snprintf(reason, sizeof reason, "the service list could not be read (Win32 error %u)", (unsigned)l.enum_error);
        if ((st = envelope_degraded(&env, call, "services", reason)) != WP_OK) return st;
    }
    if (l.config_refused > 0) {
        (void)snprintf(reason, sizeof reason,
                       "the configuration of %u services was refused (start type, program and account unknown); "
                       "elevation may reveal it", (unsigned)l.config_refused);
        if ((st = envelope_degraded(&env, call, "services.start_type", reason)) != WP_OK) return st;
    }
    if (l.cut) env.truncated = true;
    if ((rows = arena_alloc(call->arena, (l.count + 1u) * sizeof rows[0])) == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < l.count; i++) {
        const svc_cfg *c = &l.items[i];
        running += c->state == SVC_RUNNING ? 1u : 0u;
        if (!wanted(c, filter)) continue;
        rows[n].c = c;
        rows[n].rate = have_window && c->pid != 0 ? proc_window_find(w, c->pid) : NULL;
        rows[n].in_process = 1;
        if (c->pid != 0) {
            rows[n].in_process = 0;
            for (j = 0; j < l.count; j++) rows[n].in_process += l.items[j].pid == c->pid ? 1u : 0u;
        }
        n++;
    }
    if (n > 1) qsort(rows, n, sizeof rows[0], cmp_row);
    if ((arr = yyjson_mut_arr(call->doc)) == NULL) return WP_ERR_NOMEM;
    versions_tally_init(&vt);
    for (i = 0; i < n && i < top_n; i++) {
        file_version v;
        memset(&v, 0, sizeof v);
        /* Versions (Phase 9, owner's B4-2): every shown service, Windows' own included; only the
         * rows shown are read. */
        if (include_versions) {
            if ((st = ctx->ops->file_version(call->arena, rows[i].c->executable, &v)) != WP_OK) return st;
            versions_tally_add(&vt, &v);
        }
        if (!yyjson_mut_arr_append(arr, row_json(call->doc, call->arena, &names, &rows[i], have_window && w->delta.rates_valid,
                                                 include_arguments, include_versions ? &v : NULL))) {
            return WP_ERR_NOMEM;
        }
    }
    if ((st = versions_tally_flush(&vt, &env, call, "services", "services")) != WP_OK) return st;
    if (!yyjson_mut_obj_add_str(call->doc, env.data, "filter", filters[filter]) ||
        !yyjson_mut_obj_add_val(call->doc, env.data, "services", arr) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "matched_count", n) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "service_count", l.count) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "running_count", running)) {
        return WP_ERR_NOMEM;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_services_overview = {
    "services_overview",
    "Windows services: start type, state, program, and what their process uses",
    "Services, by default (filter=auto_other) the ones that start automatically (auto, delayed "
    "auto or on a trigger) and whose program is outside the Windows folder; filter=auto adds "
    "Windows' own, running lists running services, all lists every one. Per service: name, "
    "display_name, state, start_type, trigger_start, pid, services_in_process, cpu_pct_total over "
    "window_seconds (default 2) and private_ws_bytes of its process, origin (windows = the program "
    "is under the Windows folder; other = anything else, which includes Microsoft products such "
    "as Office or Defender), company (from the program's version information: self-reported, "
    "anyone can write Microsoft), executable, args_chars and account (LocalSystem, LocalService, "
    "NetworkService, service account, or 'user account'). Busiest first. A service in a shared "
    "process (services_in_process above 1, usually svchost.exe) shows its process's figures, "
    "shared by all its services. Command arguments can contain passwords or tokens, so they are "
    "left out unless include_arguments=true; all of this is text from other software. Use it "
    "for 'slow since boot', with startup_items. include_versions=true adds each shown service's "
    "program version (every service, Windows' own included). " WP_VERSION_NOTE " The server changes nothing: changing a "
    "service's start type (services.msc > the service > Startup type) is the user's step.",
    wp_schema_services_overview_input,
    wp_schema_services_overview_output,
    handler,
};
