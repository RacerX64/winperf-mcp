/*
 * gpu_vendor.h - what a GPU vendor library adds to Windows' vendor-neutral counters:
 * temperature, fan, power and clocks (DESIGN.md D5). One interface; NVML (nvml_win.c) is
 * the only implementation. AMD (ADLX) or Intel (IGCL) would be one more gpu_vendor_ops
 * and one more line in gpu_vendor_for (gpu_vendor_win.c), with no change to the tools.
 */
#ifndef WP_CORE_GPU_VENDOR_H
#define WP_CORE_GPU_VENDOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/gpu_adapters.h"

#define GPU_VENDOR_FIELDS 5u

/* One reading. Any field may be unknown; each unknown one is listed with the library's
 * own code, so degraded[] can say why. */
typedef struct gpu_vendor_reading {
    bool temp_ok;        uint32_t temp_c;
    bool fan_ok;         uint32_t fan_pct;        /* intended speed; may exceed 100 */
    bool power_ok;       double power_w;
    bool clock_core_ok;  uint32_t clock_core_mhz;
    bool clock_mem_ok;   uint32_t clock_mem_mhz;
    const char *failed_field[GPU_VENDOR_FIELDS];  /* "temp_c", ... */
    int failed_code[GPU_VENDOR_FIELDS];
    size_t failed_count;
} gpu_vendor_reading;

/*
 * C concept: a struct of function pointers. Each vendor fills one in with its own
 * functions, and the caller calls through it (ops->read(state, i, &r)) without knowing
 * which vendor it is. That is how C does an "interface"; `state` is the vendor's own data,
 * passed back to it as an untyped pointer (void *).
 */
typedef struct gpu_vendor_ops {
    const char *source;     /* "nvml": shown as vendor.source */
    uint32_t pci_vendor;    /* the adapters it serves (DXGI VendorId): 0x10DE for NVIDIA */
    /* Load and initialise, memory from `a`. False, with `why` filled, on failure. */
    bool (*open)(arena *a, void **state, char *why, size_t why_cap);
    /* The library's device index for this adapter, or -1. Exact by PCI location when the
     * adapter has one; else by vendor, device and subsystem id, only if exactly one matches. */
    int (*match)(void *state, const gpu_adapter *g);
    void (*read)(void *state, int device, gpu_vendor_reading *out);
    const char *(*error_name)(int code);  /* the library's name for a code */
    void (*close)(void *state);           /* safe on NULL */
} gpu_vendor_ops;

/* The vendor block for this PCI vendor id, or NULL when there is none. */
const gpu_vendor_ops *gpu_vendor_for(uint32_t pci_vendor);

#endif
