/*
 * dump_gpu.c - `--dump gpu` (Phase 4, step 1): measure, before any tool depends on it,
 * what the GPU counters really look like on this machine. Their instance names, how many
 * there are, whether every name parses, how long PDH takes to read them, which adapters
 * DXGI lists (and whether their LUIDs are the ones the counters name), and whether
 * nvml.dll loads from the system directory (dump_gpu_vendor.c: the NVML probe, and each
 * adapter's vendor reading). Sources and findings: COLLECTOR_NOTES §10.
 *
 * Arguments: window_ms 2000 (100-10000), the window of the engine utilisation rate.
 */
#include <stdlib.h>
#include <string.h>

#include "cli/dump.h"
#include "core/gpu_adapters.h"
#include "core/gpu_counters.h"
#include "core/pdh_set.h"
#include "core/platform.h"
#include "core/proc_snapshot.h" /* proc_window_sleep */

#define SAMPLES 3u        /* raw names shown per counter */
#define BAD_SAMPLES 5u    /* names that did not parse, shown per counter */
#define TOP 10u

/* The kind of instance each counter must have. */
static const gpu_inst_kind expected_kind[GC_COUNT] = {
    GPU_INST_ENGINE, GPU_INST_PROCESS, GPU_INST_PROCESS, GPU_INST_ADAPTER, GPU_INST_ADAPTER,
};

typedef struct parsed {
    gpu_instance g;
    double value;
    bool ok;
} parsed;

static void luid_text(char *buf, size_t cap, uint32_t high, uint32_t low)
{
    (void)snprintf(buf, cap, "0x%08X_0x%08X", (unsigned)high, (unsigned)low);
}

/* Parse every instance of one counter into `p` (r->count entries). */
static parsed *parse_all(arena *a, const pdh_result *r, gpu_inst_kind want)
{
    parsed *p = arena_alloc(a, (r->count > 0 ? r->count : 1u) * sizeof *p);
    size_t i;
    for (i = 0; p != NULL && i < r->count; i++) {
        p[i].ok = gpu_parse_instance(r->items[i].instance, &p[i].g) && p[i].g.kind == want && r->items[i].valid;
        p[i].value = r->items[i].value;
    }
    return p;
}

static yyjson_mut_val *counter_json(yyjson_mut_doc *doc, const pdh_result *r, const parsed *p)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *samples = yyjson_mut_arr(doc), *bad = yyjson_mut_arr(doc);
    size_t i, valid = 0, cut = 0, ok = 0, longest = 0, shown_bad = 0;
    char status[16];
    if (o == NULL || samples == NULL || bad == NULL) {
        return NULL;
    }
    for (i = 0; i < r->count; i++) {
        size_t len = strlen(r->items[i].instance);
        valid += r->items[i].valid ? 1u : 0u;
        cut += r->items[i].instance_cut ? 1u : 0u;
        ok += p[i].ok ? 1u : 0u;
        longest = len > longest ? len : longest;
        if (i < SAMPLES && !yyjson_mut_arr_add_strcpy(doc, samples, r->items[i].instance)) {
            return NULL;
        }
        if (!p[i].ok && shown_bad++ < BAD_SAMPLES && !yyjson_mut_arr_add_strcpy(doc, bad, r->items[i].instance)) {
            return NULL;
        }
    }
    (void)snprintf(status, sizeof status, "0x%08X", (unsigned)r->pdh_status);
    if (!yyjson_mut_obj_add_str(doc, o, "path", r->path) || !yyjson_mut_obj_add_bool(doc, o, "ok", r->ok) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "pdh_status", status) ||
        !yyjson_mut_obj_add_uint(doc, o, "instances", r->count) ||
        !yyjson_mut_obj_add_uint(doc, o, "valid", valid) ||
        !yyjson_mut_obj_add_uint(doc, o, "parsed", ok) ||
        !yyjson_mut_obj_add_uint(doc, o, "names_cut", cut) ||
        !yyjson_mut_obj_add_uint(doc, o, "longest_name_bytes", longest) ||
        !yyjson_mut_obj_add_val(doc, o, "samples", samples) ||
        !yyjson_mut_obj_add_val(doc, o, "not_parsed_samples", bad)) {
        return NULL;
    }
    return o;
}

/* ---- the engine counter: totals per engine (the busiest is Task Manager's GPU %) ------- */

