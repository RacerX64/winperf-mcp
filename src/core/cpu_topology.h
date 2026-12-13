/*
 * cpu_topology.h - which physical core each logical processor belongs to, and that core's
 * efficiency class (GetLogicalProcessorInformationEx(RelationProcessorCore)).
 *
 * On a hybrid CPU such as the owner's i7-13700F (8 performance cores with two threads each,
 * 8 efficiency cores) this is how cpu_core_activity labels each row. Sources and
 * measurements: COLLECTOR_NOTES section 11.
 */
#ifndef WP_CORE_CPU_TOPOLOGY_H
#define WP_CORE_CPU_TOPOLOGY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

typedef struct cpu_lp {
    uint32_t group, number;  /* the logical processor, as PDH's "group,number" names it */
    uint32_t core;           /* index of its physical core record, 0-based, in Windows' order */
    uint32_t efficiency_class; /* higher = more performance, less efficiency; 0 everywhere
                                * on a CPU whose cores are all alike */
    bool smt;                /* its core has more than one logical processor (LTP_PC_SMT) */
} cpu_lp;

typedef struct cpu_topology {
    cpu_lp *lps;             /* sorted by group, then number */
    size_t count;
    uint32_t core_count;
    uint32_t max_class;      /* above 0: the cores are not all alike */
    uint32_t error;          /* Win32 error when the read failed, else 0 */
} cpu_topology;

/* Read it (cpu_topology_win.c). WP_ERR_IO with `error` set when Windows refuses. */
wp_status cpu_topology_read(arena *a, cpu_topology *out);

/* Pure (cpu_topology.c): sort the list; find one logical processor, or NULL. */
void cpu_topology_sort(cpu_topology *t);
const cpu_lp *cpu_topology_find(const cpu_topology *t, uint32_t group, uint32_t number);

#endif
