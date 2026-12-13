/*
 * nvml_win.c - nvml.h. Sources: NVIDIA's NVML API reference (docs.nvidia.com/deploy/
 * nvml-api, read 2026-11-27/28) and Microsoft Learn's LoadLibraryExW (read 2026-11-28).
 *
 * No NVIDIA header or import library is used. The few types below are declared from the
 * reference, and every function is looked up by name at run time.
 */
#include "core/nvml.h"

#include <windows.h>

#include <stdio.h>
#include <string.h>

#include "core/platform.h"
#include "core/gpu_vendor.h"
#include "core/text.h"

/* nvmlReturn_t is an enum, which C stores as an int. NVML_SUCCESS is 0 (Device Enums). */
typedef int nvml_ret;
#define NVML_OK 0

/* nvmlDevice_t: a handle NVML gives out; we never look inside. Declaring a struct that is
 * never defined and using only pointers to it is C's way of saying "opaque". */
typedef struct nvml_device_st *nvml_device;

/* nvmlPciInfo_t, members in the order the reference lists them. */
typedef struct nvml_pci_info {
    char bus_id_legacy[16];
    unsigned int domain, bus, device;
    unsigned int pci_device_id, pci_subsys_id;
    char bus_id[NVML_BUS_ID_MAX];
} nvml_pci_info;
_Static_assert(sizeof(nvml_pci_info) == 68, "nvmlPciInfo_t: 16 + 5 x 4 + 32 bytes");

/*
 * C concept: function pointer types. `typedef nvml_ret (*fn_count)(unsigned int *);` names
 * the type "pointer to a function that takes an unsigned int pointer and returns
 * nvml_ret". GetProcAddress returns a generic function pointer; we convert it to the right
 * type once, then call through it like a normal function: f.count(&n).
 */
typedef nvml_ret (*fn_void)(void);
typedef const char *(*fn_error_string)(nvml_ret);
typedef nvml_ret (*fn_count)(unsigned int *);
typedef nvml_ret (*fn_handle)(unsigned int, nvml_device *);
typedef nvml_ret (*fn_name)(nvml_device, char *, unsigned int);
typedef nvml_ret (*fn_pci)(nvml_device, nvml_pci_info *);
typedef nvml_ret (*fn_uint)(nvml_device, unsigned int *);
typedef nvml_ret (*fn_uint_arg)(nvml_device, int, unsigned int *);

/* Enum values from NVIDIA's reference (archived R550 Device Enums, read 2026-11-28). */
#define NVML_TEMPERATURE_GPU 0
#define NVML_CLOCK_GRAPHICS 0
#define NVML_CLOCK_MEM 2

typedef struct nvml_fns {
    fn_void init, shutdown;
    fn_error_string error_string;
    fn_count count;
    fn_handle handle;
    fn_name name;
    fn_pci pci;
    fn_uint_arg temperature;   /* nvmlDeviceGetTemperature: deprecated, see COLLECTOR_NOTES */
    fn_uint fan;               /* nvmlDeviceGetFanSpeed */
    fn_uint power;             /* nvmlDeviceGetPowerUsage, milliwatts */
    fn_uint_arg clock;         /* nvmlDeviceGetClockInfo, MHz */
} nvml_fns;

static FARPROC find(HMODULE m, const char *name, const char **missing)
{
    FARPROC p = GetProcAddress(m, name);
    if (p == NULL && *missing == NULL) {
        *missing = name; /* a string literal: still valid after FreeLibrary */
    }
    return p;
}

/*
 * Load nvml.dll from the system directory only (owner's rule): never a bare "nvml.dll",
 * which would go through the DLL search order. LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR: its own
 * dependencies are looked for in its folder; LOAD_LIBRARY_SEARCH_SYSTEM32: and in System32;
 * nowhere else (Microsoft Learn, LoadLibraryExW). `path_utf8` (may be NULL) receives the
 * path, `exists` whether a file is there. NULL with *error set when it cannot be loaded.
 */
static HMODULE load_nvml(char *path_utf8, size_t path_cap, bool *exists, uint32_t *error)
{
    wchar_t path[MAX_PATH + 16];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    HMODULE m;
    *exists = false;
    /* the length without the terminating zero; 0 on failure; more than the buffer when
     * the buffer is too small */
    if (n == 0 || n >= MAX_PATH) {
        *error = n == 0 ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
        return NULL;
    }
    memcpy(path + n, L"\\nvml.dll", sizeof L"\\nvml.dll"); /* sizeof counts the zero too */
    if (path_utf8 != NULL &&
        WideCharToMultiByte(CP_UTF8, 0, path, -1, path_utf8, (int)path_cap, NULL, NULL) <= 0) {
        path_utf8[0] = '\0';
    }
    *exists = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
    m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    *error = m == NULL ? GetLastError() : 0;
    return m;
}

/* Every function either user needs. Casting between function pointer types goes through
 * uintptr_t, as in proc_snapshot_win.c. Returns the first missing name, or NULL. */
