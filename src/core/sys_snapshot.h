/*
 * sys_snapshot.h - one point-in-time copy of machine-wide CPU times and memory.
 *
 * Same split as the process collector (proc_snapshot.h):
 *   sys_snapshot_win.c  fills it from GetSystemTimes / GetPerformanceInfo (Win32 only).
 *   sys_delta.c         turns two snapshots into percentages; pure C, unit-tested.
 * Sources and units: docs/COLLECTOR_NOTES.md section 3.
 */
#ifndef WP_CORE_SYS_SNAPSHOT_H
#define WP_CORE_SYS_SNAPSHOT_H

#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

typedef struct sys_snapshot {
    /* Clocks, as in proc_snapshot: QPC midpoint of the reads, for the window length. */
    uint64_t qpc;
    uint64_t qpc_frequency;
    uint64_t system_time_100ns; /* wall clock (FILETIME, UTC) just before the CPU read */

    /* GetSystemTimes, summed over all logical processors, in 100-ns ticks.
     * kernel_100ns INCLUDES idle time (documented), so busy = kernel - idle + user. */
    uint64_t idle_100ns;
    uint64_t kernel_100ns;
    uint64_t user_100ns;

    /* Host facts. */
    uint32_t logical_processors;
    uint32_t physical_cores;
    uint64_t uptime_ms;

    /* Memory (GetPerformanceInfo pages already multiplied by the page size). */
    uint64_t physical_total_bytes;
    uint64_t physical_available_bytes; /* standby + free + zero lists */
    uint64_t commit_bytes;
    uint64_t commit_limit_bytes;
    uint64_t commit_peak_bytes;
    uint64_t system_cache_bytes;       /* standby list + system working set */
    uint64_t kernel_paged_bytes;
    uint64_t kernel_nonpaged_bytes;
    uint64_t page_size_bytes;
    uint32_t memory_load_pct;          /* GlobalMemoryStatusEx: 0-100 */
    uint32_t handle_count;
    uint32_t process_count;
    uint32_t thread_count;
} sys_snapshot;

/* Fill `out` (sys_snapshot_win.c). Scratch memory comes from `a`. WP_ERR_IO if Windows
 * refuses a call; physical_cores is 0 if it could not be read. */
wp_status sys_snapshot_take(arena *a, sys_snapshot *out);

#endif
