/*
 * dump_drive.c - `--dump drive` (Phase 5): what each physical disk answers when opened with
 * no access (DESIGN.md D13), before drive_health depends on it. Per disk: the open's
 * result, then each query's result or Win32 error, the NVMe health log decoded, and the
 * time spent. Run it unelevated and elevated: the difference is what degraded[] will say.
 * No serial number is read or printed. Findings: COLLECTOR_NOTES section 13.
 *
 * No arguments.
 */
#include "cli/dump.h"
#include "core/drive_health.h"

const char *const no_keys[] = {""};
const size_t no_key_count = 0;

static bool add_step(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, drive_step s, uint32_t error)
{
    char text[48];
    if (s == DRIVE_NOT_TRIED) {
        return yyjson_mut_obj_add_str(doc, o, key, "not tried");
    }
    if (s == DRIVE_OK) {
        return yyjson_mut_obj_add_str(doc, o, key, "ok");
    }
    (void)snprintf(text, sizeof text, "failed, Win32 error %u", (unsigned)error);
    return yyjson_mut_obj_add_strcpy(doc, o, key, text);
}

static yyjson_mut_val *health_json(yyjson_mut_doc *doc, const nvme_health *h)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "critical_warning", h->critical_warning) ||
        !yyjson_mut_obj_add_int(doc, o, "temperature_c", h->temperature_c) ||
        !yyjson_mut_obj_add_uint(doc, o, "available_spare_pct", h->available_spare_pct) ||
        !yyjson_mut_obj_add_uint(doc, o, "spare_threshold_pct", h->spare_threshold_pct) ||
        !yyjson_mut_obj_add_uint(doc, o, "percentage_used", h->percentage_used) ||
        !yyjson_mut_obj_add_uint(doc, o, "data_units_read", h->data_units_read) ||
        !yyjson_mut_obj_add_uint(doc, o, "data_units_written", h->data_units_written) ||
        !yyjson_mut_obj_add_uint(doc, o, "power_on_hours", h->power_on_hours) ||
        !yyjson_mut_obj_add_uint(doc, o, "unsafe_shutdowns", h->unsafe_shutdowns) ||
        !yyjson_mut_obj_add_uint(doc, o, "media_errors", h->media_errors) ||
        !yyjson_mut_obj_add_uint(doc, o, "error_log_entries", h->error_log_entries) ||
        !yyjson_mut_obj_add_bool(doc, o, "overflow", h->overflow)) {
        return NULL;
    }
    return o;
}

static yyjson_mut_val *drive_json(yyjson_mut_doc *doc, const drive_info *d)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc);
    if (o == NULL || !yyjson_mut_obj_add_uint(doc, o, "number", d->number) ||
        !yyjson_mut_obj_add_uint(doc, o, "open_error", d->open_error) ||
        !add_step(doc, o, "identity", d->identity, d->identity_error) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "vendor", d->vendor) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "model", d->model) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "firmware", d->firmware) ||
        !yyjson_mut_obj_add_uint(doc, o, "bus_type", d->bus_type) ||
        !yyjson_mut_obj_add_str(doc, o, "bus", drive_bus_name(d->bus_type)) ||
        !yyjson_mut_obj_add_bool(doc, o, "removable", d->removable) ||
        !add_step(doc, o, "seek_penalty_query", d->seek, d->seek_error) ||
        !yyjson_mut_obj_add_bool(doc, o, "seek_penalty", d->seek_penalty) ||
        !add_step(doc, o, "temperature_query", d->temperature, d->temperature_error) ||
        !yyjson_mut_obj_add_int(doc, o, "temperature_c", d->temperature_c) ||
        !yyjson_mut_obj_add_int(doc, o, "warning_c", d->warning_c) ||
        !yyjson_mut_obj_add_int(doc, o, "critical_c", d->critical_c) ||
        !yyjson_mut_obj_add_uint(doc, o, "sensor_count", d->sensor_count) ||
        !add_step(doc, o, "nvme_health_query", d->nvme, d->nvme_error) ||
        !yyjson_mut_obj_add_val(doc, o, "nvme_health",
                                d->nvme == DRIVE_OK ? health_json(doc, &d->health) : yyjson_mut_null(doc)) ||
        !add_step(doc, o, "predict_failure_query", d->predict, d->predict_error) ||
        !yyjson_mut_obj_add_bool(doc, o, "predict_failure", d->predict_failure) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "volumes", d->volumes) ||
        !yyjson_mut_obj_add_str(doc, o, "verdict", drive_verdict(d)) ||
        !yyjson_mut_obj_add_uint(doc, o, "read_us", d->read_us)) {
        return NULL;
    }
    return o;
}

wp_status dump_drive(dump_ctx *ctx)
{
    yyjson_mut_doc *doc = ctx->doc;
    yyjson_mut_val *arr = yyjson_mut_arr(doc);
    drive_list l;
    size_t i;
    wp_status st;

    if (arr == NULL) {
        return WP_ERR_NOMEM;
    }
    if ((st = drive_list_read(ctx->arena, &l)) != WP_OK) {
        return st;
    }
    for (i = 0; i < l.count; i++) {
        if (!yyjson_mut_arr_append(arr, drive_json(doc, &l.items[i]))) {
            return WP_ERR_NOMEM;
        }
    }
    return yyjson_mut_obj_add_uint(doc, ctx->root, "drive_count", l.count) &&
                   yyjson_mut_obj_add_val(doc, ctx->root, "drives", arr)
               ? WP_OK
               : WP_ERR_NOMEM;
}
