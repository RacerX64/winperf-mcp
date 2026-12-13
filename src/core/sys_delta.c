#include "core/sys_delta.h"

#include <string.h>

#include "core/proc_delta.h" /* proc_qpc_to_100ns, TICKS_PER_SECOND */

static uint64_t diff_u64(uint64_t later, uint64_t earlier, bool *backwards)
{
    if (later < earlier) {
        *backwards = true;
        return 0;
    }
    return later - earlier;
}

wp_status sys_delta_compute(const sys_snapshot *before, const sys_snapshot *after, sys_delta *out)
{
    uint64_t idle, kernel, user, busy, total;
    bool back = false;

    memset(out, 0, sizeof *out);
    if (before->qpc_frequency == 0 || before->qpc_frequency != after->qpc_frequency ||
        after->logical_processors == 0 || before->logical_processors != after->logical_processors) {
        return WP_ERR_INVALID;
    }
    if (after->qpc > before->qpc) {
        out->window_100ns = proc_qpc_to_100ns(after->qpc - before->qpc, after->qpc_frequency);
    }

    idle = diff_u64(after->idle_100ns, before->idle_100ns, &back);
    kernel = diff_u64(after->kernel_100ns, before->kernel_100ns, &back);
    user = diff_u64(after->user_100ns, before->user_100ns, &back);
    if (idle > kernel) {
        /* Kernel time includes idle time, so this cannot happen on a correct reading. */
        back = true;
        idle = kernel;
    }
    out->counters_went_backwards = back;

    /* Percentages are shares of the CPU time Windows accounted for (kernel + user), the
     * same denominator Task Manager's total uses, so they add up to 100 by construction. */
    total = kernel + user;
    busy = (kernel - idle) + user;
    out->rates_valid = out->window_100ns > 0 && total > 0;
    if (!out->rates_valid) {
        return WP_OK;
    }
    out->cpu_total_pct = (double)busy * 100.0 / (double)total;
    out->cpu_user_pct = (double)user * 100.0 / (double)total;
    out->cpu_kernel_pct = (double)(kernel - idle) * 100.0 / (double)total;
    out->cpu_idle_pct = (double)idle * 100.0 / (double)total;
    out->accounted_pct = (double)total * 100.0 /
                         ((double)out->window_100ns * (double)after->logical_processors);
    return WP_OK;
}
