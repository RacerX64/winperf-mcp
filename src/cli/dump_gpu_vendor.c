/*
 * dump_gpu_vendor.c - the vendor half of `--dump gpu` (dump_gpu.c): each adapter's PCI
 * location (D3DKMT), the NVML probe, and for each hardware adapter with a vendor block,
 * which library device it matched and one reading. The reading is taken twice and the
 * second one timed: the first may include the library's own start-up work.
 */
#include <string.h>

#include "cli/dump.h"
#include "core/gpu_vendor.h"
#include "core/nvml.h"
#include "core/platform.h"

bool dump_gpu_location(dump_ctx *ctx, yyjson_mut_val *o, const gpu_adapter *g)
{
    yyjson_mut_doc *doc = ctx->doc;
    char status[16];
    if (g->has_location) {
        return yyjson_mut_obj_add_uint(doc, o, "pci_bus", g->bus) && yyjson_mut_obj_add_uint(doc, o, "pci_device", g->device) &&
               yyjson_mut_obj_add_uint(doc, o, "pci_function", g->function);
    }
    if (g->location_call == NULL) {
        return yyjson_mut_obj_add_null(doc, o, "pci_bus"); /* not looked up (software adapter) */
    }
    (void)snprintf(status, sizeof status, "0x%08X", (unsigned)g->location_status);
    return yyjson_mut_obj_add_null(doc, o, "pci_bus") && yyjson_mut_obj_add_str(doc, o, "location_failed_call", g->location_call) &&
           yyjson_mut_obj_add_strcpy(doc, o, "location_ntstatus", status);
}

static wp_status add_probe(dump_ctx *ctx)
{
    nvml_probe *pr = arena_alloc(ctx->arena, sizeof *pr);
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *devs = yyjson_mut_arr(doc);
    size_t i;
    if (pr == NULL || o == NULL || devs == NULL) {
        return WP_ERR_NOMEM;
    }
    nvml_probe_run(pr);
    for (i = 0; i < pr->listed; i++) {
        const nvml_device_info *d = &pr->devices[i];
        yyjson_mut_val *x = yyjson_mut_obj(doc);
        char ids[48];
        (void)snprintf(ids, sizeof ids, "0x%08X 0x%08X", (unsigned)d->pci_device_id, (unsigned)d->pci_subsys_id);
        if (x == NULL || !yyjson_mut_obj_add_int(doc, x, "handle_ret", d->handle_ret) ||
            !yyjson_mut_obj_add_int(doc, x, "name_ret", d->name_ret) ||
            !yyjson_mut_obj_add_strcpy(doc, x, "name", d->name) || !yyjson_mut_obj_add_int(doc, x, "pci_ret", d->pci_ret) ||
            !yyjson_mut_obj_add_uint(doc, x, "domain", d->domain) || !yyjson_mut_obj_add_uint(doc, x, "bus", d->bus) ||
            !yyjson_mut_obj_add_uint(doc, x, "device", d->device) ||
            !yyjson_mut_obj_add_strcpy(doc, x, "pci_device_id_subsys", ids) ||
            !yyjson_mut_obj_add_strcpy(doc, x, "bus_id", d->bus_id) || !yyjson_mut_arr_append(devs, x)) {
            return WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_strcpy(doc, o, "path", pr->path) || !yyjson_mut_obj_add_bool(doc, o, "exists", pr->exists) ||
        !yyjson_mut_obj_add_bool(doc, o, "loaded", pr->loaded) ||
        !yyjson_mut_obj_add_uint(doc, o, "load_error", pr->load_error) ||
        !(pr->missing != NULL ? yyjson_mut_obj_add_str(doc, o, "missing_function", pr->missing)
                              : yyjson_mut_obj_add_null(doc, o, "missing_function")) ||
        !(pr->init_called ? yyjson_mut_obj_add_int(doc, o, "init_ret", pr->init_ret)
                          : yyjson_mut_obj_add_null(doc, o, "init_ret")) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "init_error", pr->init_error) ||
        !yyjson_mut_obj_add_int(doc, o, "count_ret", pr->count_ret) ||
        !yyjson_mut_obj_add_uint(doc, o, "device_count", pr->count) ||
        !yyjson_mut_obj_add_int(doc, o, "shutdown_ret", pr->shutdown_ret) ||
        !yyjson_mut_obj_add_uint(doc, o, "load_us", pr->load_us) ||
        !yyjson_mut_obj_add_uint(doc, o, "init_us", pr->init_us) ||
        !yyjson_mut_obj_add_uint(doc, o, "query_us", pr->query_us) ||
        !yyjson_mut_obj_add_val(doc, o, "devices", devs) ||
        !yyjson_mut_obj_add_val(doc, ctx->root, "nvml", o)) {
        return WP_ERR_NOMEM;
    }
    return WP_OK;
}

