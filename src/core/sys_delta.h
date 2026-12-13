/*
 * sys_delta.h - machine-wide CPU percentages from two sys_snapshots.
 *
 * Pure: no Windows calls. Tested with synthetic snapshots in tests/test_sys_delta.c.
 */
#ifndef WP_CORE_SYS_DELTA_H
#define WP_CORE_SYS_DELTA_H

#include <stdbool.h>

#include "core/sys_snapshot.h"

typedef struct sys_delta {
    uint64_t window_100ns;      /* measured with QueryPerformanceCounter */
    bool rates_valid;           /* false: zero-length window, or no CPU time accounted */
    bool counters_went_backwards;

    double cpu_total_pct;       /* busy share of all logical processors, 0-100 */
    double cpu_user_pct;
    double cpu_kernel_pct;      /* kernel time without idle */
    double cpu_idle_pct;

    /*
     * Sanity check: CPU time Windows accounted for during the window, as a share of
     * (window length x logical processors). Close to 100 on a healthy reading; far from
     * it means the two clocks disagree (e.g. a machine with more than 64 processors,
     * where GetSystemTimes covers only one processor group).
     */
    double accounted_pct;
} sys_delta;

/* WP_ERR_INVALID if the snapshots have different QPC frequencies or processor counts. */
wp_status sys_delta_compute(const sys_snapshot *before, const sys_snapshot *after, sys_delta *out);

#endif
