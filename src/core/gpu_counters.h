/*
 * gpu_counters.h - the Windows GPU performance counters ("GPU Engine", "GPU Process
 * Memory", "GPU Adapter Memory", added in Windows 10 1709): their paths, and parsing their
 * instance names.
 *
 * Pure, like cpu_cores.h: tests/test_gpu_counters.c feeds it hand-made names. The instance
 * name format is observed, not documented (COLLECTOR_NOTES section 10). A name that does
 * not parse is counted by the caller, never guessed at.
 */
#ifndef WP_CORE_GPU_COUNTERS_H
#define WP_CORE_GPU_COUNTERS_H

#include <stdbool.h>
#include <stdint.h>

/* The counters, in the order of gpu_counter_paths[]. */
typedef enum gpu_counter {
    GC_ENGINE_UTIL,       /* \GPU Engine(*)\Utilization Percentage: rate, two collects */
    GC_PROC_DEDICATED,    /* \GPU Process Memory(*)\Dedicated Usage: bytes, a raw count */
    GC_PROC_SHARED,       /* \GPU Process Memory(*)\Shared Usage */
    GC_ADAPTER_DEDICATED, /* \GPU Adapter Memory(*)\Dedicated Usage */
    GC_ADAPTER_SHARED,    /* \GPU Adapter Memory(*)\Shared Usage */
    GC_COUNT
} gpu_counter;

extern const char *const gpu_counter_paths[GC_COUNT];

#define GPU_ENGTYPE_MAX 33u /* engine type names are kept up to 32 bytes */

typedef enum gpu_inst_kind {
    GPU_INST_ENGINE,   /* pid_<pid>_luid_0x<hi>_0x<lo>_phys_<n>_eng_<n>_engtype_<type> */
    GPU_INST_PROCESS,  /* pid_<pid>_luid_0x<hi>_0x<lo>_phys_<n> */
    GPU_INST_ADAPTER   /* luid_0x<hi>_0x<lo>_phys_<n> */
} gpu_inst_kind;

typedef struct gpu_instance {
    gpu_inst_kind kind;
    uint32_t pid;                  /* engine and process instances */
    uint32_t luid_high, luid_low;  /* the adapter's LUID, as the name writes it */
    uint32_t phys;                 /* physical adapter within a linked (SLI-style) adapter */
    uint32_t eng;                  /* engine number, engine instances only */
    char engtype[GPU_ENGTYPE_MAX]; /* engine type, raw (clean it before output); may be "" */
    bool engtype_cut;              /* longer than GPU_ENGTYPE_MAX - 1 bytes */
} gpu_instance;

/*
 * Parse one instance name. Strict: every part must be where the format puts it, numbers
 * must fit 32 bits, a LUID half is "0x" + 1 to 8 hex digits (either case), and nothing may
 * follow a process or adapter name. Returns false, with *out zeroed, for anything else.
 */
bool gpu_parse_instance(const char *name, gpu_instance *out);

#endif
