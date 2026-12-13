/*
 * dump_system.c - `--dump system`: machine-wide CPU over a window, plus memory and host
 * facts read at the end of the window.
 *
 * Arguments (docs/TOOLS.md "Developer mode"):
 *   window_ms  2000   100-10000
 */
#include "cli/dump.h"
#include "core/pdh_set.h"
#include "core/proc_snapshot.h" /* proc_window_sleep */
#include "core/sys_delta.h"

/* Memory lists that GetPerformanceInfo does not break down. Raw byte counts: one PDH
 * collection is enough (no rate is computed). */
enum { MEM_STANDBY_CORE, MEM_STANDBY_NORMAL, MEM_STANDBY_RESERVE, MEM_FREE_ZERO, MEM_MODIFIED, MEM_COUNT };
static const char *const mem_paths[MEM_COUNT] = {
    "\\Memory\\Standby Cache Core Bytes",
    "\\Memory\\Standby Cache Normal Priority Bytes",
    "\\Memory\\Standby Cache Reserve Bytes",
    "\\Memory\\Free & Zero Page List Bytes",
    "\\Memory\\Modified Page List Bytes",
};

static bool mem_known(const pdh_result *r)
{
    return r->ok && r->count == 1 && r->items[0].valid;
}

/*
 * Read the memory lists from an already-open query and add them to `mem`; refused
 * counters go to degraded[]. `st` is the status of opening the query (WP_OK or not).
 *
 * The query is opened before the window and collected right after the second
 * GetPerformanceInfo call, so the two memory readings are milliseconds apart. Opening a
 * PDH query takes 100+ ms; done at the end, it let fast-moving memory drift between the
 * readings (owner's ASan run, 2026-11-26: 179 MB apart; debug run: 32 MB).
 */
