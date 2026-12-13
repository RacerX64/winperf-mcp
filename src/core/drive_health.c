/* drive_health.c - the pure part of drive_health.h. */
#include "core/drive_health.h"

#include <string.h>

/* Little-endian unsigned integer of `n` bytes (n <= 8). NVMe stores every field
 * little-endian. C note: shifting each byte into place assembles the number the same way
 * on any machine, unlike copying the bytes into a uint64_t with memcpy, which depends on
 * the processor's byte order. */
static uint64_t le(const uint8_t *p, size_t n)
{
    uint64_t v = 0;
    size_t i;
    for (i = n; i > 0; i--) {
        v = (v << 8) | p[i - 1];
    }
    return v;
}

/* A 128-bit little-endian counter: the low 64 bits, and whether the high 64 were zero. */
static uint64_t counter128(const uint8_t *p, bool *overflow)
{
    if (le(p + 8, 8) != 0) {
        *overflow = true;
    }
    return le(p, 8);
}

bool nvme_health_parse(const uint8_t *log, size_t len, nvme_health *out)
{
    memset(out, 0, sizeof *out);
    if (log == NULL || len < 192u) {
        return false;
    }
    /* Byte offsets, NVM Express Base Specification, "SMART / Health Information (Log
     * Identifier 02h)". */
    out->critical_warning = log[0];
    out->temperature_c = (int)le(log + 1, 2) - 273;
    out->available_spare_pct = log[3];
    out->spare_threshold_pct = log[4];
    out->percentage_used = log[5];
    out->data_units_read = counter128(log + 32, &out->overflow);
    out->data_units_written = counter128(log + 48, &out->overflow);
    out->power_on_hours = counter128(log + 128, &out->overflow);
    out->unsafe_shutdowns = counter128(log + 144, &out->overflow);
    out->media_errors = counter128(log + 160, &out->overflow);
    out->error_log_entries = counter128(log + 176, &out->overflow);
    return true;
}

const char *drive_bus_name(uint32_t bus_type)
{
    /* STORAGE_BUS_TYPE values (winioctl.h; checked at compile time in drive_health_win.c). */
    static const char *const names[] = {
        "unknown", "scsi", "atapi", "ata", "1394", "ssa", "fibre", "usb", "raid", "iscsi",
        "sas", "sata", "sd", "mmc", "virtual", "file_backed_virtual", "spaces", "nvme", "scm", "ufs",
    };
    return bus_type < sizeof names / sizeof names[0] ? names[bus_type] : "other";
}

const char *drive_verdict(const drive_info *d)
{
    bool have = false;
    if (d->nvme == DRIVE_OK) {
        have = true;
        if ((d->health.critical_warning & 0x1Fu) != 0u) {
            return "failing";
        }
    }
    if (d->predict == DRIVE_OK) {
        have = true;
        if (d->predict_failure) {
            return "failing";
        }
    }
    if (d->nvme == DRIVE_OK &&
        (d->health.available_spare_pct < d->health.spare_threshold_pct || d->health.percentage_used >= 90u)) {
        return "warning";
    }
    return have ? "ok" : "unknown";
}