static const char *find_all(HMODULE m, nvml_fns *f)
{
    const char *missing = NULL;
    f->init = (fn_void)(uintptr_t)find(m, "nvmlInit_v2", &missing);
    f->shutdown = (fn_void)(uintptr_t)find(m, "nvmlShutdown", &missing);
    f->error_string = (fn_error_string)(uintptr_t)find(m, "nvmlErrorString", &missing);
    f->count = (fn_count)(uintptr_t)find(m, "nvmlDeviceGetCount_v2", &missing);
    f->handle = (fn_handle)(uintptr_t)find(m, "nvmlDeviceGetHandleByIndex_v2", &missing);
    f->name = (fn_name)(uintptr_t)find(m, "nvmlDeviceGetName", &missing);
    f->pci = (fn_pci)(uintptr_t)find(m, "nvmlDeviceGetPciInfo_v3", &missing);
    f->temperature = (fn_uint_arg)(uintptr_t)find(m, "nvmlDeviceGetTemperature", &missing);
    f->fan = (fn_uint)(uintptr_t)find(m, "nvmlDeviceGetFanSpeed", &missing);
    f->power = (fn_uint)(uintptr_t)find(m, "nvmlDeviceGetPowerUsage", &missing);
    f->clock = (fn_uint_arg)(uintptr_t)find(m, "nvmlDeviceGetClockInfo", &missing);
    return missing;
}

/* Text from the library, cleaned, from a fixed-size buffer that may lack its zero. */
static void copy_text(char *dst, size_t cap, const char *src, size_t src_cap)
{
    size_t n = src != NULL ? strnlen(src, src_cap) : 0;
    (void)text_clean(dst, cap, src != NULL ? src : "", n, cap - 1u, TEXT_KEEP_SPACES);
}

/* ---- the probe (--dump gpu) ------------------------------------------------------------- */

static void list_devices(nvml_probe *out, const nvml_fns *f)
{
    unsigned int n = 0, i;
    out->count_ret = f->count(&n);
    if (out->count_ret != NVML_OK) {
        return;
    }
    out->count = n;
    for (i = 0; i < n && i < NVML_DEVICE_MAX; i++) {
        nvml_device_info *d = &out->devices[out->listed++];
        nvml_device h = NULL;
        char name[NVML_NAME_MAX];
        nvml_pci_info pci;
        if ((d->handle_ret = f->handle(i, &h)) != NVML_OK) {
            continue;
        }
        memset(name, 0, sizeof name);
        if ((d->name_ret = f->name(h, name, (unsigned int)sizeof name)) == NVML_OK) {
            copy_text(d->name, sizeof d->name, name, sizeof name);
        }
        memset(&pci, 0, sizeof pci);
        if ((d->pci_ret = f->pci(h, &pci)) == NVML_OK) {
            d->domain = pci.domain;
            d->bus = pci.bus;
            d->device = pci.device;
            d->pci_device_id = pci.pci_device_id;
            d->pci_subsys_id = pci.pci_subsys_id;
            copy_text(d->bus_id, sizeof d->bus_id, pci.bus_id, sizeof pci.bus_id);
        }
    }
}

void nvml_probe_run(nvml_probe *out)
{
    nvml_fns f;
    HMODULE m;
    uint64_t t0;

    memset(out, 0, sizeof *out);
    t0 = platform_steady_us();
    m = load_nvml(out->path, sizeof out->path, &out->exists, &out->load_error);
    out->load_us = platform_steady_us() - t0;
    if (m == NULL) {
        return;
    }
    out->loaded = true;
    out->missing = find_all(m, &f);
    if (out->missing == NULL) {
        t0 = platform_steady_us();
        out->init_called = true;
        out->init_ret = f.init();
        out->init_us = platform_steady_us() - t0;
        if (out->init_ret != NVML_OK) {
            copy_text(out->init_error, sizeof out->init_error, f.error_string(out->init_ret), 256u);
        } else {
            t0 = platform_steady_us();
            list_devices(out, &f);
            out->query_us = platform_steady_us() - t0;
            out->shutdown_ret = f.shutdown(); /* one shutdown per successful init */
        }
    }
    (void)FreeLibrary(m);
}

/* ---- the vendor block (gpu_vendor.h) ------------------------------------------------------ */

typedef struct nvml_state {
    HMODULE m;
    nvml_fns f;
    unsigned int count;
    nvml_device handles[NVML_DEVICE_MAX];
    nvml_pci_info pci[NVML_DEVICE_MAX];
    bool pci_ok[NVML_DEVICE_MAX];
} nvml_state;