static wp_status add_memory_lists(dump_ctx *ctx, yyjson_mut_val *mem, pdh_set *set, wp_status st)
{
    yyjson_mut_doc *doc = ctx->doc;
    pdh_result r[MEM_COUNT];
    bool standby_ok;
    size_t i;

    if (st == WP_OK) {
        st = pdh_set_collect(set, NULL, NULL);
    }
    if (st == WP_OK) {
        st = pdh_set_read(set, ctx->arena, r);
    }
    pdh_set_close(set);
    if (st == WP_ERR_NOMEM) {
        return st;
    }
    if (st != WP_OK) {
        /* PDH itself unavailable: say so once, report the fields as unknown. */
        for (i = 0; i < MEM_COUNT; i++) {
            r[i].ok = false;
            r[i].count = 0;
        }
        if (!dump_degraded(ctx, "memory.standby_bytes", "PDH query could not be opened")) {
            return WP_ERR_NOMEM;
        }
    } else {
        for (i = 0; i < MEM_COUNT; i++) {
            if (!r[i].ok) {
                char reason[64];
                (void)snprintf(reason, sizeof reason, "PDH status 0x%08X", (unsigned)r[i].pdh_status);
                if (!dump_degraded(ctx, mem_paths[i], reason)) {
                    return WP_ERR_NOMEM;
                }
            }
        }
    }
    standby_ok = mem_known(&r[MEM_STANDBY_CORE]) && mem_known(&r[MEM_STANDBY_NORMAL]) &&
                 mem_known(&r[MEM_STANDBY_RESERVE]);
    if (!(standby_ok ? yyjson_mut_obj_add_uint(doc, mem, "standby_bytes",
                                              (uint64_t)(r[MEM_STANDBY_CORE].items[0].value +
                                                         r[MEM_STANDBY_NORMAL].items[0].value +
                                                         r[MEM_STANDBY_RESERVE].items[0].value))
                     : yyjson_mut_obj_add_null(doc, mem, "standby_bytes")) ||
        !(mem_known(&r[MEM_FREE_ZERO]) ? yyjson_mut_obj_add_uint(doc, mem, "free_zero_bytes",
                                                                 (uint64_t)r[MEM_FREE_ZERO].items[0].value)
                                       : yyjson_mut_obj_add_null(doc, mem, "free_zero_bytes")) ||
        !(mem_known(&r[MEM_MODIFIED]) ? yyjson_mut_obj_add_uint(doc, mem, "modified_bytes",
                                                                (uint64_t)r[MEM_MODIFIED].items[0].value)
                                      : yyjson_mut_obj_add_null(doc, mem, "modified_bytes"))) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

static bool add_pct(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool known, double v)
{
    return known ? yyjson_mut_obj_add_real(doc, o, key, dump_round(v, 2))
                 : yyjson_mut_obj_add_null(doc, o, key);
}

wp_status dump_system(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    system_args args;
    sys_snapshot before, after;
    sys_delta d;
    yyjson_mut_val *host, *cpu, *mem;
    pdh_set *mem_set = NULL;
    wp_status mem_open;
    wp_status st;

    if ((st = dump_read_system_args(ctx, &args)) != WP_OK) {
        return st;
    }
    /* The expensive part of PDH (opening the query, adding counters) happens here,
     * before the window, not between the two memory readings at the end. */
    mem_open = pdh_set_open(ctx->arena, mem_paths, MEM_COUNT, &mem_set);
    if (mem_open == WP_ERR_NOMEM) {
        return mem_open;
    }
    if ((st = sys_snapshot_take(ctx->arena, &before)) != WP_OK) {
        pdh_set_close(mem_set);
        return st;
    }
    proc_window_sleep(args.window_ms);
    if ((st = sys_snapshot_take(ctx->arena, &after)) != WP_OK) {
        pdh_set_close(mem_set);
        return st;
    }
    if ((st = sys_delta_compute(&before, &after, &d)) != WP_OK) {
        pdh_set_close(mem_set);
        return st;
    }

    host = yyjson_mut_obj(doc);
    cpu = yyjson_mut_obj(doc);
    mem = yyjson_mut_obj(doc);
    if (host == NULL || cpu == NULL || mem == NULL ||
        !yyjson_mut_obj_add_uint(doc, host, "logical_processors", after.logical_processors) ||
        !(after.physical_cores != 0 ? yyjson_mut_obj_add_uint(doc, host, "physical_cores", after.physical_cores)
                                    : yyjson_mut_obj_add_null(doc, host, "physical_cores")) ||
        !yyjson_mut_obj_add_uint(doc, host, "uptime_s", after.uptime_ms / 1000u) ||
        !yyjson_mut_obj_add_uint(doc, host, "process_count", after.process_count) ||
        !yyjson_mut_obj_add_uint(doc, host, "thread_count", after.thread_count) ||
        !yyjson_mut_obj_add_uint(doc, host, "handle_count", after.handle_count) ||

        !add_pct(doc, cpu, "total_pct", d.rates_valid, d.cpu_total_pct) ||
        !add_pct(doc, cpu, "user_pct", d.rates_valid, d.cpu_user_pct) ||
        !add_pct(doc, cpu, "kernel_pct", d.rates_valid, d.cpu_kernel_pct) ||
        !add_pct(doc, cpu, "idle_pct", d.rates_valid, d.cpu_idle_pct) ||
        !add_pct(doc, cpu, "accounted_pct", d.rates_valid, d.accounted_pct) ||
        !yyjson_mut_obj_add_bool(doc, cpu, "counters_went_backwards", d.counters_went_backwards) ||

        !yyjson_mut_obj_add_uint(doc, mem, "total_bytes", after.physical_total_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "available_bytes", after.physical_available_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "commit_bytes", after.commit_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "commit_limit_bytes", after.commit_limit_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "commit_peak_bytes", after.commit_peak_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "system_cache_bytes", after.system_cache_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "kernel_paged_bytes", after.kernel_paged_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "kernel_nonpaged_bytes", after.kernel_nonpaged_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "page_size_bytes", after.page_size_bytes) ||
        !yyjson_mut_obj_add_uint(doc, mem, "load_pct", after.memory_load_pct) ||

        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_requested", args.window_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_actual", (d.window_100ns + 5000u) / 10000u) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_us_actual", d.window_100ns / 10u) ||
        !yyjson_mut_obj_add_bool(doc, ctx->root, "rates_valid", d.rates_valid) ||
        !add_window_times(doc, ctx->root, before.system_time_100ns, after.system_time_100ns) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "host", host) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "cpu", cpu) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "memory", mem)) {
        pdh_set_close(mem_set);
        return WP_ERR_NOMEM;
    }
    return add_memory_lists(ctx, mem, mem_set, mem_open); /* closes mem_set */
}
