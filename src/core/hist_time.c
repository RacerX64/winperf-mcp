/*
 * hist_time.c - see hist_time.h.
 */
#include "core/hist_time.h"

#include "core/proc_delta.h" /* proc_qpc_to_100ns */

/* `base` moved by `delta` QPC ticks forward (later) or back (earlier), in 100-ns units. */
static uint64_t moved(uint64_t base, uint64_t delta, int later, uint64_t freq)
{
    uint64_t d = proc_qpc_to_100ns(delta, freq);
    if (later) return base + d;
    return base > d ? base - d : 0u;
}

uint64_t hist_axis_to_wall(const hist_ring *r, uint64_t shift_qpc, uint64_t axis_qpc, uint64_t now_axis_qpc,
                           uint64_t now_wall_100ns)
{
    const hist_slots *sys = &r->sys;
    const hist_sys_row *row;
    size_t lo = 0, hi = sys->count;
    uint64_t at;
    if (sys->count == 0 || r->qpc_frequency == 0) {
        return axis_qpc < now_axis_qpc ? moved(now_wall_100ns, now_axis_qpc - axis_qpc, 0, r->qpc_frequency)
                                       : now_wall_100ns;
    }
    /* The last reading at or before axis_qpc: a binary search over rows in QPC order. */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        const hist_sys_row *m = hist_slots_at(sys, mid);
        if (m->qpc + shift_qpc <= axis_qpc) lo = mid + 1u; else hi = mid;
    }
    row = hist_slots_at(sys, lo > 0 ? lo - 1u : 0u);
    at = row->qpc + shift_qpc;
    return axis_qpc >= at ? moved(row->wall_100ns, axis_qpc - at, 1, r->qpc_frequency)
                          : moved(row->wall_100ns, at - axis_qpc, 0, r->qpc_frequency);
}