static bool v_open(arena *a, void **state, char *why, size_t why_cap)
{
    nvml_state *s = arena_alloc(a, sizeof *s);
    bool exists = false;
    uint32_t error = 0;
    const char *missing;
    nvml_ret r;
    unsigned int i;

    *state = NULL;
    if (s == NULL) {
        (void)snprintf(why, why_cap, "out of memory");
        return false;
    }
    if ((s->m = load_nvml(NULL, 0, &exists, &error)) == NULL) {
        (void)snprintf(why, why_cap, exists ? "nvml.dll in the system directory did not load (Win32 error %u)"
                                            : "nvml.dll not in the system directory (Win32 error %u)",
                       (unsigned)error);
        return false;
    }
    if ((missing = find_all(s->m, &s->f)) != NULL) {
        (void)snprintf(why, why_cap, "nvml.dll has no %s", missing);
        (void)FreeLibrary(s->m);
        return false;
    }
    if ((r = s->f.init()) != NVML_OK) {
        (void)snprintf(why, why_cap, "nvmlInit_v2 failed (%d)", r);
        (void)FreeLibrary(s->m);
        return false;
    }
    if (s->f.count(&s->count) != NVML_OK) {
        s->count = 0;
    }
    for (i = 0; i < s->count && i < NVML_DEVICE_MAX; i++) {
        s->pci_ok[i] = s->f.handle(i, &s->handles[i]) == NVML_OK && s->f.pci(s->handles[i], &s->pci[i]) == NVML_OK;
    }
    *state = s;
    return true;
}

static int v_match(void *state, const gpu_adapter *g)
{
    nvml_state *s = state;
    unsigned int i;
    int found = -1, hits = 0;
    for (i = 0; s != NULL && i < s->count && i < NVML_DEVICE_MAX; i++) {
        const nvml_pci_info *p = &s->pci[i];
        bool ids = (p->pci_device_id & 0xFFFFu) == g->vendor_id && (p->pci_device_id >> 16) == g->device_id;
        bool here = g->has_location ? p->domain == 0 && p->bus == g->bus && p->device == g->device
                                    : p->pci_subsys_id == g->subsys_id;
        if (s->pci_ok[i] && ids && here) {
            found = (int)i;
            hits++;
        }
    }
    return hits == 1 ? found : -1; /* two candidates: no guess */
}

static void failed(gpu_vendor_reading *out, const char *field, nvml_ret r)
{
    if (out->failed_count < GPU_VENDOR_FIELDS) {
        out->failed_field[out->failed_count] = field;
        out->failed_code[out->failed_count++] = r;
    }
}

static void v_read(void *state, int device, gpu_vendor_reading *out)
{
    nvml_state *s = state;
    nvml_device h;
    unsigned int v = 0;
    nvml_ret r;

    memset(out, 0, sizeof *out);
    if (s == NULL || device < 0 || (unsigned int)device >= s->count || device >= (int)NVML_DEVICE_MAX) {
        return;
    }
    h = s->handles[device];
    if ((r = s->f.temperature(h, NVML_TEMPERATURE_GPU, &v)) == NVML_OK) { out->temp_ok = true; out->temp_c = v; }
    else failed(out, "temp_c", r);
    if ((r = s->f.fan(h, &v)) == NVML_OK) { out->fan_ok = true; out->fan_pct = v; }
    else failed(out, "fan_pct", r);
    if ((r = s->f.power(h, &v)) == NVML_OK) { out->power_ok = true; out->power_w = (double)v / 1000.0; }
    else failed(out, "power_w", r);
    if ((r = s->f.clock(h, NVML_CLOCK_GRAPHICS, &v)) == NVML_OK) { out->clock_core_ok = true; out->clock_core_mhz = v; }
    else failed(out, "clock_core_mhz", r);
    if ((r = s->f.clock(h, NVML_CLOCK_MEM, &v)) == NVML_OK) { out->clock_mem_ok = true; out->clock_mem_mhz = v; }
    else failed(out, "clock_mem_mhz", r);
}

/* nvmlReturn_t names, from the same reference. */
static const char *v_error_name(int code)
{
    static const char *const names[] = {
        "SUCCESS", "UNINITIALIZED", "INVALID_ARGUMENT", "NOT_SUPPORTED", "NO_PERMISSION",
        "ALREADY_INITIALIZED", "NOT_FOUND", "INSUFFICIENT_SIZE", "INSUFFICIENT_POWER",
        "DRIVER_NOT_LOADED", "TIMEOUT", "IRQ_ISSUE", "LIBRARY_NOT_FOUND", "FUNCTION_NOT_FOUND",
        "CORRUPTED_INFOROM", "GPU_IS_LOST", "RESET_REQUIRED", "OPERATING_SYSTEM",
        "LIB_RM_VERSION_MISMATCH", "IN_USE", "MEMORY", "NO_DATA", "VGPU_ECC_NOT_SUPPORTED",
        "INSUFFICIENT_RESOURCES", "FREQ_NOT_SUPPORTED", "ARGUMENT_VERSION_MISMATCH", "DEPRECATED",
        "NOT_READY", "GPU_NOT_FOUND", "INVALID_STATE",
    };
    if (code >= 0 && (size_t)code < sizeof names / sizeof names[0]) {
        return names[code];
    }
    return code == 999 ? "UNKNOWN" : NULL;
}

static void v_close(void *state)
{
    nvml_state *s = state;
    if (s != NULL && s->m != NULL) {
        (void)s->f.shutdown(); /* matches the init in v_open */
        (void)FreeLibrary(s->m);
        s->m = NULL;
    }
}

const gpu_vendor_ops gpu_vendor_nvml = {
    "nvml", 0x10DEu, v_open, v_match, v_read, v_error_name, v_close,
};
