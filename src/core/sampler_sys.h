/*
 * sampler_sys.h - what the history sampler reads each second besides the process list
 * (design section 8.1), and the clock it measures its own cost with.
 *
 * The sampler does not use sys_snapshot_take: that also counts physical cores and calls
 * GlobalMemoryStatusEx, which are not needed every second. This is the light read:
 * GetSystemTimes for CPU and GetPerformanceInfo for memory. GlobalMemoryStatusEx is not
 * used for commit: Learn says its ullAvailPageFile is what the *current process* can still
 * commit, and points to GetPerformanceInfo (CommitTotal, CommitLimit) for the system-wide
 * figures. No state is kept between calls and no PDH query is used, so a tool's window
 * cannot be disturbed (design 7).
 */
#ifndef WP_CORE_SAMPLER_SYS_H
#define WP_CORE_SAMPLER_SYS_H

#include <stdint.h>

#include "core/status.h"

typedef struct sampler_sys {
    uint64_t qpc;               /* QPC midpoint of the GetSystemTimes call */
    uint64_t qpc_frequency;
    uint64_t system_time_100ns; /* wall clock (FILETIME, UTC) just before it */
    uint32_t logical_processors; /* GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) */

    /* GetSystemTimes, all processors, 100-ns ticks; kernel includes idle (COLLECTOR_NOTES 3) */
    uint64_t idle_100ns;
    uint64_t kernel_100ns;
    uint64_t user_100ns;

    /* GetPerformanceInfo, pages multiplied by its PageSize */
    uint64_t available_bytes;    /* PhysicalAvailable: standby + free + zero lists */
    uint64_t commit_bytes;       /* CommitTotal: the system-wide commit charge */
    uint64_t commit_limit_bytes; /* CommitLimit */
} sampler_sys;

/* Fill `out`. WP_ERR_IO if Windows refuses either call. */
wp_status sampler_sys_take(sampler_sys *out);

/*
 * CPU cycles this thread has used so far, in user and kernel mode (QueryThreadCycleTime).
 * Unlike GetProcessTimes it is not rounded to the 15.6 ms clock tick, so one sampler tick
 * of a few hundred microseconds can be measured. Microsoft says not to treat cycles as
 * time; `--dump sampler` therefore measures how many it counts per microsecond on this
 * machine and reports that rate next to every converted figure.
 */
uint64_t sampler_thread_cycles(void);

/* "Now" on the two clocks the history ring uses: QPC and the wall clock (FILETIME, UTC). */
void sampler_now(uint64_t *qpc, uint64_t *wall_100ns);

#endif
