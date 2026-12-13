/*
 * snapshot_sections.c - system_snapshot's data.host, data.cpu, data.memory and
 * data.volumes, built from one window (tools/snapshot_parts.h). Pure, like the handler.
 */
#include <stdio.h>
#include <string.h>

#include "core/platform.h"
#include "core/proc_delta.h"
#include "core/sys_counters.h"
#include "core/sys_delta.h"
#include "core/text.h"
#include "core/timefmt.h"
#include "tools/envelope.h"
#include "tools/proc_facts.h"
#include "tools/proc_rows.h"
#include "tools/snapshot_parts.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define ACCOUNTED_MIN 90.0
#define ACCOUNTED_MAX 110.0

/* ---- PDH figures ------------------------------------------------------------------- */

static wp_status add_counter(tool_call *call, envelope *env, yyjson_mut_val *o, const char *key,
                             const char *field, const sc_value *v, wp_status pdh_status, int decimals)
{
    char reason[200];
    if (v->ok) {
        return proc_rows_add_rate(call->doc, o, key, true, v->value, decimals) ? WP_OK : WP_ERR_NOMEM;
    }
    if (!yyjson_mut_obj_add_null(call->doc, o, key)) {
        return WP_ERR_NOMEM;
    }
    if (pdh_status != WP_OK) {
        (void)snprintf(reason, sizeof reason, "PDH query unavailable (%s)", wp_status_name(pdh_status));
    } else if (v->pdh_status != 0) {
        (void)snprintf(reason, sizeof reason, "PDH refused %s (status 0x%08X)", sys_counter_paths[v->source],
                       (unsigned)v->pdh_status);
    } else {
        (void)snprintf(reason, sizeof reason, "PDH returned no valid value for %s", sys_counter_paths[v->source]);
    }
    return envelope_degraded(env, call, field, reason);
}

/* ---- sections ---------------------------------------------------------------------- */

/* Phase 12 item 2: {"utc", "kind"} of a power-on, or null. */
static yyjson_mut_val *power_on_json(yyjson_mut_doc *doc, bool has, pl_kind kind, uint64_t ft)
{
    yyjson_mut_val *o;
    char buf[32];
    if (!has) return yyjson_mut_null(doc);
    o = yyjson_mut_obj(doc);
    wp_filetime_to_iso(ft, buf, sizeof buf);
    if (o == NULL || !yyjson_mut_obj_add_strcpy(doc, o, "utc", buf) ||
        !yyjson_mut_obj_add_str(doc, o, "kind", pl_kind_names[kind])) {
        return NULL;
    }
    return o;
}

/* running_s, last_power_on and last_start_from_off (build\p12-batch3.md U2-U4; the log is read only
 * when power_cache.h says so, batch 4 C1-C3). When the two power-on fields cannot be given they are
 * null, with one degraded[] reason for both. */
