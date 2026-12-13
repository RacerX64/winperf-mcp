/*
 * sys_counters.h - the PDH counters behind system_snapshot (docs/TOOLS.md section 1):
 * the busiest logical processor, DPC / interrupt time, processor performance, context
 * switches, hard faults and the standby lists.
 *
 * Pure: takes pdh_result arrays (pdh_set.h), so tests feed hand-made results. The paths
 * and their order are defined here, in one place (COLLECTOR_NOTES sections 4 and 9).
 */
#ifndef WP_CORE_SYS_COUNTERS_H
#define WP_CORE_SYS_COUNTERS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/pdh_set.h"

/* The counters, in the order of sys_counter_paths[]. */
typedef enum sys_counter {
    SC_CORE_TIME,       /* \Processor Information(*)\% Processor Time: per logical processor */
    SC_DPC_PCT,         /* (_Total)\% DPC Time */
    SC_INTERRUPT_PCT,   /* (_Total)\% Interrupt Time */
    SC_PERF_PCT,        /* (_Total)\% Processor Performance: 100 = nominal frequency */
    SC_CTX_SWITCHES,    /* \System\Context Switches/sec */
    SC_PAGE_READS,      /* \Memory\Page Reads/sec: reads to resolve hard faults */
    SC_PAGES_INPUT,     /* \Memory\Pages Input/sec: pages read for them */
    SC_STANDBY_CORE,    /* the three standby lists, bytes (summed into standby_bytes) */
    SC_STANDBY_NORMAL,
    SC_STANDBY_RESERVE,
    SC_COUNT
} sys_counter;

extern const char *const sys_counter_paths[SC_COUNT];

/* One figure: known, or why not (for degraded[]). */
typedef struct sc_value {
    bool ok;
    double value;
    uint32_t pdh_status;      /* the counter's PDH status when PDH refused it; else 0 */
    sys_counter source;       /* the counter that made it unknown (for the message) */
} sc_value;

typedef struct sys_counters {
    sc_value max_core_pct;    /* the busiest logical processor's % Processor Time */
    uint32_t max_core_group;  /* valid when max_core_pct.ok */
    uint32_t max_core_number;
    sc_value dpc_pct, interrupt_pct, perf_pct, ctx_switches_per_s;
    sc_value hard_faults_per_s, pages_input_per_s;
    sc_value standby_bytes;   /* known only if all three lists are */
} sys_counters;

/* Build from SC_COUNT results in sys_counter order. Ties for the busiest processor go to
 * the lowest (group, number). */
void sys_counters_build(const pdh_result *results, sys_counters *out);

/* Every figure unknown because the query itself failed (pdh_status 0). */
void sys_counters_unknown(sys_counters *out);

#endif