typedef struct engine_sum {
    gpu_instance g;     /* luid, phys, eng and engtype of the engine */
    double pct;         /* summed over every process's instance of it */
    size_t instances;
} engine_sum;

/* Parsed first, then by (luid, phys, eng): instances of one engine end up side by side. */
static int cmp_engine(const void *x, const void *y)
{
    const parsed *a = x, *b = y;
    if (a->ok != b->ok) return a->ok ? -1 : 1;
    if (a->g.luid_high != b->g.luid_high) return a->g.luid_high < b->g.luid_high ? -1 : 1;
    if (a->g.luid_low != b->g.luid_low) return a->g.luid_low < b->g.luid_low ? -1 : 1;
    if (a->g.phys != b->g.phys) return a->g.phys < b->g.phys ? -1 : 1;
    if (a->g.eng != b->g.eng) return a->g.eng < b->g.eng ? -1 : 1;
    return 0;
}

static bool same_engine(const gpu_instance *a, const gpu_instance *b)
{
    return a->luid_high == b->luid_high && a->luid_low == b->luid_low && a->phys == b->phys && a->eng == b->eng;
}

static int cmp_parsed_value(const void *x, const void *y)
{
    const parsed *a = x, *b = y;
    if (a->ok != b->ok) return a->ok ? -1 : 1;
    return a->value > b->value ? -1 : (a->value < b->value ? 1 : 0);
}

static int cmp_sum_value(const void *x, const void *y)
{
    const engine_sum *a = x, *b = y;
    return a->pct > b->pct ? -1 : (a->pct < b->pct ? 1 : 0);
}

static int cmp_u32(const void *x, const void *y)
{
    uint32_t a = *(const uint32_t *)x, b = *(const uint32_t *)y;
    return a < b ? -1 : (a > b ? 1 : 0);
}

static bool add_row(yyjson_mut_doc *doc, yyjson_mut_val *arr, const gpu_instance *g, bool with_pid, double pct,
                    size_t instances)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    char luid[32];
    luid_text(luid, sizeof luid, g->luid_high, g->luid_low);
    return o != NULL && (!with_pid || yyjson_mut_obj_add_uint(doc, o, "pid", g->pid)) &&
           yyjson_mut_obj_add_strcpy(doc, o, "luid", luid) && yyjson_mut_obj_add_uint(doc, o, "phys", g->phys) &&
           yyjson_mut_obj_add_uint(doc, o, "eng", g->eng) && yyjson_mut_obj_add_strcpy(doc, o, "engtype", g->engtype) &&
           yyjson_mut_obj_add_real(doc, o, "pct", dump_round(pct, 2)) &&
           (with_pid || yyjson_mut_obj_add_uint(doc, o, "instances", instances)) && yyjson_mut_arr_append(arr, o);
}

/* "engines": one row per (luid, phys, eng), summed over processes, busiest first (all of
 * them: a GPU has a few dozen). "top_instances": the busiest single (process, engine)
 * instances. "distinct_pids": how many processes have engine instances. */
