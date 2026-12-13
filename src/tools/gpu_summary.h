/*
 * gpu_summary.h - turn one window's GPU counter results (core/gpu_counters.h) into what
 * gpu_activity reports (Phase 4 design, section 1.3, approved 2026-11-27):
 *
 *   engine (luid, phys, eng)  = the sum of every process's instance of it, at most 100
 *   adapter type pct          = the busiest engine of that type (six "Copy" engines: one row)
 *   adapter busiest_engine_pct = the busiest engine: Task Manager's GPU % for the adapter
 *   process gpu_pct           = the process's busiest engine on that adapter, and its type
 *
 * Pure: tests/test_gpu_summary.c feeds it hand-made counter results.
 */
#ifndef WP_TOOLS_GPU_SUMMARY_H
#define WP_TOOLS_GPU_SUMMARY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/gpu_counters.h"
#include "core/pdh_set.h"

#define GPU_SUM_ADAPTERS 16u
#define GPU_SUM_TYPES 24u   /* engine types per adapter; the RTX 4060 Ti has 9 */

typedef struct gpu_type_pct {
    char type[GPU_ENGTYPE_MAX];
    double pct;
} gpu_type_pct;

typedef struct gpu_adapter_sum {
    uint32_t luid_high, luid_low;
    gpu_type_pct types[GPU_SUM_TYPES]; /* in first-seen order; sort for output */
    size_t type_count;
    bool types_cut;                    /* more than GPU_SUM_TYPES types */
    bool has_engines;
    double busiest_pct;                /* at most 100 */
    double raw_max_pct;                /* the busiest engine's sum before the cap */
    bool dedicated_ok, shared_ok;      /* adapter memory counters had this adapter */
    uint64_t dedicated_used, shared_used;
} gpu_adapter_sum;

typedef struct gpu_proc_sum {
    uint32_t pid;
    uint32_t luid_high, luid_low;
    bool has_engines;
    double gpu_pct;                    /* busiest own engine, at most 100 */
    char engine[GPU_ENGTYPE_MAX];      /* its type */
    bool mem_ok;
    uint64_t dedicated, shared;
} gpu_proc_sum;

typedef struct gpu_summary {
    gpu_adapter_sum adapters[GPU_SUM_ADAPTERS];
    size_t adapter_count;
    bool adapters_cut;
    gpu_proc_sum *procs;               /* one per (pid, adapter); sorted by gpu_pct, busiest first */
    size_t proc_count;
    size_t engine_instances, memory_instances; /* parsed and valid */
    size_t unparsed;                   /* names that did not parse as their counter's kind */
    size_t invalid;                    /* values PDH marked not valid */
} gpu_summary;

/* `results` are the GC_COUNT results in gpu_counter order. Memory from `a`. */
wp_status gpu_summarize(const pdh_result *results, arena *a, gpu_summary *out);

/* The adapter with this LUID, or NULL. */
const gpu_adapter_sum *gpu_summary_adapter(const gpu_summary *s, uint32_t luid_high, uint32_t luid_low);

#endif
