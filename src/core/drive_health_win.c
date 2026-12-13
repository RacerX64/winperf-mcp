/*
 * drive_health_win.c - drive_list_read (drive_health.h).
 *
 * Sources (Microsoft Learn, read 2026-11-28): CreateFileW ("Physical Disks and Volumes";
 * dwDesiredAccess 0 lets an application "query device attributes without accessing a
 * device"), IOCTL_STORAGE_QUERY_PROPERTY, STORAGE_PROPERTY_ID, STORAGE_DEVICE_DESCRIPTOR,
 * DEVICE_SEEK_PENALTY_DESCRIPTOR, STORAGE_TEMPERATURE_DATA_DESCRIPTOR, "Working with NVMe
 * drives" (the health log request), IOCTL_STORAGE_PREDICT_FAILURE,
 * IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS. COLLECTOR_NOTES section 13.
 *
 * DESIGN.md D13: every device is opened with access 0, and only IOCTLs whose control code
 * carries FILE_ANY_ACCESS are sent. The asserts below make the compiler check the second
 * half: a control code holds its required access in bits 14-15.
 */
#include <stdio.h>
#include <string.h>

#include <windows.h>
#include <winioctl.h>

#include "core/drive_health.h"
#include "core/platform.h"
#include "core/text.h"

#define WP_ANY_ACCESS(ioctl) _Static_assert((((ioctl) >> 14) & 3u) == FILE_ANY_ACCESS, #ioctl " needs no access")
WP_ANY_ACCESS(IOCTL_STORAGE_QUERY_PROPERTY);
WP_ANY_ACCESS(IOCTL_STORAGE_PREDICT_FAILURE);
WP_ANY_ACCESS(IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS);
#undef WP_ANY_ACCESS

/* drive_bus_name's table follows STORAGE_BUS_TYPE. */
_Static_assert(BusTypeAta == 3 && BusTypeUsb == 7 && BusTypeSata == 11 && BusTypeNvme == 17, "STORAGE_BUS_TYPE");

/* NVMe log identifier 02h, SMART / Health Information (NVM Express Base Specification;
 * smartctl names it "NVMe Log 0x02"). nvme.h calls it NVME_LOG_PAGE_HEALTH_INFO. */
#define NVME_LOG_HEALTH 0x02u

/* Open with no access (D13). The handle cannot read or write the disk. */
static HANDLE open_device(const wchar_t *path, uint32_t *error)
{
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    *error = h == INVALID_HANDLE_VALUE ? (uint32_t)GetLastError() : 0u;
    /* CreateFileW reports failure as INVALID_HANDLE_VALUE, but /analyze also allows for a
     * NULL handle (C6387), so callers test both with no_handle(). */
    return h;
}

static bool no_handle(HANDLE h)
{
    return h == INVALID_HANDLE_VALUE || h == NULL;
}

/* One IOCTL_STORAGE_QUERY_PROPERTY standard query into `out` (`cap` bytes). Returns the
 * bytes returned, or 0 with *error set. */
static DWORD query(HANDLE h, STORAGE_PROPERTY_ID id, void *out, DWORD cap, uint32_t *error)
{
    STORAGE_PROPERTY_QUERY q;
    DWORD got = 0;
    memset(&q, 0, sizeof q);
    q.PropertyId = id;
    q.QueryType = PropertyStandardQuery;
    if (!DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, out, cap, &got, NULL)) {
        *error = (uint32_t)GetLastError();
        return 0;
    }
    *error = 0;
    return got;
}

/* An ASCII string at `offset` inside the descriptor (0 = none), trimmed and cleaned. */
static void descriptor_string(const BYTE *base, DWORD got, DWORD offset, char *dst, size_t cap)
{
    size_t n = 0, start;
    dst[0] = '\0';
    if (offset == 0 || offset >= got) {
        return;
    }
    while (offset + n < got && base[offset + n] != 0) {
        n++;
    }
    start = 0;
    while (start < n && base[offset + start] == ' ') start++;
    while (n > start && base[offset + n - 1] == ' ') n--;
    (void)text_clean(dst, cap, (const char *)base + offset + start, n - start, cap - 1u, 0u);
}