static wp_status add_engines(dump_ctx *ctx, parsed *p, size_t n)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *engines = yyjson_mut_arr(doc), *top = yyjson_mut_arr(doc), *o = yyjson_mut_obj(doc);
    engine_sum *sums = arena_alloc(ctx->arena, (n > 0 ? n : 1u) * sizeof *sums);
    uint32_t *pids = arena_alloc(ctx->arena, (n > 0 ? n : 1u) * sizeof *pids);
    size_t i, k = 0, m = 0, distinct = 0;

    if (engines == NULL || top == NULL || o == NULL || sums == NULL || pids == NULL) {
        return WP_ERR_NOMEM;
    }
    qsort(p, n, sizeof *p, cmp_engine);
    for (i = 0; i < n && p[i].ok; i++) {
        if (k == 0 || !same_engine(&sums[k - 1u].g, &p[i].g)) {
            sums[k].g = p[i].g;
            sums[k].pct = 0.0;
            sums[k].instances = 0;
            k++;
        }
        sums[k - 1u].pct += p[i].value;
        sums[k - 1u].instances++;
        pids[m++] = p[i].g.pid;
    }
    qsort(sums, k, sizeof *sums, cmp_sum_value);
    for (i = 0; i < k; i++) {
        if (!add_row(doc, engines, &sums[i].g, false, sums[i].pct, sums[i].instances)) {
            return WP_ERR_NOMEM;
        }
    }
    qsort(pids, m, sizeof *pids, cmp_u32);
    for (i = 0; i < m; i++) {
        distinct += (i == 0 || pids[i] != pids[i - 1u]) ? 1u : 0u;
    }
    qsort(p, n, sizeof *p, cmp_parsed_value);
    for (i = 0; i < n && i < TOP && p[i].ok; i++) {
        if (!add_row(doc, top, &p[i].g, true, p[i].value, 1)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "distinct_pids", distinct) ||
        !yyjson_mut_obj_add_uint(doc, o, "engine_count", k) ||
        !yyjson_mut_obj_add_val(doc, o, "engines", engines) ||
        !yyjson_mut_obj_add_val(doc, o, "top_instances", top) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "engine_util", o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

/* Adapter memory per LUID, as the counters report it, for comparison with DXGI's sizes. */
static wp_status add_adapter_memory(dump_ctx *ctx, const parsed *ded, size_t nd, const parsed *sh, size_t ns)
{
    yyjson_mut_val *arr = yyjson_mut_arr(ctx->doc);
    size_t i, j;
    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < nd; i++) {
        yyjson_mut_val *o = yyjson_mut_obj(ctx->doc);
        char luid[32];
        double shared = -1.0;
        if (!ded[i].ok) {
            continue;
        }
        for (j = 0; j < ns; j++) {
            if (sh[j].ok && sh[j].g.luid_high == ded[i].g.luid_high && sh[j].g.luid_low == ded[i].g.luid_low &&
                sh[j].g.phys == ded[i].g.phys) {
                shared = sh[j].value;
            }
        }
        luid_text(luid, sizeof luid, ded[i].g.luid_high, ded[i].g.luid_low);
        if (o == NULL || !yyjson_mut_obj_add_strcpy(ctx->doc, o, "luid", luid) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "phys", ded[i].g.phys) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "dedicated_used_bytes", (uint64_t)ded[i].value) ||
            !(shared >= 0.0 ? yyjson_mut_obj_add_uint(ctx->doc, o, "shared_used_bytes", (uint64_t)shared)
                            : yyjson_mut_obj_add_null(ctx->doc, o, "shared_used_bytes")) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(ctx->doc, ctx->root, "adapter_memory", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- DXGI and NVML ---------------------------------------------------------------------- */

/* The LUIDs that appear in the engine counter, and whether DXGI lists each. */
static bool luid_seen(const parsed *p, size_t n, uint32_t high, uint32_t low)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (p[i].ok && p[i].g.luid_high == high && p[i].g.luid_low == low) {
            return true;
        }
    }
    return false;
}

static wp_status add_adapters(dump_ctx *ctx, const parsed *eng, size_t n, uint64_t *us, gpu_adapter_list **out)
{
    gpu_adapter_list *l = arena_alloc(ctx->arena, sizeof *l);
    yyjson_mut_val *arr = yyjson_mut_arr(ctx->doc);
    uint64_t t0;
    wp_status st;
    size_t i;
    if (l == NULL || arr == NULL) {
        return WP_ERR_NOMEM;
    }
    *out = l;
    t0 = platform_steady_us();
    st = gpu_adapters_read(l);
    *us = platform_steady_us() - t0;
    if (st != WP_OK) {
        char reason[96];
        (void)snprintf(reason, sizeof reason, "%s failed (HRESULT 0x%08X)", l->failed_call, (unsigned)l->hresult);
        if (!dump_degraded(ctx, "adapters", reason)) {
            return WP_ERR_NOMEM;
        }
    }
    for (i = 0; i < l->count; i++) {
        const gpu_adapter *g = &l->items[i];
        yyjson_mut_val *o = yyjson_mut_obj(ctx->doc);
        char luid[32], ids[64];
        luid_text(luid, sizeof luid, g->luid_high, g->luid_low);
        (void)snprintf(ids, sizeof ids, "0x%04X 0x%04X 0x%08X rev %u", (unsigned)g->vendor_id, (unsigned)g->device_id,
                       (unsigned)g->subsys_id, (unsigned)g->revision);
        if (o == NULL || !yyjson_mut_obj_add_uint(ctx->doc, o, "index", i) ||
            !yyjson_mut_obj_add_strcpy(ctx->doc, o, "name", g->name) ||
            !yyjson_mut_obj_add_strcpy(ctx->doc, o, "pci_vendor_device_subsys", ids) ||
            !yyjson_mut_obj_add_strcpy(ctx->doc, o, "luid", luid) ||
            !yyjson_mut_obj_add_bool(ctx->doc, o, "luid_in_engine_counters", luid_seen(eng, n, g->luid_high, g->luid_low)) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "dedicated_video_bytes", g->dedicated_video_bytes) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "dedicated_system_bytes", g->dedicated_system_bytes) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "shared_system_bytes", g->shared_system_bytes) ||
            !yyjson_mut_obj_add_uint(ctx->doc, o, "flags", g->flags) ||
            !yyjson_mut_obj_add_bool(ctx->doc, o, "software", g->software) ||
            !dump_gpu_location(ctx, o, g) || !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(ctx->doc, ctx->root, "adapters", arr) ? WP_OK : WP_ERR_NOMEM;
}