/* One vendor reading as JSON: each field, or null plus its error in "errors". */
static yyjson_mut_val *reading_json(yyjson_mut_doc *doc, const gpu_vendor_ops *ops, const gpu_vendor_reading *r,
                                   uint64_t read_us)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *errors = yyjson_mut_arr(doc);
    size_t i;
    if (o == NULL || errors == NULL) {
        return NULL;
    }
    for (i = 0; i < r->failed_count; i++) {
        char text[64];
        const char *name = ops->error_name(r->failed_code[i]);
        (void)snprintf(text, sizeof text, "%s: %s (%d)", r->failed_field[i], name != NULL ? name : "?",
                       r->failed_code[i]);
        if (!yyjson_mut_arr_add_strcpy(doc, errors, text)) {
            return NULL;
        }
    }
    if (!yyjson_mut_obj_add_str(doc, o, "source", ops->source) ||
        !(r->temp_ok ? yyjson_mut_obj_add_uint(doc, o, "temp_c", r->temp_c) : yyjson_mut_obj_add_null(doc, o, "temp_c")) ||
        !(r->fan_ok ? yyjson_mut_obj_add_uint(doc, o, "fan_pct", r->fan_pct) : yyjson_mut_obj_add_null(doc, o, "fan_pct")) ||
        !(r->power_ok ? yyjson_mut_obj_add_real(doc, o, "power_w", dump_round(r->power_w, 1))
                      : yyjson_mut_obj_add_null(doc, o, "power_w")) ||
        !(r->clock_core_ok ? yyjson_mut_obj_add_uint(doc, o, "clock_core_mhz", r->clock_core_mhz)
                           : yyjson_mut_obj_add_null(doc, o, "clock_core_mhz")) ||
        !(r->clock_mem_ok ? yyjson_mut_obj_add_uint(doc, o, "clock_mem_mhz", r->clock_mem_mhz)
                          : yyjson_mut_obj_add_null(doc, o, "clock_mem_mhz")) ||
        !yyjson_mut_obj_add_uint(doc, o, "read_us", read_us) || !yyjson_mut_obj_add_val(doc, o, "errors", errors)) {
        return NULL;
    }
    return o;
}

wp_status dump_gpu_vendor(dump_ctx *ctx, const gpu_adapter_list *adapters)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    wp_status st;
    size_t i;

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = add_probe(ctx)) != WP_OK) {
        return st;
    }
    for (i = 0; adapters != NULL && i < adapters->count; i++) {
        const gpu_adapter *g = &adapters->items[i];
        const gpu_vendor_ops *ops = g->software ? NULL : gpu_vendor_for(g->vendor_id);
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        void *state = NULL;
        char why[160] = "";
        uint64_t t0, open_us, read_us = 0;
        gpu_vendor_reading r;
        int device;

        memset(&r, 0, sizeof r);

        if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "adapter_index", i)) {
            return WP_ERR_NOMEM;
        }
        if (ops == NULL) {
            if (!yyjson_mut_obj_add_null(doc, o, "vendor") || !yyjson_mut_arr_append(arr, o)) {
                return WP_ERR_NOMEM;
            }
            continue;
        }
        t0 = platform_steady_us();
        if (!ops->open(ctx->arena, &state, why, sizeof why)) {
            if (!yyjson_mut_obj_add_null(doc, o, "vendor") || !yyjson_mut_obj_add_strcpy(doc, o, "open_failed", why) ||
                !yyjson_mut_arr_append(arr, o)) {
                return WP_ERR_NOMEM;
            }
            continue;
        }
        open_us = platform_steady_us() - t0;
        device = ops->match(state, g);
        if (device >= 0) {
            ops->read(state, device, &r); /* the first read, not timed */
            t0 = platform_steady_us();
            ops->read(state, device, &r);
            read_us = platform_steady_us() - t0;
        }
        if (!yyjson_mut_obj_add_uint(doc, o, "open_us", open_us) || !yyjson_mut_obj_add_int(doc, o, "matched_device", device) ||
            !yyjson_mut_obj_add_val(doc, o, "vendor", device >= 0 ? reading_json(doc, ops, &r, read_us) : yyjson_mut_null(doc)) ||
            !yyjson_mut_arr_append(arr, o)) {
            ops->close(state);
            return WP_ERR_NOMEM;
        }
        ops->close(state);
    }
    return yyjson_mut_obj_add_val(doc, ctx->root, "vendor_readings", arr) ? WP_OK : WP_ERR_NOMEM;
}
