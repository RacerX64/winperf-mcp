/*
 * drive_health.h - identity and health of each physical disk (Phase 5, `drive_health`).
 *
 *   drive_health_win.c  opens each \\.\PhysicalDriveN with no access at all (DESIGN.md D13)
 *                       and asks the storage stack with IOCTLs that need none.
 *   drive_health.c      pure: parses the NVMe SMART / Health log page from its raw bytes,
 *                       names bus types, and gives the verdict; unit-tested.
 *
 * Sources: COLLECTOR_NOTES section 13 (Phase 5).
 */
#ifndef WP_CORE_DRIVE_HEALTH_H
#define WP_CORE_DRIVE_HEALTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define DRIVE_MAX 32u            /* \\.\PhysicalDrive0 to 31 are tried */
#define NVME_HEALTH_LOG_BYTES 512u

/* The NVMe SMART / Health Information log (log identifier 02h), decoded. Offsets from the
 * NVM Express Base Specification's layout of that log page; checked against smartctl's
 * reading of the same log (ORACLE.md, drive_health). 128-bit counters are kept to 64 bits:
 * `*_overflow` is set if the upper half was not zero (a 64-bit count of 512 000-byte units
 * is far beyond any drive). */
typedef struct nvme_health {
    uint8_t critical_warning;    /* bit 0 spare below threshold, 1 temperature, 2 reliability
                                  * degraded, 3 read-only, 4 volatile backup failed */
    int temperature_c;           /* composite temperature, Kelvin - 273 */
    uint8_t available_spare_pct;
    uint8_t spare_threshold_pct;
    uint8_t percentage_used;     /* may exceed 100 */
    uint64_t data_units_read;    /* units of 1000 x 512 bytes */
    uint64_t data_units_written;
    uint64_t power_on_hours;
    uint64_t unsafe_shutdowns;
    uint64_t media_errors;
    uint64_t error_log_entries;
    bool overflow;               /* a 128-bit counter did not fit in 64 bits */
} nvme_health;

/* Decode `len` bytes of the log; false if fewer than 192 bytes (the fields above). */
bool nvme_health_parse(const uint8_t *log, size_t len, nvme_health *out);

/* What a step of the read gave: done, refused (with the Win32 error), or not applicable. */
typedef enum drive_step { DRIVE_NOT_TRIED = 0, DRIVE_OK, DRIVE_FAILED } drive_step;

typedef struct drive_info {
    uint32_t number;             /* N in \\.\PhysicalDriveN */
    uint32_t open_error;         /* Win32 error of the open; 0 = opened */

    drive_step identity;         /* StorageDeviceProperty */
    uint32_t identity_error;
    char vendor[64], model[96], firmware[32]; /* cleaned UTF-8; "" when the device gives none */
    uint32_t bus_type;           /* STORAGE_BUS_TYPE, raw (drive_bus_name names it) */
    bool removable;

    drive_step seek;             /* StorageDeviceSeekPenaltyProperty */
    uint32_t seek_error;
    bool seek_penalty;           /* true: a rotating disk */

    drive_step temperature;      /* StorageDeviceTemperatureProperty */
    uint32_t temperature_error;
    int temperature_c;           /* the first sensor (index 0 is usually the composite) */
    int warning_c, critical_c;   /* the device's thresholds; 0 when it gives none */
    uint32_t sensor_count;

    drive_step nvme;             /* the health log, through StorageDeviceProtocolSpecificProperty */
    uint32_t nvme_error;
    nvme_health health;

    drive_step predict;          /* IOCTL_STORAGE_PREDICT_FAILURE */
    uint32_t predict_error;
    bool predict_failure;

    char volumes[27];            /* drive letters on this disk, "CE" */
    uint64_t read_us;            /* wall time spent on this disk */
} drive_info;

typedef struct drive_list {
    drive_info *items;
    size_t count;
} drive_list;

/* Read every disk that opens (drive_health_win.c). Never fails as a whole: a disk that
 * refuses a step records the step's Win32 error. */
wp_status drive_list_read(arena *a, drive_list *out);

/* "nvme", "sata", "usb", ... ; "other" for a value not in the table. */
const char *drive_bus_name(uint32_t bus_type);

/* The verdict from fixed rules: "failing" (a critical-warning bit or PredictFailure),
 * "warning" (spare below its threshold, or percentage used 90 or more), "ok" (a health
 * reading with neither), "unknown" (no health reading at all). */
const char *drive_verdict(const drive_info *d);

#endif