/* ---- the collector ------------------------------------------------------------------------ */

wp_status dump_gpu(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    system_args args;
    pdh_set *set = NULL;
    pdh_result results[GC_COUNT];
    parsed *p[GC_COUNT];
    gpu_adapter_list *adapters = NULL;
    uint64_t t0, open_us, c1_us, c2_us = 0, read_us, read_cpu_us, dxgi_us = 0, w0, w1 = 0;
    yyjson_mut_val *counters, *timing;
    size_t i;
    wp_status st;

    if ((st = dump_read_system_args(ctx, &args)) != WP_OK) {
        return st;
    }
    t0 = platform_steady_us();
    if ((st = pdh_set_open(ctx->arena, gpu_counter_paths, GC_COUNT, &set)) != WP_OK) {
        return st;
    }
    open_us = platform_steady_us() - t0; /* the open completes before the window starts */
    w0 = platform_steady_us(); /* the window runs from the start of one collect to the next */
    st = pdh_set_collect(set, NULL, NULL);
    c1_us = platform_steady_us() - w0;
    if (st == WP_OK) {
        proc_window_sleep(args.window_ms);
        w1 = platform_steady_us();
        st = pdh_set_collect(set, NULL, NULL);
        c2_us = platform_steady_us() - w1;
    }
    read_cpu_us = platform_process_cpu_us();
    t0 = platform_steady_us();
    if (st == WP_OK) {
        st = pdh_set_read(set, ctx->arena, results);
    }
    read_us = platform_steady_us() - t0;
    read_cpu_us = platform_process_cpu_us() - read_cpu_us;
    pdh_set_close(set);
    if (st != WP_OK) {
        return st;
    }

    counters = yyjson_mut_arr(doc);
    timing = yyjson_mut_obj(doc);
    if (counters == NULL || timing == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < GC_COUNT; i++) {
        if ((p[i] = parse_all(ctx->arena, &results[i], expected_kind[i])) == NULL ||
            !yyjson_mut_arr_append(counters, counter_json(doc, &results[i], p[i]))) {
            return WP_ERR_NOMEM;
        }
    }
    /* adapters before the engine rows are re-sorted, so luid_in_engine_counters can look */
    if ((st = add_adapters(ctx, p[GC_ENGINE_UTIL], results[GC_ENGINE_UTIL].count, &dxgi_us, &adapters)) != WP_OK ||
        (st = add_adapter_memory(ctx, p[GC_ADAPTER_DEDICATED], results[GC_ADAPTER_DEDICATED].count,
                                 p[GC_ADAPTER_SHARED], results[GC_ADAPTER_SHARED].count)) != WP_OK ||
        (st = add_engines(ctx, p[GC_ENGINE_UTIL], results[GC_ENGINE_UTIL].count)) != WP_OK ||
        (st = dump_gpu_vendor(ctx, adapters)) != WP_OK) {
        return st;
    }
    if (!yyjson_mut_obj_add_uint(doc, timing, "pdh_open_us", open_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "pdh_collect_first_us", c1_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "pdh_collect_second_us", c2_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "pdh_read_us", read_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "pdh_read_cpu_us", read_cpu_us) ||
        !yyjson_mut_obj_add_uint(doc, timing, "dxgi_us", dxgi_us) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_ms_requested", args.window_ms) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "window_us_actual", w1 > w0 ? w1 - w0 : 0) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "timing", timing) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "counters", counters)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}
