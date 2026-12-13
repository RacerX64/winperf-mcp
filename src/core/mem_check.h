/*
 * mem_check.h - the service's memory rules (DESIGN.md section 4), judged once per 10-minute
 * log line. Pure C, unit-tested (tests/test_mem_check.c).
 *
 * The alarm (owner, 2026-12-01): 24 MiB of private bytes while no GPU vendor library is
 * loaded, 48 MiB once one is. Measured: the vendor library alone keeps 21 132 KiB, and the
 * service settles at 37-38 MiB with it (41.7 MiB the highest reading), about 16 MiB without
 * it (COLLECTOR_NOTES 22).
 *
 * The growth check: less than 256 KiB an hour, judged only over 10-minute windows in which no
 * tool call ran, from the end of warm-up (90 minutes). A call can leave memory at a new level
 * (the first gpu_activity keeps 21 MiB on purpose, D9), so a straight line through every quiet
 * reading would read that step as growth. Instead each run of consecutive quiet windows is
 * fitted on its own, and the runs are pooled: the slope is
 *
 *     sum over runs of S_ty   /   sum over runs of S_tt
 *
 * where S_ty and S_tt are a run's sums of (t - its mean t)(y - its mean y) and (t - mean t)^2.
 * A level change between runs then moves no slope; a rise inside the quiet runs does. The
 * per-call rule (under 1 KiB a call) is judged by scripts/memory-per-tool.mjs, not here.
 */
#ifndef WP_CORE_MEM_CHECK_H
#define WP_CORE_MEM_CHECK_H

#include <stdbool.h>
#include <stdint.h>

#include "core/lsq.h"

#define MEM_ALARM_BYTES (24ull * 1024ull * 1024ull)
#define MEM_ALARM_VENDOR_BYTES (48ull * 1024ull * 1024ull)
#define MEM_WARM_US (90ull * 60ull * 1000000ull)
#define MEM_GROWTH_MAX_KIB_PER_HOUR 256.0
#define MEM_GROWTH_MIN_READINGS 6.0 /* an hour of quiet readings before the slope is judged */

typedef struct mem_check {
    uint64_t start_us;      /* the service's start, steady clock */
    uint64_t warm_bytes;    /* the reading that ended warm-up; y is KiB above it */
    uint64_t warm_at_us;
    bool warm;
    uint32_t last_calls;    /* the call count at the previous reading */
    lsq_fit run;            /* the current run of quiet readings (t in hours, y in KiB) */
    double pooled_tt;       /* finished runs' centred sums, added up */
    double pooled_ty;
    double pooled_n;        /* readings in finished runs of two or more */
    uint32_t runs;          /* finished runs of two or more readings */
} mem_check;

typedef struct mem_verdict {
    uint64_t alarm_bytes;   /* the threshold that applies now */
    bool vendor_loaded;
    bool over;              /* private bytes above alarm_bytes */
    bool warm;
    bool quiet;             /* no tool call ran in this window */
    double readings;        /* quiet readings in the fit (runs of two or more) */
    uint32_t runs;          /* runs in the fit, the current one included */
    bool judged;            /* enough quiet readings to judge the slope */
    double kib_per_hour;    /* the pooled slope; 0 when not judged */
    bool growing;           /* judged and above the limit */
} mem_verdict;

void mem_check_init(mem_check *m, uint64_t start_us);

/* One 10-minute reading: `calls` is the service's call count since start (it only grows). */
void mem_check_reading(mem_check *m, uint64_t now_us, uint64_t private_bytes, uint32_t calls,
                       bool vendor_loaded, mem_verdict *out);

#endif
