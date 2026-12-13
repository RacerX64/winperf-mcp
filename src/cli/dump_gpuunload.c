/*
 * dump_gpuunload.c - `--dump gpuunload` (Phase 9, item 3, Issue #31): what unloading the GPU
 * vendor library would buy and cost, measured before anything about D9 is proposed. Changes
 * nothing in how the server runs: it loads, reads and unloads the library in this dump process
 * only, exactly as the server's slot does (gpu_vendor_ops open / match / read / close).
 *
 * Arguments:
 *   cycles     50    load-read-unload cycles (1-200)
 *   settle_ms  2000  wait before the baseline, after the first unload and at the end, so the
 *                    library's own threads can finish exiting (0-10000)
 *   reads      10    timed readings while it stays loaded, in the first cycle (1-100)
 *
 * Reported: the time to load, the first reading after a load, a reading while it stays
 * loaded, and the unload; private bytes, working set, handles, threads and modules before, with
 * the library loaded, right after unloading and after the wait; the modules the load added and
 * the ones still there after the unload; and the same figures after every cycle, for leaks.
 */
#include <stdio.h>
#include <string.h>

#include "cli/dump.h"
#include "core/arena.h"
#include "core/gpu_adapters.h"
#include "core/gpu_vendor.h"
#include "core/platform.h"
#include "core/self_usage.h"

const char *const gpuunload_keys[] = {"cycles", "settle_ms", "reads"};
const size_t gpuunload_key_count = sizeof gpuunload_keys / sizeof gpuunload_keys[0];

typedef struct cycle {
    bool opened;
    uint64_t open_us, first_read_us, close_us;
    bool read_ok;             /* the first reading had a temperature */
    self_usage after_open, after_close;
} cycle;

typedef char module_name[SELF_MODULE_NAME_MAX];

static yyjson_mut_val *usage_json(yyjson_mut_doc *doc, const self_usage *u)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "private_kib", u->private_bytes / 1024u) ||
        !yyjson_mut_obj_add_uint(doc, o, "working_set_kib", u->working_set / 1024u) ||
        !yyjson_mut_obj_add_uint(doc, o, "handles", u->handles) || !yyjson_mut_obj_add_uint(doc, o, "threads", u->threads) ||
        !yyjson_mut_obj_add_uint(doc, o, "modules", u->modules)) {
        return NULL;
    }
    return o;
}

static bool has_name(module_name *list, size_t n, const char *name)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (strcmp(list[i], name) == 0) return true;
    }
    return false;
}

/* Names in `b` that are not in `a`; with `only_in` set, only those also in it. */
static yyjson_mut_val *module_diff(yyjson_mut_doc *doc, module_name *a, size_t na, module_name *b, size_t nb,
                                   module_name *only_in, size_t no)
{
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    size_t i;
    for (i = 0; arr != NULL && i < nb; i++) {
        if (has_name(a, na, b[i]) || (only_in != NULL && !has_name(only_in, no, b[i]))) continue;
        if (!yyjson_mut_arr_add_strcpy(doc, arr, b[i])) return NULL;
    }
    return arr;
}

static double ms(uint64_t us) { return dump_round((double)us / 1000.0, 2); }