static void read_identity(HANDLE h, drive_info *d)
{
    /* C note: a union gives the buffer the alignment of the descriptor struct, so reading
     * the struct's fields from it is well-defined; a plain BYTE array might be misaligned. */
    union { STORAGE_DEVICE_DESCRIPTOR desc; BYTE raw[1024]; } u;
    DWORD got = query(h, StorageDeviceProperty, &u, sizeof u, &d->identity_error);
    if (got < sizeof u.desc) {
        d->identity = DRIVE_FAILED;
        return;
    }
    d->identity = DRIVE_OK;
    d->bus_type = (uint32_t)u.desc.BusType;
    d->removable = u.desc.RemovableMedia != 0;
    descriptor_string(u.raw, got, u.desc.VendorIdOffset, d->vendor, sizeof d->vendor);
    descriptor_string(u.raw, got, u.desc.ProductIdOffset, d->model, sizeof d->model);
    descriptor_string(u.raw, got, u.desc.ProductRevisionOffset, d->firmware, sizeof d->firmware);
    /* SerialNumberOffset is never read: a serial number identifies the hardware (Phase 5 design). */
}

static void read_seek(HANDLE h, drive_info *d)
{
    DEVICE_SEEK_PENALTY_DESCRIPTOR s;
    memset(&s, 0, sizeof s);
    if (query(h, StorageDeviceSeekPenaltyProperty, &s, sizeof s, &d->seek_error) < sizeof s) {
        d->seek = DRIVE_FAILED;
        return;
    }
    d->seek = DRIVE_OK;
    d->seek_penalty = s.IncursSeekPenalty != 0;
}

static void read_temperature(HANDLE h, drive_info *d)
{
    union { STORAGE_TEMPERATURE_DATA_DESCRIPTOR desc; BYTE raw[512]; } u;
    DWORD got = query(h, StorageDeviceTemperatureProperty, &u, sizeof u, &d->temperature_error);
    if (got < sizeof u.desc || u.desc.InfoCount == 0) {
        d->temperature = DRIVE_FAILED;
        if (got > 0 && d->temperature_error == 0) {
            d->temperature_error = ERROR_NOT_SUPPORTED; /* answered, but with no sensor */
        }
        return;
    }
    d->temperature = DRIVE_OK;
    d->sensor_count = u.desc.InfoCount;
    d->temperature_c = u.desc.TemperatureInfo[0].Temperature;
    d->warning_c = u.desc.WarningTemperature;
    d->critical_c = u.desc.CriticalTemperature;
}

/* The NVMe health log, with the request Microsoft's "Working with NVMe drives" shows: one
 * buffer holds the query going in and the descriptor and log coming out. */
static void read_nvme(HANDLE h, drive_info *d)
{
    enum { HDR = FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters) };
    union {
        STORAGE_PROPERTY_QUERY q;
        STORAGE_PROTOCOL_DATA_DESCRIPTOR out;
        BYTE raw[HDR + sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) + NVME_HEALTH_LOG_BYTES];
    } u;
    STORAGE_PROTOCOL_SPECIFIC_DATA *data = (STORAGE_PROTOCOL_SPECIFIC_DATA *)(u.raw + HDR);
    DWORD got = 0;

    memset(&u, 0, sizeof u);
    u.q.PropertyId = StorageDeviceProtocolSpecificProperty;
    u.q.QueryType = PropertyStandardQuery;
    data->ProtocolType = ProtocolTypeNvme;
    data->DataType = NVMeDataTypeLogPage;
    data->ProtocolDataRequestValue = NVME_LOG_HEALTH;
    data->ProtocolDataRequestSubValue = 0;
    data->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    data->ProtocolDataLength = NVME_HEALTH_LOG_BYTES;
    if (!DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &u, sizeof u, &u, sizeof u, &got, NULL)) {
        d->nvme = DRIVE_FAILED;
        d->nvme_error = (uint32_t)GetLastError();
        return;
    }
    /* The descriptor's own checks, as in Microsoft's sample, then the log's bounds. */
    data = &u.out.ProtocolSpecificData;
    if (u.out.Version != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) ||
        u.out.Size != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) ||
        data->ProtocolDataOffset < sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) ||
        (size_t)FIELD_OFFSET(STORAGE_PROTOCOL_DATA_DESCRIPTOR, ProtocolSpecificData) + data->ProtocolDataOffset +
                data->ProtocolDataLength > sizeof u ||
        !nvme_health_parse((const uint8_t *)data + data->ProtocolDataOffset, data->ProtocolDataLength, &d->health)) {
        d->nvme = DRIVE_FAILED;
        d->nvme_error = ERROR_INVALID_DATA;
        return;
    }
    d->nvme = DRIVE_OK;
}

