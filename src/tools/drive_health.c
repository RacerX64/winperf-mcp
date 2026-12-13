/*
 * drive_health.c - the `drive_health` tool (docs/TOOLS.md section 10): each physical disk's
 * identity, SSD or HDD, temperature, and health: the NVMe health log, or the SATA/SCSI
 * failure prediction. Disks are opened with no access at all (DESIGN.md D13); measured on
 * the owner's PC to give the same answers unelevated and elevated (COLLECTOR_NOTES 13).
 *
 * Pure: Windows is reached only through ctx->ops; tests/test_drive_health_tool.c uses the fake.
 */
#include <stdio.h>
#include <string.h>

#include "core/drive_health.h"
#include "tools/args.h"
#include "tools/envelope.h"
#include "tools/schemas.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define NOT_REPORTED (-32768) /* a temperature threshold the device does not give */
#define WIN_ACCESS_DENIED 5u
#define WIN_INVALID_FUNCTION 1u

static bool add_int_or_null(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool known, int v)
{
    return known ? yyjson_mut_obj_add_int(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static yyjson_mut_val *health_json(yyjson_mut_doc *doc, const nvme_health *h)
{
    yyjson_mut_val *o = yyjson_mut_obj(doc), *w = yyjson_mut_obj(doc);
    uint8_t c = h->critical_warning;
    if (o == NULL || w == NULL || !yyjson_mut_obj_add_bool(doc, w, "spare_low", (c & 0x01u) != 0) ||
        !yyjson_mut_obj_add_bool(doc, w, "temperature", (c & 0x02u) != 0) ||
        !yyjson_mut_obj_add_bool(doc, w, "reliability", (c & 0x04u) != 0) ||
        !yyjson_mut_obj_add_bool(doc, w, "read_only", (c & 0x08u) != 0) ||
        !yyjson_mut_obj_add_bool(doc, w, "backup_failed", (c & 0x10u) != 0) ||
        !yyjson_mut_obj_add_val(doc, o, "critical_warning", w) ||
        !yyjson_mut_obj_add_uint(doc, o, "available_spare_pct", h->available_spare_pct) ||
        !yyjson_mut_obj_add_uint(doc, o, "spare_threshold_pct", h->spare_threshold_pct) ||
        !yyjson_mut_obj_add_uint(doc, o, "percentage_used", h->percentage_used) ||
        /* data units are 1000 x 512 bytes (NVMe); 64 bits hold 3.6e13 units' worth */
        !yyjson_mut_obj_add_uint(doc, o, "data_read_bytes", h->data_units_read * 512000u) ||
        !yyjson_mut_obj_add_uint(doc, o, "data_written_bytes", h->data_units_written * 512000u) ||
        !yyjson_mut_obj_add_uint(doc, o, "power_on_hours", h->power_on_hours) ||
        !yyjson_mut_obj_add_uint(doc, o, "unsafe_shutdowns", h->unsafe_shutdowns) ||
        !yyjson_mut_obj_add_uint(doc, o, "media_errors", h->media_errors) ||
        !yyjson_mut_obj_add_uint(doc, o, "error_log_entries", h->error_log_entries)) {
        return NULL;
    }
    return o;
}

/* "disk 2" plus why a step failed; the elevation hint only for access denied. */
static void reason_for(char *buf, size_t cap, const drive_info *d, const char *what, uint32_t error)
{
    if (d->bus_type == 7u /* usb */ && error != WIN_ACCESS_DENIED) {
        (void)snprintf(buf, cap, "disk %u: the USB bridge does not pass %s requests through (Win32 error %u)",
                       (unsigned)d->number, what, (unsigned)error);
    } else if (error == WIN_ACCESS_DENIED) {
        (void)snprintf(buf, cap, "disk %u: %s refused (Win32 error 5, access denied); elevation may reveal it",
                       (unsigned)d->number, what);
    } else {
        (void)snprintf(buf, cap, "disk %u: %s not available (Win32 error %u)", (unsigned)d->number, what,
                       (unsigned)error);
    }
}

static wp_status degrade(tool_call *call, envelope *env, const drive_info *d, size_t index, const char *field,
                         const char *what, uint32_t error)
{
    char f[48], reason[200];
    (void)snprintf(f, sizeof f, "drives[%u].%s", (unsigned)index, field);
    reason_for(reason, sizeof reason, d, what, error);
    return envelope_degraded(env, call, f, reason);
}

static wp_status drive_json(tool_call *call, envelope *env, const drive_info *d, size_t index, yyjson_mut_val **out)
{
    yyjson_mut_doc *doc = call->doc;
    yyjson_mut_val *o = yyjson_mut_obj(doc), *vols = yyjson_mut_arr(doc);
    bool temp = d->temperature == DRIVE_OK;
    size_t i;
    wp_status st = WP_OK;

    if (o == NULL || vols == NULL) return WP_ERR_NOMEM;
    for (i = 0; d->volumes[i] != '\0'; i++) {
        char v[3] = "?:";
        v[0] = d->volumes[i];
        if (!yyjson_mut_arr_add_strcpy(doc, vols, v)) return WP_ERR_NOMEM;
    }
    if (!yyjson_mut_obj_add_uint(doc, o, "disk_number", d->number) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "vendor", d->vendor) || !yyjson_mut_obj_add_strcpy(doc, o, "model", d->model) ||
        !yyjson_mut_obj_add_strcpy(doc, o, "firmware", d->firmware) ||
        /* A USB disk's descriptor holds the enclosure's SCSI identity ("PSSD T7 Shield",
         * firmware "0"), not the drive's (smartctl: "Samsung Portable SSD T7 Shield",
         * FXI72P2Q; ORACLE.md, 2026-11-28). Said so, rather than passed off as the drive's. */
        !yyjson_mut_obj_add_str(doc, o, "identity_from", d->bus_type == 7u ? "usb_bridge" : "device") ||
        !yyjson_mut_obj_add_str(doc, o, "bus", d->identity == DRIVE_OK ? drive_bus_name(d->bus_type) : "unknown") ||
        !(d->seek == DRIVE_OK ? yyjson_mut_obj_add_str(doc, o, "media", d->seek_penalty ? "hdd" : "ssd")
                              : yyjson_mut_obj_add_null(doc, o, "media")) ||
        !yyjson_mut_obj_add_bool(doc, o, "removable", d->removable) || !yyjson_mut_obj_add_val(doc, o, "volumes", vols) ||
        !add_int_or_null(doc, o, "temperature_c", temp, d->temperature_c) ||
        !add_int_or_null(doc, o, "temperature_warning_c", temp && d->warning_c != NOT_REPORTED && d->warning_c != 0, d->warning_c) ||
        !add_int_or_null(doc, o, "temperature_critical_c", temp && d->critical_c != NOT_REPORTED && d->critical_c != 0,
                         d->critical_c) ||
        !yyjson_mut_obj_add_val(doc, o, "health", d->nvme == DRIVE_OK ? health_json(doc, &d->health) : yyjson_mut_null(doc)) ||
        !(d->predict == DRIVE_OK ? yyjson_mut_obj_add_bool(doc, o, "predict_failure", d->predict_failure)
                                 : yyjson_mut_obj_add_null(doc, o, "predict_failure")) ||
        !yyjson_mut_obj_add_str(doc, o, "verdict", drive_verdict(d))) {
        return WP_ERR_NOMEM;
    }
    /* Say why a value is missing. A SATA disk refusing PredictFailure with "invalid
     * function" just does not support it (documented): no entry. */
    if (d->open_error != 0) {
        st = degrade(call, env, d, index, "model", "the disk", d->open_error);
    } else {
        if (st == WP_OK && d->temperature == DRIVE_FAILED)
            st = degrade(call, env, d, index, "temperature_c", "temperature", d->temperature_error);
        if (st == WP_OK && d->nvme == DRIVE_FAILED)
            st = degrade(call, env, d, index, "health", "health", d->nvme_error);
        if (st == WP_OK && d->predict == DRIVE_FAILED && (d->bus_type == 7u || d->predict_error != WIN_INVALID_FUNCTION))
            st = degrade(call, env, d, index, "predict_failure", "health", d->predict_error);
    }
    *out = o;
    return st;
}

static wp_status handler(tool_call *call)
{
    static const char *const no_keys[] = {""};
    tool_ctx *ctx = call->ctx;
    envelope env;
    arg_reader r;
    drive_list l;
    yyjson_mut_val *arr;
    size_t i;
    wp_status st;

    if (ctx == NULL || ctx->ops == NULL) {
        return tool_fail(call, "drive_health is not available in this server mode");
    }
    if ((st = envelope_begin(&env, call, "drive_health")) != WP_OK) {
        return st;
    }
    arg_reader_init(&r, call->doc, call->args, env.clamped);
    if ((st = arg_check_keys(&r, no_keys, 0)) == WP_ERR_INVALID) {
        return tool_fail(call, "%s", r.error);
    }
    if (st != WP_OK) return st;
    if ((st = ctx->ops->drive_list_read(call->arena, &l)) != WP_OK) {
        return st == WP_ERR_NOMEM ? st : tool_fail(call, "the disks could not be listed (%s)", wp_status_name(st));
    }
    if ((arr = yyjson_mut_arr(call->doc)) == NULL) return WP_ERR_NOMEM;
    for (i = 0; i < l.count; i++) {
        yyjson_mut_val *o = NULL;
        if ((st = drive_json(call, &env, &l.items[i], i, &o)) != WP_OK || !yyjson_mut_arr_append(arr, o)) {
            return st != WP_OK ? st : WP_ERR_NOMEM;
        }
    }
    if (!yyjson_mut_obj_add_val(call->doc, env.data, "drives", arr) ||
        !yyjson_mut_obj_add_uint(call->doc, env.data, "drive_count", l.count)) {
        return WP_ERR_NOMEM;
    }
    return envelope_finish(&env, call);
}

const tool_def tool_drive_health = {
    "drive_health",
    "Disk identity, temperature and health (NVMe health log, SATA failure prediction)",
    "Each physical disk: vendor, model, firmware (identity_from usb_bridge: the USB enclosure's "
    "identity, not the drive's), bus (nvme, sata, usb ...), media (ssd or hdd), "
    "drive letters, temperature with the device's warning and critical thresholds, and health. "
    "NVMe disks give their SMART / Health log: critical_warning flags, available spare and its "
    "threshold, percentage_used (wear; may pass 100), data read and written, power-on hours, "
    "unsafe shutdowns, media errors, error-log entries. SATA and SCSI disks give only "
    "predict_failure (the drive's own failure prediction); their SMART attributes are not read, "
    "because that needs a read/write handle and this server opens disks with no access at all. "
    "USB enclosures usually do not pass health requests through (null with a degraded[] entry). "
    "verdict: failing (a critical-warning flag or a predicted failure), warning (spare below its "
    "threshold or percentage_used 90 or more), ok, or unknown (no health reading). No serial "
    "number is read. Use it for slow file operations, freezes, or disk errors in recent_events. "
    "The server changes nothing: backing up or replacing a disk is the user's step.",
    wp_schema_drive_health_input,
    wp_schema_drive_health_output,
    handler,
};
