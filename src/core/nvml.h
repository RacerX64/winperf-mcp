/*
 * nvml.h - NVIDIA's management library (nvml.dll), loaded at run time from the system
 * directory only (DESIGN.md D5; COLLECTOR_NOTES section 10). Two users of one loader
 * (nvml_win.c): the probe below, for --dump gpu (can it be loaded, which devices does it
 * see, where are they), and the vendor block gpu_vendor_nvml (gpu_vendor.h: temperature,
 * fan, power, clocks).
 */
#ifndef WP_CORE_NVML_H
#define WP_CORE_NVML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NVML_DEVICE_MAX 8u
#define NVML_NAME_MAX 96u     /* nvmlDeviceGetName: "up to 96 characters including the NULL" */
#define NVML_BUS_ID_MAX 32u   /* nvmlPciInfo_t busId[32] */

typedef struct nvml_device_info {
    int handle_ret;           /* nvmlReturn_t of nvmlDeviceGetHandleByIndex_v2; 0 = success */
    int name_ret;
    char name[NVML_NAME_MAX]; /* cleaned */
    int pci_ret;
    uint32_t domain, bus, device;
    uint32_t pci_device_id;   /* "the combined 16-bit device id and 16-bit vendor id" */
    uint32_t pci_subsys_id;
    char bus_id[NVML_BUS_ID_MAX * 3]; /* "domain:bus:device.function", cleaned */
} nvml_device_info;

typedef struct nvml_probe {
    char path[1040];          /* the only path tried: <system directory>\nvml.dll (UTF-8) */
    bool exists;              /* GetFileAttributesW found a file there */
    uint32_t load_error;      /* Win32 error of LoadLibraryExW, 0 when loaded */
    bool loaded;
    const char *missing;      /* the first function GetProcAddress did not find, or NULL */
    bool init_called;
    int init_ret;             /* nvmlInit_v2 */
    char init_error[96];      /* nvmlErrorString(init_ret), cleaned */
    int count_ret;            /* nvmlDeviceGetCount_v2 */
    uint32_t count;
    nvml_device_info devices[NVML_DEVICE_MAX];
    size_t listed;            /* devices[] filled (count, at most NVML_DEVICE_MAX) */
    int shutdown_ret;
    uint64_t load_us, init_us, query_us; /* steady-clock microseconds of each step */
} nvml_probe;

/* Load, initialise, list the devices, shut down and unload. Never fails as a whole: each
 * step's result is in *out. */
void nvml_probe_run(nvml_probe *out);

#endif