static void read_predict(HANDLE h, drive_info *d)
{
    STORAGE_PREDICT_FAILURE p;
    DWORD got = 0;
    memset(&p, 0, sizeof p);
    if (!DeviceIoControl(h, IOCTL_STORAGE_PREDICT_FAILURE, NULL, 0, &p, sizeof p, &got, NULL)) {
        d->predict = DRIVE_FAILED;
        d->predict_error = (uint32_t)GetLastError();
        return;
    }
    d->predict = DRIVE_OK;
    d->predict_failure = p.PredictFailure != 0; /* the 512 vendor bytes are not parsed */
}

/* Which letters live on which disk: each fixed or removable volume, opened with access 0,
 * IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS. A volume spanning disks is listed on each. */
static void map_volumes(drive_list *l)
{
    wchar_t letter;
    DWORD old_mode = 0;
    (void)SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old_mode); /* no "insert disk" box */
    for (letter = L'A'; letter <= L'Z'; letter++) {
        wchar_t root[4] = L"?:\\";     /* "C:\\" for GetDriveTypeW */
        wchar_t path[8] = L"\\\\.\\?:"; /* "\\\\.\\C:" for the volume itself */
        union { VOLUME_DISK_EXTENTS v; BYTE raw[sizeof(VOLUME_DISK_EXTENTS) + 7 * sizeof(DISK_EXTENT)]; } u;
        UINT type;
        uint32_t err;
        DWORD got = 0, e;
        HANDLE h;
        root[0] = letter;
        path[4] = letter;
        type = GetDriveTypeW(root);
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) {
            continue;
        }
        h = open_device(path, &err);
        if (no_handle(h)) {
            continue;
        }
        if (DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &u, sizeof u, &got, NULL)) {
            for (e = 0; e < u.v.NumberOfDiskExtents && e < 8; e++) {
                size_t i;
                for (i = 0; i < l->count; i++) {
                    drive_info *d = &l->items[i];
                    size_t n = strlen(d->volumes);
                    if (d->number == u.v.Extents[e].DiskNumber && n + 1 < sizeof d->volumes &&
                        strchr(d->volumes, (char)letter) == NULL) {
                        d->volumes[n] = (char)letter;
                        d->volumes[n + 1] = '\0';
                    }
                }
            }
        }
        CloseHandle(h);
    }
    (void)SetThreadErrorMode(old_mode, NULL);
}

wp_status drive_list_read(arena *a, drive_list *out)
{
    uint32_t n;
    memset(out, 0, sizeof *out);
    out->items = arena_alloc(a, DRIVE_MAX * sizeof out->items[0]);
    if (out->items == NULL) {
        return WP_ERR_NOMEM;
    }
    for (n = 0; n < DRIVE_MAX; n++) {
        wchar_t path[32];
        drive_info *d = &out->items[out->count];
        uint64_t t0 = platform_steady_us();
        uint32_t err;
        HANDLE h;
        (void)_snwprintf_s(path, sizeof path / sizeof path[0], _TRUNCATE, L"\\\\.\\PhysicalDrive%u", (unsigned)n);
        h = open_device(path, &err);
        if (no_handle(h) && err == ERROR_FILE_NOT_FOUND) {
            continue; /* no disk with this number */
        }
        memset(d, 0, sizeof *d);
        d->number = n;
        d->open_error = err;
        out->count++;
        if (no_handle(h)) {
            if (d->open_error == 0) {
                d->open_error = ERROR_INVALID_HANDLE; /* a NULL handle: never seen, recorded */
            }
            continue; /* the open was refused: recorded */
        }
        read_identity(h, d);
        read_seek(h, d);
        read_temperature(h, d);
        /* NVMe disks, and USB disks whose bridge may pass the request through. */
        if (d->bus_type == BusTypeNvme || d->bus_type == BusTypeUsb) {
            read_nvme(h, d);
        }
        if (d->bus_type != BusTypeNvme) {
            read_predict(h, d);
        }
        CloseHandle(h);
        d->read_us = platform_steady_us() - t0;
    }
    map_volumes(out);
    return WP_OK;
}
