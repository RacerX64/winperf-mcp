/*
 * test_drive_health.c - the pure part of drive_health.h: the NVMe health log decoded from
 * its raw bytes (a log built to match smartctl's reading of the owner's MSI M450 on
 * 2026-11-28), 128-bit counters that do not fit, a short log, bus names and the verdict.
 */
#include <string.h>

#include "core/drive_health.h"
#include "support/check.h"

/* Write `v` little-endian into `n` bytes at `p`. */
static void put(uint8_t *p, uint64_t v, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        p[i] = (uint8_t)(v >> (8u * i));
    }
}

static void build_log(uint8_t *log)
{
    memset(log, 0, NVME_HEALTH_LOG_BYTES);
    log[0] = 0x00;                 /* Critical Warning: 0x00 */
    put(log + 1, 335, 2);          /* 335 K = 62 Celsius */
    log[3] = 100;                  /* Available Spare: 100% */
    log[4] = 5;                    /* Available Spare Threshold: 5% */
    log[5] = 2;                    /* Percentage Used: 2% */
    put(log + 32, 69819974u, 8);   /* Data Units Read */
    put(log + 48, 41799916u, 8);   /* Data Units Written */
    put(log + 64, 453354348u, 8);  /* Host Read Commands (not decoded) */
    put(log + 112, 846u, 8);       /* Power Cycles (not decoded) */
    put(log + 128, 9833u, 8);      /* Power On Hours */
    put(log + 144, 17u, 8);        /* Unsafe Shutdowns */
    put(log + 160, 0u, 8);         /* Media and Data Integrity Errors */
    put(log + 176, 0u, 8);         /* Error Information Log Entries */
}

static void test_parse(void)
{
    uint8_t log[NVME_HEALTH_LOG_BYTES];
    nvme_health h;
    build_log(log);
    CHECK(nvme_health_parse(log, sizeof log, &h));
    CHECK(h.critical_warning == 0 && h.temperature_c == 62);
    CHECK(h.available_spare_pct == 100 && h.spare_threshold_pct == 5 && h.percentage_used == 2);
    CHECK(h.data_units_read == 69819974u && h.data_units_written == 41799916u);
    CHECK(h.power_on_hours == 9833u && h.unsafe_shutdowns == 17u);
    CHECK(h.media_errors == 0u && h.error_log_entries == 0u && !h.overflow);

    /* a counter whose high 64 bits are not zero is flagged */
    log[128 + 8] = 1;
    CHECK(nvme_health_parse(log, sizeof log, &h) && h.overflow && h.power_on_hours == 9833u);

    /* too short to hold the fields */
    CHECK(!nvme_health_parse(log, 191, &h));
    CHECK(!nvme_health_parse(NULL, 512, &h));
}

static void test_names_and_verdict(void)
{
    drive_info d;
    CHECK(strcmp(drive_bus_name(17), "nvme") == 0 && strcmp(drive_bus_name(11), "sata") == 0);
    CHECK(strcmp(drive_bus_name(7), "usb") == 0 && strcmp(drive_bus_name(200), "other") == 0);

    memset(&d, 0, sizeof d);
    CHECK(strcmp(drive_verdict(&d), "unknown") == 0); /* no health reading */

    d.nvme = DRIVE_OK;
    d.health.available_spare_pct = 100;
    d.health.spare_threshold_pct = 5;
    d.health.percentage_used = 2;
    CHECK(strcmp(drive_verdict(&d), "ok") == 0);
    d.health.percentage_used = 90;
    CHECK(strcmp(drive_verdict(&d), "warning") == 0);
    d.health.percentage_used = 2;
    d.health.available_spare_pct = 4;
    CHECK(strcmp(drive_verdict(&d), "warning") == 0);
    d.health.critical_warning = 0x04; /* reliability degraded */
    CHECK(strcmp(drive_verdict(&d), "failing") == 0);

    memset(&d, 0, sizeof d);
    d.predict = DRIVE_OK;
    CHECK(strcmp(drive_verdict(&d), "ok") == 0);
    d.predict_failure = true;
    CHECK(strcmp(drive_verdict(&d), "failing") == 0);
    d.predict = DRIVE_FAILED; /* the query failed: no reading, so no verdict */
    CHECK(strcmp(drive_verdict(&d), "unknown") == 0);
}

int main(void)
{
    test_parse();
    test_names_and_verdict();
    return CHECK_DONE();
}