static wp_status add_power(tool_call *call, envelope *env, tool_ctx *ctx, yyjson_mut_val *host)
{
    power_facts f;
    wp_status st;
    if ((st = power_cache_get(&ctx->power, ctx->ops, call->arena, &f)) != WP_OK) return st;
    if (!yyjson_mut_obj_add_uint(call->doc, host, "running_s", f.running_s) ||
        !yyjson_mut_obj_add_val(call->doc, host, "last_power_on",
                                power_on_json(call->doc, f.known && f.has_last, f.last_kind, f.last_ft)) ||
        !yyjson_mut_obj_add_val(call->doc, host, "last_start_from_off",
                                power_on_json(call->doc, f.known && f.has_off, f.off_kind, f.off_ft))) {
        return WP_ERR_NOMEM;
    }
    if (f.read_now) log_msg(ctx->log, LOG_DEBUG, "system_snapshot: power-on facts read from the System log");
    if (!f.known) {
        char reason[120];
        if (f.win_error != 0u) {
            (void)snprintf(reason, sizeof reason, "%s (Win32 error %u)", f.why_not, (unsigned)f.win_error);
        } else {
            (void)snprintf(reason, sizeof reason, "%s", f.why_not != NULL ? f.why_not : "not available");
        }
        if ((st = envelope_degraded(env, call, "host.last_power_on", reason)) != WP_OK ||
            (st = envelope_degraded(env, call, "host.last_start_from_off", reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

wp_status snap_add_host(tool_call *call, envelope *env, tool_ctx *ctx, const sys_snapshot *s)
{
    yyjson_mut_val *host = yyjson_mut_obj(call->doc);
    char *plan = NULL;
    uint32_t plan_error = 0;
    wp_status st;

    if (host == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = ctx->ops->power_plan_read(call->arena, &plan, &plan_error)) != WP_OK) {
        return st;
    }
    if (!yyjson_mut_obj_add_uint(call->doc, host, "logical_cores", s->logical_processors) ||
        !yyjson_mut_obj_add_uint(call->doc, host, "physical_cores", s->physical_cores) ||
        !yyjson_mut_obj_add_uint(call->doc, host, "uptime_s", s->uptime_ms / 1000u) ||
        !proc_facts_add_text(call->doc, host, "power_plan", plan, POWER_PLAN_MAX_CHARS, TEXT_KEEP_SPACES,
                             call->arena) ||
        !yyjson_mut_obj_add_val(call->doc, env->data, "host", host)) {
        return WP_ERR_NOMEM;
    }
    if ((st = add_power(call, env, ctx, host)) != WP_OK) return st;
    if (s->physical_cores == 0 &&
        (st = envelope_degraded(env, call, "host.physical_cores", "could not be read (0 reported)")) != WP_OK) {
        return st;
    }
    if (plan == NULL) {
        char reason[96];
        (void)snprintf(reason, sizeof reason, "active power plan unavailable (Win32 error %u)", (unsigned)plan_error);
        if ((st = envelope_degraded(env, call, "host.power_plan", reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

wp_status snap_add_cpu(tool_call *call, envelope *env, const snap_sample *s, const sys_counters *c)
{
    yyjson_mut_val *cpu = yyjson_mut_obj(call->doc);
    sys_delta d;
    wp_status st;
    char reason[160];

    if (cpu == NULL) {
        return WP_ERR_NOMEM;
    }
    if (sys_delta_compute(&s->sys0, &s->sys1, &d) != WP_OK) {
        memset(&d, 0, sizeof d);
    }
    if (!proc_rows_add_rate(call->doc, cpu, "total_pct", d.rates_valid, d.cpu_total_pct, 2)) {
        return WP_ERR_NOMEM;
    }
    if (!d.rates_valid &&
        (st = envelope_degraded(env, call, "cpu.total_pct", "zero-length window or no CPU time accounted")) != WP_OK) {
        return st;
    }
    /* The self-check (DESIGN: dump-only fields that still reach the reader when they matter). */
    if (d.rates_valid && (d.counters_went_backwards || d.accounted_pct < ACCOUNTED_MIN || d.accounted_pct > ACCOUNTED_MAX)) {
        if (d.counters_went_backwards) {
            (void)snprintf(reason, sizeof reason, "CPU figures unreliable this window: a CPU time counter went backwards");
        } else {
            (void)snprintf(reason, sizeof reason,
                           "CPU figures unreliable this window: %.1f%% of the CPU time was accounted for (expected 90-110)",
                           d.accounted_pct);
        }
        if ((st = envelope_degraded(env, call, "cpu", reason)) != WP_OK) {
            return st;
        }
    }
    if ((st = add_counter(call, env, cpu, "max_core_pct", "cpu.max_core_pct", &c->max_core_pct, s->pdh_status, 2)) != WP_OK) {
        return st;
    }
    if (!(c->max_core_pct.ok ? yyjson_mut_obj_add_uint(call->doc, cpu, "max_core_group", c->max_core_group) &&
                                   yyjson_mut_obj_add_uint(call->doc, cpu, "max_core_number", c->max_core_number)
                             : yyjson_mut_obj_add_null(call->doc, cpu, "max_core_group") &&
                                   yyjson_mut_obj_add_null(call->doc, cpu, "max_core_number"))) {
        return WP_ERR_NOMEM;
    }
    if ((st = add_counter(call, env, cpu, "dpc_pct", "cpu.dpc_pct", &c->dpc_pct, s->pdh_status, 2)) != WP_OK ||
        (st = add_counter(call, env, cpu, "interrupt_pct", "cpu.interrupt_pct", &c->interrupt_pct, s->pdh_status, 2)) != WP_OK ||
        (st = add_counter(call, env, cpu, "perf_pct", "cpu.perf_pct", &c->perf_pct, s->pdh_status, 1)) != WP_OK ||
        (st = add_counter(call, env, cpu, "ctx_switches_per_s", "cpu.ctx_switches_per_s", &c->ctx_switches_per_s,
                          s->pdh_status, 0)) != WP_OK) {
        return st;
    }
    return yyjson_mut_obj_add_val(call->doc, env->data, "cpu", cpu) ? WP_OK : WP_ERR_NOMEM;
}

wp_status snap_add_memory(tool_call *call, envelope *env, const snap_sample *s, const sys_counters *c)
{
    yyjson_mut_val *mem = yyjson_mut_obj(call->doc);
    const sys_snapshot *m = &s->sys1;
    wp_status st;
    if (mem == NULL ||
        !yyjson_mut_obj_add_uint(call->doc, mem, "total_bytes", m->physical_total_bytes) ||
        !yyjson_mut_obj_add_uint(call->doc, mem, "available_bytes", m->physical_available_bytes) ||
        !yyjson_mut_obj_add_uint(call->doc, mem, "commit_bytes", m->commit_bytes) ||
        !yyjson_mut_obj_add_uint(call->doc, mem, "commit_limit_bytes", m->commit_limit_bytes) ||
        !yyjson_mut_obj_add_uint(call->doc, mem, "load_pct", m->memory_load_pct)) {
        return WP_ERR_NOMEM;
    }
    if (c->standby_bytes.ok) {
        if (!yyjson_mut_obj_add_uint(call->doc, mem, "standby_bytes", (uint64_t)c->standby_bytes.value)) {
            return WP_ERR_NOMEM;
        }
    } else if ((st = add_counter(call, env, mem, "standby_bytes", "memory.standby_bytes", &c->standby_bytes,
                                 s->pdh_status, 0)) != WP_OK) {
        return st;
    }
    if ((st = add_counter(call, env, mem, "hard_faults_per_s", "memory.hard_faults_per_s", &c->hard_faults_per_s,
                          s->pdh_status, 1)) != WP_OK ||
        (st = add_counter(call, env, mem, "pages_input_per_s", "memory.pages_input_per_s", &c->pages_input_per_s,
                          s->pdh_status, 1)) != WP_OK) {
        return st;
    }
    return yyjson_mut_obj_add_val(call->doc, env->data, "memory", mem) ? WP_OK : WP_ERR_NOMEM;
}

wp_status snap_add_volumes(tool_call *call, envelope *env, tool_ctx *ctx)
{
    volume_list v;
    yyjson_mut_val *arr = yyjson_mut_arr(call->doc);
    char reason[160];
    size_t i;
    wp_status st;

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = ctx->ops->volumes_read(call->arena, &v)) != WP_OK) {
        return st;
    }
    if (v.list_error != 0) {
        (void)snprintf(reason, sizeof reason, "GetLogicalDriveStringsW failed (Win32 error %u)", (unsigned)v.list_error);
        if ((st = envelope_degraded(env, call, "volumes", reason)) != WP_OK) {
            return st;
        }
    }
    for (i = 0; i < v.count && i < VOL_MAX; i++) {
        const volume_info *x = &v.items[i];
        char root[8];
        yyjson_mut_val *o;
        (void)text_clean(root, sizeof root, x->root, strlen(x->root), 3u, 0u); /* always "X:\" */
        if (!x->space_ok) {
            /* No size, no row: total_bytes and free_bytes are what the row is for. */
            (void)snprintf(reason, sizeof reason, "%s left out: GetDiskFreeSpaceExW failed (Win32 error %u)", root,
                           (unsigned)x->space_error);
            if ((st = envelope_degraded(env, call, "volumes", reason)) != WP_OK) {
                return st;
            }
            continue;
        }
        o = yyjson_mut_obj(call->doc);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(call->doc, o, "root", root) ||
            !proc_facts_add_text(call->doc, o, "label", x->info_ok ? x->label : NULL, VOL_LABEL_MAX_CHARS,
                                 TEXT_KEEP_SPACES, call->arena) ||
            !proc_facts_add_text(call->doc, o, "file_system", x->info_ok ? x->file_system : NULL, VOL_FS_MAX_CHARS,
                                 0u, call->arena) ||
            !yyjson_mut_obj_add_uint(call->doc, o, "total_bytes", x->total_bytes) ||
            !yyjson_mut_obj_add_uint(call->doc, o, "free_bytes", x->free_bytes) ||
            !proc_rows_add_rate(call->doc, o, "free_pct", true,
                                x->total_bytes > 0 ? (double)x->free_bytes * 100.0 / (double)x->total_bytes : 0.0, 1) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
        if (!x->info_ok) {
            (void)snprintf(reason, sizeof reason, "%s label and file system: GetVolumeInformationW failed (Win32 error %u)",
                           root, (unsigned)x->info_error);
            if ((st = envelope_degraded(env, call, "volumes", reason)) != WP_OK) {
                return st;
            }
        }
    }
    return yyjson_mut_obj_add_val(call->doc, env->data, "volumes", arr) ? WP_OK : WP_ERR_NOMEM;
}
