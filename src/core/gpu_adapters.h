/*
 * gpu_adapters.h - the display adapters Windows knows, from DXGI (COLLECTOR_NOTES
 * section 10): names, PCI ids, LUIDs and memory sizes. The LUID is what the GPU counters
 * name an adapter by (gpu_counters.h), so this is how a counter becomes "RTX 4060 Ti".
 */
#ifndef WP_CORE_GPU_ADAPTERS_H
#define WP_CORE_GPU_ADAPTERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/status.h"

#define GPU_ADAPTER_MAX 16u
#define GPU_NAME_MAX 129u /* DXGI's Description is 128 UTF-16 units; kept up to 128 bytes */

typedef struct gpu_adapter {
    char name[GPU_NAME_MAX];     /* Description, UTF-8, cleaned */
    bool name_cut;
    uint32_t vendor_id, device_id, subsys_id, revision; /* PCI ids when <= 0xFFFF, else ACPI */
    uint32_t luid_high;          /* AdapterLuid.HighPart (a LONG, kept as its bits) */
    uint32_t luid_low;           /* AdapterLuid.LowPart */
    uint64_t dedicated_video_bytes;
    uint64_t dedicated_system_bytes;
    uint64_t shared_system_bytes;
    uint32_t flags;              /* DXGI_ADAPTER_FLAG bits */
    bool software;               /* DXGI_ADAPTER_FLAG_SOFTWARE: the Basic Render Driver */

    /* PCI location (gpu_location_win.c), for matching a vendor library's device exactly.
     * Not read for software adapters. */
    bool has_location;
    uint32_t bus, device, function;
    uint32_t location_status;    /* NTSTATUS when the lookup failed, else 0 */
    const char *location_call;   /* which call failed, or NULL */
} gpu_adapter;

typedef struct gpu_adapter_list {
    gpu_adapter items[GPU_ADAPTER_MAX];
    size_t count;
    bool more;                   /* there were more than GPU_ADAPTER_MAX */
    uint32_t hresult;            /* 0, or the failing HRESULT (CreateDXGIFactory1, GetDesc1) */
    const char *failed_call;     /* NULL, or which call failed */
} gpu_adapter_list;

/* Read every adapter, software ones included (the caller decides). WP_ERR_IO with
 * `hresult` and `failed_call` set when DXGI fails; adapters read before a failure stay. */
wp_status gpu_adapters_read(gpu_adapter_list *out);

/* Fill g->bus/device/function from g's LUID (D3DKMT). False, with location_status and
 * location_call set, when Windows refuses; the adapter is still listed. */
bool gpu_adapter_location(gpu_adapter *g);

#endif
