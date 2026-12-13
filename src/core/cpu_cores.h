/*
 * cpu_cores.h - per-logical-processor activity from \Processor Information(*) counters.
 *
 * Pure: takes pdh_result arrays (pdh_set.h) and builds a table, so tests can feed it
 * hand-made results. The counter paths and their order are defined here, in one place.
 */
#ifndef WP_CORE_CPU_CORES_H
#define WP_CORE_CPU_CORES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/pdh_set.h"

/* The counters, in the order of cpu_core_paths[]. */
typedef enum core_metric {
    CM_TOTAL_PCT,       /* % Processor Time: busy share of this processor */
    CM_USER_PCT,        /* % User Time */
    CM_KERNEL_PCT,      /* % Privileged Time (kernel mode, includes DPC and interrupt) */
    CM_DPC_PCT,         /* % DPC Time: deferred driver work */
    CM_INTERRUPT_PCT,   /* % Interrupt Time: hardware interrupt handlers */
    CM_INTERRUPTS_PER_S,
    CM_DPCS_PER_S,      /* DPCs Queued/sec */
    CM_C1_PCT,          /* idle-state residency: % C1/C2/C3 Time */
    CM_C2_PCT,
    CM_C3_PCT,
    CM_PERF_PCT,        /* % Processor Performance: frequency vs nominal; can exceed 100 */
    CM_FREQ_MHZ,        /* Processor Frequency (nominal, MHz) */
    CM_UTILITY_PCT,     /* % Processor Utility: busy time scaled by performance */
    CM_PARKING,         /* Parking Status: non-zero = parked */
    CM_PERF_LIMIT_PCT,  /* % Performance Limit: the performance the processor guarantees, as
                         * a % of nominal; below 100 = limited by power policy, power budget
                         * or heat (the counter's help text; Phase 5) */
    CM_PERF_LIMIT_FLAGS, /* Performance Limit Flags: "reasons why the processor performance
                          * was limited"; the bits are not documented, so reported raw */
    CM_COUNT
} core_metric;

extern const char *const cpu_core_paths[CM_COUNT];
extern const char *const cpu_core_names[CM_COUNT]; /* JSON field names */

typedef struct core_row {
    uint32_t group;          /* processor group (machines with more than 64 processors) */
    uint32_t number;         /* processor number inside the group */
    char id[24];             /* "group,number", as PDH names it (2 x 9 digits + comma fit) */
    double value[CM_COUNT];
    bool valid[CM_COUNT];    /* false: counter missing, refused, or value not valid */
    uint32_t cstatus[CM_COUNT]; /* PDH's CStatus when the value was read but not valid */
} core_row;

typedef struct core_table {
    core_row *rows;          /* sorted by group, then number */
    size_t count;
    core_row total;          /* the "_Total" instance (id "_Total"); valid[] may be false */
    bool has_total;

    /* Summary; -1 when no row had a valid value. */
    int busiest;             /* index into rows, by CM_TOTAL_PCT */
    int max_dpc;             /* by CM_DPC_PCT */
    int max_interrupt;       /* by CM_INTERRUPT_PCT */
} core_table;

/*
 * Parse a PDH Processor Information instance name. "0,5" -> group 0, number 5. Returns
 * false for "_Total", "0,_Total" (a group total) and anything malformed.
 */
bool cpu_core_parse_instance(const char *name, uint32_t *group, uint32_t *number);

/* Build the table from CM_COUNT results (in core_metric order). Memory from `a`. */
wp_status cpu_cores_build(const pdh_result *results, arena *a, core_table *out);

#endif