wp_status dump_gpuunload(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    uint32_t cycles, settle_ms, reads, k;
    gpu_adapter_list *adapters = arena_alloc(ctx->arena, sizeof *adapters);
    module_name *m0 = arena_alloc(ctx->arena, SELF_MODULES_MAX * sizeof *m0);
    module_name *m_open = arena_alloc(ctx->arena, SELF_MODULES_MAX * sizeof *m_open);
    module_name *m_after = arena_alloc(ctx->arena, SELF_MODULES_MAX * sizeof *m_after);
    size_t n0 = 0, n_open = 0, n_after = 0, i;
    const gpu_adapter *g = NULL;
    const gpu_vendor_ops *ops = NULL;
    cycle *cy;
    self_usage base, settled, final;
    uint64_t steady_min = UINT64_MAX, steady_sum = 0;
    yyjson_mut_val *arr, *first, *o;
    wp_status st;

    if ((st = dump_arg_uint(ctx, "cycles", 50, 1, 200, &cycles)) != WP_OK ||
        (st = dump_arg_uint(ctx, "settle_ms", 2000, 0, 10000, &settle_ms)) != WP_OK ||
        (st = dump_arg_uint(ctx, "reads", 10, 1, 100, &reads)) != WP_OK) {
        return st;
    }
    if (adapters == NULL || m0 == NULL || m_open == NULL || m_after == NULL ||
        (cy = arena_alloc(ctx->arena, cycles * sizeof *cy)) == NULL) {
        return WP_ERR_NOMEM;
    }
    memset(cy, 0, cycles * sizeof *cy);
    (void)gpu_adapters_read(adapters); /* before the baseline: DXGI is not the library's cost */
    for (i = 0; i < adapters->count && ops == NULL; i++) {
        if (!adapters->items[i].software && (ops = gpu_vendor_for(adapters->items[i].vendor_id)) != NULL) {
            g = &adapters->items[i];
        }
    }
    if (ops == NULL) {
        (void)snprintf(ctx->error, sizeof ctx->error, "%s", "no hardware adapter with a vendor library");
        return WP_ERR_INVALID;
    }

    self_sleep_ms(settle_ms);
    (void)self_usage_read(&base);
    n0 = self_modules(m0, SELF_MODULES_MAX);

    for (k = 0; k < cycles; k++) {
        arena a;
        void *state = NULL;
        char why[160] = "";
        gpu_vendor_reading r;
        int dev;
        uint64_t t0;

        arena_init(&a, 64u * 1024u); /* GPU_VENDOR_ARENA_CAP, as the server's slot */
        t0 = platform_steady_us();
        cy[k].opened = ops->open(&a, &state, why, sizeof why);
        cy[k].open_us = platform_steady_us() - t0;
        if (!cy[k].opened) {
            arena_free(&a);
            (void)snprintf(ctx->error, sizeof ctx->error, "cycle %u: %s", (unsigned)(k + 1u), why);
            return WP_ERR_IO;
        }
        (void)self_usage_read(&cy[k].after_open);
        if (k == 0) n_open = self_modules(m_open, SELF_MODULES_MAX);
        dev = ops->match(state, g);
        t0 = platform_steady_us();
        ops->read(state, dev, &r);
        cy[k].first_read_us = platform_steady_us() - t0;
        cy[k].read_ok = r.temp_ok;
        for (i = 0; k == 0 && i < reads; i++) { /* while it stays loaded, as D9 keeps it */
            uint64_t us;
            t0 = platform_steady_us();
            ops->read(state, dev, &r);
            us = platform_steady_us() - t0;
            steady_sum += us;
            if (us < steady_min) steady_min = us;
        }
        t0 = platform_steady_us();
        ops->close(state);
        cy[k].close_us = platform_steady_us() - t0;
        arena_free(&a);
        (void)self_usage_read(&cy[k].after_close);
        if (k == 0) {
            self_sleep_ms(settle_ms);
            (void)self_usage_read(&settled);
            n_after = self_modules(m_after, SELF_MODULES_MAX);
        }
    }
    self_sleep_ms(settle_ms);
    (void)self_usage_read(&final);

    first = yyjson_mut_obj(doc);
    arr = yyjson_mut_arr(doc);
    if (first == NULL || arr == NULL || !yyjson_mut_obj_add_strcpy(doc, ctx->root, "adapter", g->name) ||
        !yyjson_mut_obj_add_str(doc, ctx->root, "library", ops->source) ||
        !yyjson_mut_obj_add_uint(doc, ctx->root, "cycles", cycles) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "before", usage_json(doc, &base)) ||
        !yyjson_mut_obj_add_real(doc, first, "load_ms", ms(cy[0].open_us)) ||
        !yyjson_mut_obj_add_real(doc, first, "first_read_ms", ms(cy[0].first_read_us)) ||
        !yyjson_mut_obj_add_real(doc, first, "loaded_read_ms_min", ms(steady_min)) ||
        !yyjson_mut_obj_add_real(doc, first, "loaded_read_ms_mean", ms(steady_sum / reads)) ||
        !yyjson_mut_obj_add_real(doc, first, "unload_ms", ms(cy[0].close_us)) ||
        !yyjson_mut_obj_add_bool(doc, first, "reading_ok", cy[0].read_ok) ||
        !yyjson_mut_obj_add_val(doc, first, "loaded", usage_json(doc, &cy[0].after_open)) ||
        !yyjson_mut_obj_add_val(doc, first, "unloaded", usage_json(doc, &cy[0].after_close)) ||
        !yyjson_mut_obj_add_val(doc, first, "unloaded_after_wait", usage_json(doc, &settled)) ||
        !yyjson_mut_obj_add_val(doc, first, "modules_added_by_load", module_diff(doc, m0, n0, m_open, n_open, NULL, 0)) ||
        !yyjson_mut_obj_add_val(doc, first, "modules_left_after_unload",
                                module_diff(doc, m0, n0, m_after, n_after, m_open, n_open)) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "first_cycle", first)) {
        return WP_ERR_NOMEM;
    }
    for (k = 0; k < cycles; k++) {
        o = yyjson_mut_obj(doc);
        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "cycle", k + 1u) ||
            !yyjson_mut_obj_add_real(doc, o, "load_ms", ms(cy[k].open_us)) ||
            !yyjson_mut_obj_add_real(doc, o, "first_read_ms", ms(cy[k].first_read_us)) ||
            !yyjson_mut_obj_add_real(doc, o, "unload_ms", ms(cy[k].close_us)) ||
            !yyjson_mut_obj_add_bool(doc, o, "reading_ok", cy[k].read_ok) ||
            !yyjson_mut_obj_add_uint(doc, o, "loaded_private_kib", cy[k].after_open.private_bytes / 1024u) ||
            !yyjson_mut_obj_add_uint(doc, o, "unloaded_private_kib", cy[k].after_close.private_bytes / 1024u) ||
            !yyjson_mut_obj_add_uint(doc, o, "unloaded_handles", cy[k].after_close.handles) ||
            !yyjson_mut_obj_add_uint(doc, o, "unloaded_threads", cy[k].after_close.threads) ||
            !yyjson_mut_obj_add_uint(doc, o, "unloaded_modules", cy[k].after_close.modules) ||
            !yyjson_mut_arr_append(arr, o)) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "per_cycle", arr) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "after_last_unload_and_wait", usage_json(doc, &final))
               ? WP_OK
               : WP_ERR_NOMEM;
}
